// provider.cpp - the "QR Login" tile on the Windows login screen.
// Adds one extra tile next to the normal password tile (which stays as a backup).
#include <initguid.h>
#include "core.h"

#include <credentialprovider.h>
#include <ntsecapi.h>
#include <shlwapi.h>

#include <new>

#include "provider.h"

using namespace core;

namespace {

enum FieldId { FI_TILEIMAGE = 0, FI_LABEL, FI_STATUS, FI_NUM };  // QR only: no PIN box

struct FieldInfo {
  CREDENTIAL_PROVIDER_FIELD_TYPE type;
  const wchar_t* label;
  CREDENTIAL_PROVIDER_FIELD_STATE state;
  CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE interactive;
};

const FieldInfo kFields[FI_NUM] = {
    {CPFT_TILE_IMAGE, L"Image", CPFS_DISPLAY_IN_BOTH, CPFIS_NONE},
    {CPFT_LARGE_TEXT, L"QR Login", CPFS_DISPLAY_IN_BOTH, CPFIS_NONE},
    {CPFT_SMALL_TEXT, L"Status", CPFS_DISPLAY_IN_SELECTED_TILE, CPFIS_NONE},
};

const int kTilePx = 320;

HRESULT DupString(const std::wstring& s, PWSTR* out) {
  *out = nullptr;
  return SHStrDupW(s.c_str(), out);
}

}  // namespace

LONG g_dllRefs = 0;
static QRCredential* g_timerOwner = nullptr;  // only one tile is shown at a time
static UINT_PTR g_timerId = 0;

// ================================================================ credential (the tile)
QRCredential::QRCredential(QRProvider* provider, CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus)
    : refs_(1), provider_(provider), cpus_(cpus) {
  InterlockedIncrement(&g_dllRefs);
  LoadConfig(cfg_);
}

QRCredential::~QRCredential() {
  StopTimer();
  if (events_) events_->Release();
  if (lastBitmap_) DeleteObject(lastBitmap_);
  InterlockedDecrement(&g_dllRefs);
}

ULONG QRCredential::AddRef() { return InterlockedIncrement(&refs_); }
ULONG QRCredential::Release() {
  LONG r = InterlockedDecrement(&refs_);
  if (r == 0) delete this;
  return r;
}

HRESULT QRCredential::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_POINTER;
  if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ICredentialProviderCredential)) {
    *ppv = static_cast<ICredentialProviderCredential*>(this);
    AddRef();
    return S_OK;
  }
  *ppv = nullptr;
  return E_NOINTERFACE;
}

void CALLBACK QRCredential::TimerProc(HWND, UINT, UINT_PTR, DWORD) {
  QRCredential* c = g_timerOwner;
  if (!c) return;
  c->AddRef();  // stay alive even if LogonUI releases the tile during this call
  c->OnTimer();
  c->Release();
}

void QRCredential::StartTimer() {
  if (g_timerId) KillTimer(nullptr, g_timerId);
  g_timerOwner = this;
  g_timerId = SetTimer(nullptr, 0, 1000, TimerProc);
}

void QRCredential::StopTimer() {
  if (g_timerOwner == this) {
    if (g_timerId) KillTimer(nullptr, g_timerId);
    g_timerId = 0;
    g_timerOwner = nullptr;
  }
}

// Big text under the QR: shows the number to pick on the phone (number matching)
std::wstring QRCredential::LabelText() {
  std::wstring label = cfg_.name.empty() ? L"QR Login" : L"QR Login - " + cfg_.name;
  PhoneServer* server = provider_ ? provider_->Server() : nullptr;
  if (server && server->Ready()) {
    std::string code = server->Code();
    if (!code.empty()) label = L"Number  " + FromUtf8(code) + L"   \u2022   " + label;
  }
  return label;
}

std::wstring QRCredential::StatusLine() {
  PhoneServer* server = provider_ ? provider_->Server() : nullptr;
  if (!server) return L"Use your normal password tile";
  if (!server->Ready()) return server->StatusText();
  wchar_t buf[200];
  std::string code = server->Code();
  if (code.empty()) {
    swprintf(buf, 200, L"Scan with the QR Login app (same Wi-Fi) - new code in %ds.", server->SecondsLeft());
  } else {
    swprintf(buf, 200, L"Number %hs  -  pick it on your phone, then touch the fingerprint. New code in %ds.",
             code.c_str(), server->SecondsLeft());
  }
  return buf;
}

HBITMAP QRCredential::CurrentBitmap() {
  PhoneServer* server = provider_ ? provider_->Server() : nullptr;
  if (server && server->Ready()) {
    if (server->QrExpired() || currentUrl_.empty()) currentUrl_ = server->NewQrUrl();
    if (!currentUrl_.empty()) {
      shownReady_ = true;
      return MakeQrBitmap(currentUrl_, kTilePx);
    }
  }
  shownReady_ = false;
  return MakeOfflineBitmap(kTilePx);
}

void QRCredential::OnTimer() {
  if (!provider_) return;
  PhoneServer* server = provider_->Server();
  if (!server) return;

  // phone said yes -> ask LogonUI to sign in with this tile
  if (server->HasApproval()) {
    QRProvider* p = provider_;
    p->RaiseCredentialsChanged();
    return;  // do not touch anything else in this tick
  }

  bool wasReady = server->Ready();
  if (!wasReady && ++retryTick_ >= 5) {  // retry network every 5 seconds
    retryTick_ = 0;
    server->TryStart();
  }
  bool ready = server->Ready();
  if (events_) {
    if ((ready && (server->QrExpired() || currentUrl_.empty())) || ready != shownReady_) {
      currentUrl_.clear();
      HBITMAP bmp = CurrentBitmap();
      if (bmp) {
        events_->SetFieldBitmap(this, FI_TILEIMAGE, bmp);
        if (lastBitmap_) DeleteObject(lastBitmap_);
        lastBitmap_ = bmp;
      }
      shownReady_ = ready;
    }
    events_->SetFieldString(this, FI_STATUS, StatusLine().c_str());
    std::wstring label = LabelText();
    if (label != lastLabel_) {   // the number changes with every new QR code
      lastLabel_ = label;
      events_->SetFieldString(this, FI_LABEL, label.c_str());
    }
  }
}

HRESULT QRCredential::Advise(ICredentialProviderCredentialEvents* events) {
  if (events_) events_->Release();
  events_ = events;
  if (events_) events_->AddRef();
  StartTimer();
  return S_OK;
}

HRESULT QRCredential::UnAdvise() {
  StopTimer();
  if (events_) events_->Release();
  events_ = nullptr;
  return S_OK;
}

HRESULT QRCredential::SetSelected(BOOL* autoLogon) {
  *autoLogon = FALSE;
  return S_OK;
}

HRESULT QRCredential::SetDeselected() { return S_OK; }

HRESULT QRCredential::GetFieldState(DWORD id, CREDENTIAL_PROVIDER_FIELD_STATE* state,
                                    CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* interactive) {
  if (id >= FI_NUM || !state || !interactive) return E_INVALIDARG;
  *state = kFields[id].state;
  *interactive = kFields[id].interactive;
  return S_OK;
}

HRESULT QRCredential::GetStringValue(DWORD id, PWSTR* value) {
  if (!value) return E_POINTER;
  switch (id) {
    case FI_LABEL: return DupString(LabelText(), value);
    case FI_STATUS: return DupString(StatusLine(), value);
    default: return E_INVALIDARG;
  }
}

HRESULT QRCredential::GetBitmapValue(DWORD id, HBITMAP* bmp) {
  if (!bmp) return E_POINTER;
  if (id != FI_TILEIMAGE) return E_INVALIDARG;
  *bmp = CurrentBitmap();  // LogonUI owns this one
  return *bmp ? S_OK : E_FAIL;
}

HRESULT QRCredential::GetCheckboxValue(DWORD, BOOL*, PWSTR*) { return E_NOTIMPL; }
HRESULT QRCredential::GetComboBoxValueCount(DWORD, DWORD*, DWORD*) { return E_NOTIMPL; }
HRESULT QRCredential::GetComboBoxValueAt(DWORD, DWORD, PWSTR*) { return E_NOTIMPL; }
HRESULT QRCredential::SetCheckboxValue(DWORD, BOOL) { return E_NOTIMPL; }
HRESULT QRCredential::SetComboBoxSelectedValue(DWORD, DWORD) { return E_NOTIMPL; }
HRESULT QRCredential::CommandLinkClicked(DWORD) { return E_NOTIMPL; }

HRESULT QRCredential::GetSubmitButtonValue(DWORD, DWORD*) { return E_NOTIMPL; }

HRESULT QRCredential::SetStringValue(DWORD, PCWSTR) { return E_NOTIMPL; }

static HRESULT NotFinished(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* r, PWSTR* text,
                           CREDENTIAL_PROVIDER_STATUS_ICON* icon, const std::wstring& msg) {
  *r = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
  if (text) SHStrDupW(msg.c_str(), text);
  if (icon) *icon = CPSI_ERROR;
  return S_OK;
}

HRESULT QRCredential::GetSerialization(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* response,
                                       CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* cs, PWSTR* text,
                                       CREDENTIAL_PROVIDER_STATUS_ICON* icon) {
  if (!response || !cs) return E_POINTER;
  if (text) *text = nullptr;
  if (icon) *icon = CPSI_NONE;
  ZeroMemory(cs, sizeof(*cs));

  LoadConfig(cfg_);
  PhoneServer* server = provider_ ? provider_->Server() : nullptr;
  bool phoneApproved = server && server->TakeApproval();

  // QR only: the tile signs in only after a remembered phone scanned the code
  if (!phoneApproved)
    return NotFinished(response, text, icon,
                       L"Scan the QR code with your phone. No phone? Use your normal password tile.");

  std::wstring password;
  bool tpmFailed = false;
  if (!ReadSavedPassword(password, &tpmFailed)) {
    if (tpmFailed) {
      AppendHistory("TPM     could not unlock the saved password");
      return NotFinished(response, text, icon,
                         L"The TPM could not unlock the saved password (was the TPM cleared?). "
                         L"Use your Windows password, then run QRLoginSetup.exe again.");
    }
    return NotFinished(response, text, icon,
                       L"QR Login is not set up yet. Use your Windows password, then run QRLoginSetup.exe.");
  }

  ULONG package = 0;
  HRESULT hr = NegotiateAuthPackage(&package);
  if (SUCCEEDED(hr))
    hr = PackLogon(cfg_.domain, cfg_.user, password, cpus_ == CPUS_UNLOCK_WORKSTATION, &cs->rgbSerialization,
                   &cs->cbSerialization);
  SecureClear(password);
  if (FAILED(hr)) return NotFinished(response, text, icon, L"Could not prepare the sign-in. Use your Windows password.");

  cs->ulAuthenticationPackage = package;
  cs->clsidCredentialProvider = CLSID_QRLoginProvider;
  *response = CPGSR_RETURN_CREDENTIAL_FINISHED;
  return S_OK;
}

HRESULT QRCredential::ReportResult(NTSTATUS status, NTSTATUS, PWSTR* text, CREDENTIAL_PROVIDER_STATUS_ICON* icon) {
  if (text) *text = nullptr;
  if (icon) *icon = CPSI_NONE;
  if (status != 0 && text) {
    SHStrDupW(L"Windows did not accept the saved password (maybe it was changed). "
              L"Sign in with your password, then run QRLoginSetup.exe again.", text);
    if (icon) *icon = CPSI_ERROR;
  }
  return S_OK;
}

// ================================================================ provider
QRProvider::QRProvider() : refs_(1) { InterlockedIncrement(&g_dllRefs); }

QRProvider::~QRProvider() {
  if (credential_) {
    credential_->DetachProvider();
    credential_->Release();
  }
  if (events_) events_->Release();
  delete server_;  // stops the web server thread before the DLL can unload
  InterlockedDecrement(&g_dllRefs);
}

ULONG QRProvider::AddRef() { return InterlockedIncrement(&refs_); }
ULONG QRProvider::Release() {
  LONG r = InterlockedDecrement(&refs_);
  if (r == 0) delete this;
  return r;
}

HRESULT QRProvider::QueryInterface(REFIID riid, void** ppv) {
  if (!ppv) return E_POINTER;
  if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ICredentialProvider)) {
    *ppv = static_cast<ICredentialProvider*>(this);
    AddRef();
    return S_OK;
  }
  *ppv = nullptr;
  return E_NOINTERFACE;
}

HRESULT QRProvider::SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD) {
  // Safety: never show in Safe Mode, so Safe Mode can always be used to sign in and fix things.
  if (GetSystemMetrics(SM_CLEANBOOT) != 0) return E_NOTIMPL;
  if (cpus != CPUS_LOGON && cpus != CPUS_UNLOCK_WORKSTATION) return E_NOTIMPL;
  Config cfg;
  if (!LoadConfig(cfg) || !cfg.enabled) return E_NOTIMPL;
  if (credential_) return S_OK;

  server_ = new (std::nothrow) PhoneServer(&guard_);
  if (server_) {
    server_->TryStart();
    server_->SetActive(true);
  }
  credential_ = new (std::nothrow) QRCredential(this, cpus);
  return credential_ ? S_OK : E_OUTOFMEMORY;
}

HRESULT QRProvider::SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*) { return E_NOTIMPL; }

HRESULT QRProvider::Advise(ICredentialProviderEvents* events, UINT_PTR context) {
  if (events_) events_->Release();
  events_ = events;
  if (events_) events_->AddRef();
  context_ = context;
  return S_OK;
}

HRESULT QRProvider::UnAdvise() {
  if (events_) events_->Release();
  events_ = nullptr;
  return S_OK;
}

void QRProvider::RaiseCredentialsChanged() {
  if (events_ && !raised_) {
    raised_ = true;  // once; LogonUI then calls GetCredentialCount and signs in
    AddRef();        // stay alive during the call
    ICredentialProviderEvents* events = events_;
    events->AddRef();
    events->CredentialsChanged(context_);
    events->Release();
    Release();
  }
}

HRESULT QRProvider::GetFieldDescriptorCount(DWORD* count) {
  if (!count) return E_POINTER;
  *count = FI_NUM;
  return S_OK;
}

HRESULT QRProvider::GetFieldDescriptorAt(DWORD index, CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** out) {
  if (!out) return E_POINTER;
  *out = nullptr;
  if (index >= FI_NUM) return E_INVALIDARG;
  auto* d = static_cast<CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR*>(CoTaskMemAlloc(sizeof(CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR)));
  if (!d) return E_OUTOFMEMORY;
  ZeroMemory(d, sizeof(*d));
  d->dwFieldID = index;
  d->cpft = kFields[index].type;
  if (FAILED(SHStrDupW(kFields[index].label, &d->pszLabel))) {
    CoTaskMemFree(d);
    return E_OUTOFMEMORY;
  }
  *out = d;
  return S_OK;
}

HRESULT QRProvider::GetCredentialCount(DWORD* count, DWORD* defaultIndex, BOOL* autoLogon) {
  if (!count || !defaultIndex || !autoLogon) return E_POINTER;
  *count = credential_ ? 1 : 0;
  *defaultIndex = credential_ ? 0 : CREDENTIAL_PROVIDER_NO_DEFAULT;  // show the QR tile first
  *autoLogon = FALSE;
  if (credential_ && server_ && server_->HasApproval()) *autoLogon = TRUE;  // phone approved: sign in now
  return S_OK;
}

HRESULT QRProvider::GetCredentialAt(DWORD index, ICredentialProviderCredential** out) {
  if (!out) return E_POINTER;
  *out = nullptr;
  if (index != 0 || !credential_) return E_INVALIDARG;
  return credential_->QueryInterface(IID_ICredentialProviderCredential, reinterpret_cast<void**>(out));
}
