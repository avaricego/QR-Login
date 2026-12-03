// provider.h - COM classes for the QR Login credential provider
#pragma once
#include "core.h"

#include <credentialprovider.h>

#include <string>

extern LONG g_dllRefs;

class QRProvider;

class QRCredential : public ICredentialProviderCredential {
 public:
  QRCredential(QRProvider* provider, CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus);
  void DetachProvider() { provider_ = nullptr; StopTimer(); }

  // IUnknown
  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  IFACEMETHODIMP_(ULONG) AddRef() override;
  IFACEMETHODIMP_(ULONG) Release() override;

  // ICredentialProviderCredential
  IFACEMETHODIMP Advise(ICredentialProviderCredentialEvents* events) override;
  IFACEMETHODIMP UnAdvise() override;
  IFACEMETHODIMP SetSelected(BOOL* autoLogon) override;
  IFACEMETHODIMP SetDeselected() override;
  IFACEMETHODIMP GetFieldState(DWORD id, CREDENTIAL_PROVIDER_FIELD_STATE* state,
                               CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* interactive) override;
  IFACEMETHODIMP GetStringValue(DWORD id, PWSTR* value) override;
  IFACEMETHODIMP GetBitmapValue(DWORD id, HBITMAP* bmp) override;
  IFACEMETHODIMP GetCheckboxValue(DWORD id, BOOL* checked, PWSTR* label) override;
  IFACEMETHODIMP GetSubmitButtonValue(DWORD id, DWORD* adjacent) override;
  IFACEMETHODIMP GetComboBoxValueCount(DWORD id, DWORD* count, DWORD* selected) override;
  IFACEMETHODIMP GetComboBoxValueAt(DWORD id, DWORD item, PWSTR* value) override;
  IFACEMETHODIMP SetStringValue(DWORD id, PCWSTR value) override;
  IFACEMETHODIMP SetCheckboxValue(DWORD id, BOOL checked) override;
  IFACEMETHODIMP SetComboBoxSelectedValue(DWORD id, DWORD selected) override;
  IFACEMETHODIMP CommandLinkClicked(DWORD id) override;
  IFACEMETHODIMP GetSerialization(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* response,
                                  CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* cs, PWSTR* text,
                                  CREDENTIAL_PROVIDER_STATUS_ICON* icon) override;
  IFACEMETHODIMP ReportResult(NTSTATUS status, NTSTATUS substatus, PWSTR* text,
                              CREDENTIAL_PROVIDER_STATUS_ICON* icon) override;

 private:
  virtual ~QRCredential();
  static void CALLBACK TimerProc(HWND, UINT, UINT_PTR, DWORD);
  void StartTimer();
  void StopTimer();
  void OnTimer();
  std::wstring StatusLine();
  std::wstring LabelText();
  std::wstring lastLabel_;
  HBITMAP CurrentBitmap();

  LONG refs_;
  QRProvider* provider_;  // not owned (the provider owns us)
  CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus_;
  ICredentialProviderCredentialEvents* events_ = nullptr;
  core::Config cfg_;
  std::string currentUrl_;
  HBITMAP lastBitmap_ = nullptr;
  bool shownReady_ = false;
  int retryTick_ = 0;
};

class QRProvider : public ICredentialProvider {
 public:
  QRProvider();
  core::PhoneServer* Server() { return server_; }
  core::PinGuard* Guard() { return &guard_; }
  void RaiseCredentialsChanged();

  // IUnknown
  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  IFACEMETHODIMP_(ULONG) AddRef() override;
  IFACEMETHODIMP_(ULONG) Release() override;

  // ICredentialProvider
  IFACEMETHODIMP SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD flags) override;
  IFACEMETHODIMP SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* cs) override;
  IFACEMETHODIMP Advise(ICredentialProviderEvents* events, UINT_PTR context) override;
  IFACEMETHODIMP UnAdvise() override;
  IFACEMETHODIMP GetFieldDescriptorCount(DWORD* count) override;
  IFACEMETHODIMP GetFieldDescriptorAt(DWORD index, CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** out) override;
  IFACEMETHODIMP GetCredentialCount(DWORD* count, DWORD* defaultIndex, BOOL* autoLogon) override;
  IFACEMETHODIMP GetCredentialAt(DWORD index, ICredentialProviderCredential** out) override;

 private:
  virtual ~QRProvider();
  LONG refs_;
  ICredentialProviderEvents* events_ = nullptr;
  UINT_PTR context_ = 0;
  QRCredential* credential_ = nullptr;
  core::PhoneServer* server_ = nullptr;
  core::PinGuard guard_;
  bool raised_ = false;
};
