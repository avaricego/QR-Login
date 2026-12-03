// core.h - shared logic for the QR Login credential provider:
// settings (registry), PIN check, saved Windows password, phone web server, QR image.
#pragma once
#ifdef __linux__
#include "../test/winshim.h"  // TEST ONLY: lets the logic run on Linux; the real DLL never uses it
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#endif

#include <string>
#include <vector>

namespace core {

// {96A3F8AB-32AD-46A0-9256-D9D73136A753}
extern const GUID CLSID_QRLoginProvider;

// HKLM\SOFTWARE\QRLock  (written by QRLoginSetup.exe)
extern const wchar_t* const kRegKey;
// LSA secret that holds the Windows password (only SYSTEM/Administrators can read it)
extern const wchar_t* const kSecretName;

struct Config {
  std::wstring name;     // display name (from the lock screen account)
  std::wstring salt;     // hex
  std::wstring pinHash;  // hex, PBKDF2-SHA256 200000
  std::vector<std::wstring> devices;  // "ec:" + base64 public key (X||Y) of each phone app
  std::wstring domain;   // e.g. DESKTOP-ABC or MicrosoftAccount
  std::wstring user;     // e.g. Clint or clint@outlook.com
  DWORD port = 8765;
  DWORD refreshSeconds = 60;
  DWORD pinMax = 8;
  DWORD maxTries = 5;
  DWORD cooldownSeconds = 60;
  DWORD enabled = 1;
};

bool LoadConfig(Config& cfg);
bool AddDevice(const std::wstring& hashHex);

// ---- crypto (Windows CNG) ----
std::string Sha256Hex(const std::string& data);
std::string Pbkdf2Hex(const std::string& pin, const std::string& saltHex, unsigned iterations);
std::string RandomTokenUrlSafe(size_t numBytes);
bool ConstantTimeEquals(const std::string& a, const std::string& b);
bool Base64Decode(const std::string& in, std::vector<unsigned char>& out);
// Checks an ECDSA P-256 / SHA-256 signature. pubXY = 64 bytes (X||Y), derSig = ASN.1 DER from Android.
bool VerifyEcdsaP256(const std::vector<unsigned char>& pubXY, const std::string& message,
                     const std::vector<unsigned char>& derSig);
std::string ToUtf8(const std::wstring& w);
std::wstring FromUtf8(const std::string& s);

// ---- saved Windows password ----
// Reads the saved password. v2: it may be encrypted with this PC's TPM ("TPMo:" + base64).
// tpmFailed (optional) is set when the TPM could not unlock it.
bool ReadSavedPassword(std::wstring& password, bool* tpmFailed = nullptr);

// ---- login history (C:\ProgramData\QRLogin\history.log) ----
void AppendHistory(const std::string& line);
// Phone name saved by "Add phone" (HKLM\SOFTWARE\QRLock\DeviceNames), or "phone".
std::string DeviceName(const std::string& pubB64);
std::string DeviceNameKey(const std::string& pubB64);
void SecureClear(std::wstring& s);

// ---- PIN tries / cooldown (shared by keyboard PIN and phone PIN) ----
class PinGuard {
 public:
  PinGuard();
  ~PinGuard();
  // returns 0 = ok, 1 = wrong (number = tries left), 2 = cooldown (number = seconds left)
  int Check(const std::string& pin, const Config& cfg, int& number);
  int WaitLeft();
  // v2 phone lockout: counts a failed phone try. Returns seconds of cooldown if now locked, else 0.
  int Fail(const Config& cfg);
  void Reset();

 private:
  CRITICAL_SECTION cs_;
  int tries_ = 0;
  ULONGLONG until_ = 0;
};

// ---- phone web server ----
class PhoneServer {
 public:
  explicit PhoneServer(PinGuard* guard);
  ~PhoneServer();
  // Starts the server if Wi-Fi/LAN is connected. Safe to call again.
  void TryStart();
  void Stop();
  bool Ready();
  std::wstring StatusText();      // error text, or empty when ready
  std::string NewQrUrl();         // makes a new one-time token, returns the URL ("" if not ready)
  bool QrExpired();
  int SecondsLeft();
  void SetActive(bool active);
  // phone approval: returns true once after a phone unlocked the PC
  bool TakeApproval();
  bool HasApproval();
  // number matching: the 2-digit number shown on the PC for the current QR code
  std::string Code();

 private:
  static DWORD WINAPI ThreadProc(LPVOID self);
  void Run();
  void HandleClient(SOCKET s);
  std::string HandleGet(const std::string& token);
  std::string HandleApprove(const std::string& token, const std::string& pub, const std::string& sig,
                            const std::string& number);
  std::string HandleChoices(const std::string& token);
  bool TokenOk(const std::string& t);

  PinGuard* guard_;
  CRITICAL_SECTION cs_;
  SOCKET listen_ = INVALID_SOCKET;
  HANDLE thread_ = nullptr;
  volatile LONG stop_ = 0;
  bool wsaStarted_ = false;
  bool active_ = false;
  bool approved_ = false;
  std::string ip_;
  std::string token_;
  std::string code_;      // number shown on the PC
  std::string choices_;   // "47,12,85" - fixed per QR so asking twice reveals nothing
  ULONGLONG tokenTime_ = 0;
  std::wstring error_;
  Config cfg_;
};

std::string LocalIp();

// ---- QR image for the login tile ----
// Draws the QR centered on a white circle-friendly square (fits inside a round crop).
HBITMAP MakeQrBitmap(const std::string& text, int px);
// Plain picture shown when there is no network.
HBITMAP MakeOfflineBitmap(int px);

// ---- Windows logon packing ----
HRESULT PackLogon(const std::wstring& domain, const std::wstring& user, const std::wstring& password,
                  bool unlock, BYTE** out, DWORD* outSize);
HRESULT NegotiateAuthPackage(ULONG* package);

}  // namespace core
