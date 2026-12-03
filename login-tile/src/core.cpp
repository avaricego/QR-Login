// core.cpp - settings, crypto, saved password, phone web server, QR image, logon packing
#include "core.h"

#ifndef __linux__
#include <ws2tcpip.h>
#include <bcrypt.h>
#include <ntsecapi.h>
#include <credentialprovider.h>
#include <shlwapi.h>
#include <ncrypt.h>
#endif

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>

#include "qr.h"

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#endif
#ifndef SO_EXCLUSIVEADDRUSE
#define SO_EXCLUSIVEADDRUSE ((int)(~SO_REUSEADDR))
#endif

namespace core {

const GUID CLSID_QRLoginProvider = {0x96a3f8ab, 0x32ad, 0x46a0, {0x92, 0x56, 0xd9, 0xd7, 0x31, 0x36, 0xa7, 0x53}};
const wchar_t* const kRegKey = L"SOFTWARE\\QRLock";
const wchar_t* const kSecretName = L"L$QRLockLogonPassword";

// ============================================================ text helpers
std::string ToUtf8(const std::wstring& w) {
  if (w.empty()) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
  return s;
}

std::wstring FromUtf8(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

static std::string Hex(const unsigned char* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; i++) {
    s.push_back(d[p[i] >> 4]);
    s.push_back(d[p[i] & 15]);
  }
  return s;
}

static bool FromHex(const std::string& hex, std::vector<unsigned char>& out) {
  if (hex.size() % 2) return false;
  out.clear();
  for (size_t i = 0; i < hex.size(); i += 2) {
    unsigned v = 0;
    if (sscanf(hex.c_str() + i, "%2x", &v) != 1) return false;
    out.push_back(static_cast<unsigned char>(v));
  }
  return true;
}

bool ConstantTimeEquals(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  unsigned char diff = 0;
  for (size_t i = 0; i < a.size(); i++) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
  return diff == 0;
}

void SecureClear(std::wstring& s) {
  if (!s.empty()) SecureZeroMemory(&s[0], s.size() * sizeof(wchar_t));
  s.clear();
}

// ============================================================ settings (registry)
static std::wstring RegString(HKEY key, const wchar_t* name) {
  DWORD size = 0;
  if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size == 0) return L"";
  std::wstring v(size / sizeof(wchar_t), L'\0');
  if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, &v[0], &size) != ERROR_SUCCESS) return L"";
  v.resize(wcsnlen(v.c_str(), v.size()));
  return v;
}

static DWORD RegDword(HKEY key, const wchar_t* name, DWORD def) {
  DWORD v = 0, size = sizeof(v);
  if (RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS) return def;
  return v;
}

static std::vector<std::wstring> RegMulti(HKEY key, const wchar_t* name) {
  std::vector<std::wstring> out;
  DWORD size = 0;
  if (RegGetValueW(key, nullptr, name, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size == 0) return out;
  std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, L'\0');
  if (RegGetValueW(key, nullptr, name, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS) return out;
  for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) out.push_back(p);
  return out;
}

bool LoadConfig(Config& cfg) {
  HKEY key;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegKey, 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return false;
  cfg.name = RegString(key, L"Name");
  cfg.salt = RegString(key, L"Salt");
  cfg.pinHash = RegString(key, L"PinHash");
  cfg.devices = RegMulti(key, L"Devices");
  cfg.domain = RegString(key, L"Domain");
  cfg.user = RegString(key, L"User");
  cfg.port = RegDword(key, L"Port", 8765);
  cfg.refreshSeconds = RegDword(key, L"RefreshSeconds", 60);
  cfg.pinMax = RegDword(key, L"PinMax", 8);
  cfg.maxTries = RegDword(key, L"MaxPinTries", 5);
  cfg.cooldownSeconds = RegDword(key, L"PinCooldownSeconds", 60);
  cfg.enabled = RegDword(key, L"Enabled", 1);
  RegCloseKey(key);
  if (cfg.refreshSeconds < 15) cfg.refreshSeconds = 15;
  if (cfg.maxTries < 1) cfg.maxTries = 1;
  return !cfg.user.empty();  // QR only: a PIN is no longer needed
}

bool AddDevice(const std::wstring& hashHex) {
  HKEY key;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegKey, 0, KEY_READ | KEY_SET_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return false;
  std::vector<std::wstring> list = RegMulti(key, L"Devices");
  list.push_back(hashHex);
  std::wstring data;
  for (const auto& d : list) {
    data += d;
    data.push_back(L'\0');
  }
  data.push_back(L'\0');
  LONG r = RegSetValueExW(key, L"Devices", 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(data.c_str()),
                          static_cast<DWORD>(data.size() * sizeof(wchar_t)));
  RegCloseKey(key);
  return r == ERROR_SUCCESS;
}

// ============================================================ crypto (CNG)
std::string Sha256Hex(const std::string& data) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  unsigned char out[32] = {0};
  std::string result;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == STATUS_SUCCESS) {
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == STATUS_SUCCESS) {
      if (BCryptHashData(hash, (PUCHAR)data.data(), static_cast<ULONG>(data.size()), 0) == STATUS_SUCCESS &&
          BCryptFinishHash(hash, out, sizeof(out), 0) == STATUS_SUCCESS)
        result = Hex(out, sizeof(out));
      BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
  }
  return result;
}

std::string Pbkdf2Hex(const std::string& pin, const std::string& saltHex, unsigned iterations) {
  std::vector<unsigned char> salt;
  if (!FromHex(saltHex, salt) || salt.empty()) return std::string();
  BCRYPT_ALG_HANDLE alg = nullptr;
  unsigned char out[32] = {0};
  std::string result;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) == STATUS_SUCCESS) {
    if (BCryptDeriveKeyPBKDF2(alg, (PUCHAR)pin.data(), static_cast<ULONG>(pin.size()), salt.data(),
                              static_cast<ULONG>(salt.size()), iterations, out, sizeof(out), 0) == STATUS_SUCCESS)
      result = Hex(out, sizeof(out));
    BCryptCloseAlgorithmProvider(alg, 0);
  }
  return result;
}

std::string RandomTokenUrlSafe(size_t numBytes) {
  std::vector<unsigned char> b(numBytes);
  BCryptGenRandom(nullptr, b.data(), static_cast<ULONG>(b.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::string s;
  size_t i = 0;
  for (; i + 2 < b.size(); i += 3) {
    unsigned v = b[i] << 16 | b[i + 1] << 8 | b[i + 2];
    s += tbl[v >> 18 & 63]; s += tbl[v >> 12 & 63]; s += tbl[v >> 6 & 63]; s += tbl[v & 63];
  }
  if (b.size() - i == 1) {
    unsigned v = b[i] << 16;
    s += tbl[v >> 18 & 63]; s += tbl[v >> 12 & 63];
  } else if (b.size() - i == 2) {
    unsigned v = b[i] << 16 | b[i + 1] << 8;
    s += tbl[v >> 18 & 63]; s += tbl[v >> 12 & 63]; s += tbl[v >> 6 & 63];
  }
  return s;
}

bool Base64Decode(const std::string& in, std::vector<unsigned char>& out) {
  out.clear();
  unsigned v = 0;
  int bits = 0;
  for (char c : in) {
    int d;
    if (c >= 'A' && c <= 'Z') d = c - 'A';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
    else if (c >= '0' && c <= '9') d = c - '0' + 52;
    else if (c == '+' || c == '-') d = 62;
    else if (c == '/' || c == '_') d = 63;
    else if (c == '=' || c == '\r' || c == '\n') continue;
    else return false;
    v = (v << 6) | static_cast<unsigned>(d);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<unsigned char>((v >> bits) & 0xFF));
    }
  }
  return !out.empty();
}

// DER: 30 len 02 lenR R 02 lenS S  ->  32-byte R || 32-byte S
static bool DerToRaw(const std::vector<unsigned char>& der, unsigned char raw[64]) {
  size_t i = 0;
  auto len = [&](size_t& n) -> bool {
    if (i >= der.size()) return false;
    n = der[i++];
    if (n & 0x80) {
      int k = n & 0x7F;
      if (k < 1 || k > 2) return false;
      n = 0;
      while (k--) { if (i >= der.size()) return false; n = (n << 8) | der[i++]; }
    }
    return true;
  };
  size_t n;
  if (i >= der.size() || der[i++] != 0x30 || !len(n) || i + n != der.size()) return false;
  memset(raw, 0, 64);
  for (int part = 0; part < 2; part++) {
    if (i >= der.size() || der[i++] != 0x02 || !len(n) || n == 0 || i + n > der.size()) return false;
    const unsigned char* p = &der[i];
    size_t m = n;
    while (m > 0 && *p == 0) { p++; m--; }  // drop sign padding
    if (m > 32) return false;
    memcpy(raw + part * 32 + (32 - m), p, m);
    i += n;
  }
  return i == der.size();
}

bool VerifyEcdsaP256(const std::vector<unsigned char>& pubXY, const std::string& message,
                     const std::vector<unsigned char>& derSig) {
  unsigned char raw[64];
  if (pubXY.size() != 64 || !DerToRaw(derSig, raw)) return false;
  unsigned char digest[32];
  {
    BCRYPT_ALG_HANDLE h = nullptr;
    BCRYPT_HASH_HANDLE hh = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == STATUS_SUCCESS) {
      if (BCryptCreateHash(h, &hh, nullptr, 0, nullptr, 0, 0) == STATUS_SUCCESS) {
        ok = BCryptHashData(hh, (PUCHAR)message.data(), static_cast<ULONG>(message.size()), 0) == STATUS_SUCCESS &&
             BCryptFinishHash(hh, digest, sizeof(digest), 0) == STATUS_SUCCESS;
        BCryptDestroyHash(hh);
      }
      BCryptCloseAlgorithmProvider(h, 0);
    }
    if (!ok) return false;
  }
#ifdef __linux__
  return ShimVerifyP256(pubXY.data(), digest, raw);
#else
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_KEY_HANDLE key = nullptr;
  bool good = false;
  std::vector<unsigned char> blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
  BCRYPT_ECCKEY_BLOB* hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
  hdr->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
  hdr->cbKey = 32;
  memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), pubXY.data(), 64);
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == STATUS_SUCCESS) {
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(),
                            static_cast<ULONG>(blob.size()), 0) == STATUS_SUCCESS) {
      good = BCryptVerifySignature(key, nullptr, digest, sizeof(digest), raw, sizeof(raw), 0) == STATUS_SUCCESS;
      BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
  }
  return good;
#endif
}

// ============================================================ saved Windows password (LSA secret, v2: TPM)
static const wchar_t* const kTpmKeyName = L"QRLoginPasswordKey";

#ifndef __linux__
// The password was encrypted by QRLoginSetup.exe with an RSA key that lives inside this PC's TPM
// (Microsoft Platform Crypto Provider, machine key). Only this PC's TPM can decrypt it.
static bool TpmDecrypt(const std::vector<unsigned char>& cipher, bool oaep, std::wstring& out) {
  NCRYPT_PROV_HANDLE prov = 0;
  NCRYPT_KEY_HANDLE key = 0;
  bool ok = false;
  if (NCryptOpenStorageProvider(&prov, MS_PLATFORM_CRYPTO_PROVIDER, 0) != ERROR_SUCCESS) return false;
  if (NCryptOpenKey(prov, &key, kTpmKeyName, 0, NCRYPT_MACHINE_KEY_FLAG | NCRYPT_SILENT_FLAG) == ERROR_SUCCESS) {
    BCRYPT_OAEP_PADDING_INFO pad = {BCRYPT_SHA256_ALGORITHM, nullptr, 0};
    void* padInfo = oaep ? &pad : nullptr;
    DWORD flags = (oaep ? NCRYPT_PAD_OAEP_FLAG : NCRYPT_PAD_PKCS1_FLAG) | NCRYPT_SILENT_FLAG;
    DWORD size = 0;
    if (NCryptDecrypt(key, const_cast<PBYTE>(cipher.data()), static_cast<DWORD>(cipher.size()), padInfo, nullptr, 0,
                      &size, flags) == ERROR_SUCCESS && size > 0) {
      std::vector<unsigned char> plain(size);
      if (NCryptDecrypt(key, const_cast<PBYTE>(cipher.data()), static_cast<DWORD>(cipher.size()), padInfo,
                        plain.data(), size, &size, flags) == ERROR_SUCCESS) {
        out.assign(reinterpret_cast<const wchar_t*>(plain.data()), size / sizeof(wchar_t));
        ok = true;
      }
      SecureZeroMemory(plain.data(), plain.size());
    }
    NCryptFreeObject(key);
  }
  NCryptFreeObject(prov);
  return ok;
}
#else
static bool TpmDecrypt(const std::vector<unsigned char>&, bool, std::wstring&) { return false; }  // no TPM in tests
#endif

bool ReadSavedPassword(std::wstring& password, bool* tpmFailed) {
  password.clear();
  if (tpmFailed) *tpmFailed = false;
  LSA_OBJECT_ATTRIBUTES oa;
  ZeroMemory(&oa, sizeof(oa));
  LSA_HANDLE policy = nullptr;
  if (LsaOpenPolicy(nullptr, &oa, POLICY_GET_PRIVATE_INFORMATION, &policy) != STATUS_SUCCESS) return false;
  LSA_UNICODE_STRING key;
  key.Buffer = const_cast<PWSTR>(kSecretName);
  key.Length = static_cast<USHORT>(wcslen(kSecretName) * sizeof(wchar_t));
  key.MaximumLength = key.Length + sizeof(wchar_t);
  PLSA_UNICODE_STRING data = nullptr;
  bool ok = false;
  if (LsaRetrievePrivateData(policy, &key, &data) == STATUS_SUCCESS && data) {
    if (data->Buffer && data->Length) {
      password.assign(data->Buffer, data->Length / sizeof(wchar_t));
      ok = true;
    }
    if (data->Buffer) SecureZeroMemory(data->Buffer, data->Length);
    LsaFreeMemory(data);
  }
  LsaClose(policy);

  // v2: "TPMo:<base64>" (RSA-OAEP-SHA256) or "TPMp:<base64>" (RSA-PKCS1) = encrypted by the TPM
  if (ok && password.size() > 5 && password.compare(0, 3, L"TPM") == 0 && password[4] == L':') {
    bool oaep = password[3] == L'o';
    std::vector<unsigned char> cipher;
    bool decoded = Base64Decode(ToUtf8(password.substr(5)), cipher);
    SecureClear(password);
    if (!decoded || !TpmDecrypt(cipher, oaep, password)) {
      SecureClear(password);
      if (tpmFailed) *tpmFailed = true;
      return false;
    }
  }
  return ok;
}

// ============================================================ login history
#ifndef __linux__
static std::wstring HistoryPath(bool old) {
  wchar_t dir[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"ProgramData", dir, MAX_PATH);
  std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(dir) : std::wstring(L"C:\\ProgramData");
  base += L"\\QRLogin";
  CreateDirectoryW(base.c_str(), nullptr);
  return base + (old ? L"\\history.old.log" : L"\\history.log");
}
#endif

void AppendHistory(const std::string& line) {
  SYSTEMTIME t;
  GetLocalTime(&t);
  char stamp[64];
  snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
           t.wSecond);
#ifndef __linux__
  std::wstring path = HistoryPath(false);
  WIN32_FILE_ATTRIBUTE_DATA fa;
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 200 * 1024) {
    std::wstring old = HistoryPath(true);
    MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);  // keep the file small
  }
  FILE* f = _wfopen(path.c_str(), L"ab");
#else
  FILE* f = fopen("/tmp/cptest/history.log", "ab");
#endif
  if (!f) return;
  std::string out = std::string(stamp) + line + "\r\n";
  fwrite(out.data(), 1, out.size(), f);
  fclose(f);
}

std::string DeviceNameKey(const std::string& pubB64) {
  return Sha256Hex(pubB64).substr(0, 16);
}

std::string DeviceName(const std::string& pubB64) {
  HKEY key;
  std::string name = "phone";
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\QRLock\\DeviceNames", 0, KEY_READ | KEY_WOW64_64KEY, &key) ==
      ERROR_SUCCESS) {
    std::wstring v = RegString(key, FromUtf8(DeviceNameKey(pubB64)).c_str());
    if (!v.empty()) name = ToUtf8(v);
    RegCloseKey(key);
  }
  // keep the log on one line
  for (char& c : name)
    if (c == '\r' || c == '\n') c = ' ';
  return name;
}

// ============================================================ PIN tries / cooldown
PinGuard::PinGuard() { InitializeCriticalSection(&cs_); }
PinGuard::~PinGuard() { DeleteCriticalSection(&cs_); }

int PinGuard::WaitLeft() {
  EnterCriticalSection(&cs_);
  ULONGLONG now = GetTickCount64();
  int left = now < until_ ? static_cast<int>((until_ - now + 999) / 1000) : 0;
  LeaveCriticalSection(&cs_);
  return left;
}

int PinGuard::Check(const std::string& pin, const Config& cfg, int& number) {
  EnterCriticalSection(&cs_);
  int result;
  ULONGLONG now = GetTickCount64();
  if (now < until_) {
    number = static_cast<int>((until_ - now + 999) / 1000);
    result = 2;
  } else if (!pin.empty() && ConstantTimeEquals(Pbkdf2Hex(pin, ToUtf8(cfg.salt), 200000), ToUtf8(cfg.pinHash))) {
    tries_ = 0;
    number = 0;
    result = 0;
  } else {
    tries_++;
    if (tries_ >= static_cast<int>(cfg.maxTries)) {
      tries_ = 0;
      until_ = now + cfg.cooldownSeconds * 1000ULL;
      number = static_cast<int>(cfg.cooldownSeconds);
      result = 2;
    } else {
      number = static_cast<int>(cfg.maxTries) - tries_;
      result = 1;
    }
  }
  LeaveCriticalSection(&cs_);
  return result;
}

int PinGuard::Fail(const Config& cfg) {
  EnterCriticalSection(&cs_);
  ULONGLONG now = GetTickCount64();
  int left = 0;
  if (now < until_) {
    left = static_cast<int>((until_ - now + 999) / 1000);
  } else if (++tries_ >= static_cast<int>(cfg.maxTries)) {
    tries_ = 0;
    until_ = now + cfg.cooldownSeconds * 1000ULL;
    left = static_cast<int>(cfg.cooldownSeconds);
  }
  LeaveCriticalSection(&cs_);
  return left;
}

void PinGuard::Reset() {
  EnterCriticalSection(&cs_);
  tries_ = 0;
  LeaveCriticalSection(&cs_);
}

// ============================================================ phone web server
static int RandomBelow(int n) {
  unsigned int r = 0;
  BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&r), sizeof(r), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  return static_cast<int>(r % static_cast<unsigned int>(n));
}

std::string LocalIp() {
  std::string ip = "127.0.0.1";
  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) return ip;
  sockaddr_in dst;
  ZeroMemory(&dst, sizeof(dst));
  dst.sin_family = AF_INET;
  dst.sin_port = htons(80);
  inet_pton(AF_INET, "8.8.8.8", &dst.sin_addr);  // no data is sent; just picks the right network
  if (connect(s, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == 0) {
    sockaddr_in me;
    socklen_t len = sizeof(me);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&me), &len) == 0) {
      char buf[64] = {0};
      if (inet_ntop(AF_INET, &me.sin_addr, buf, sizeof(buf))) ip = buf;
    }
  }
  closesocket(s);
  return ip;
}

PhoneServer::PhoneServer(PinGuard* guard) : guard_(guard) { InitializeCriticalSection(&cs_); }

PhoneServer::~PhoneServer() {
  Stop();
  if (wsaStarted_) WSACleanup();
  DeleteCriticalSection(&cs_);
}

void PhoneServer::TryStart() {
  Config cfg;
  LoadConfig(cfg);
  if (!wsaStarted_) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
      EnterCriticalSection(&cs_);
      error_ = L"Network is not available - type your PIN instead";
      LeaveCriticalSection(&cs_);
      return;
    }
    wsaStarted_ = true;
  }
  std::string ip = LocalIp();
  EnterCriticalSection(&cs_);
  cfg_ = cfg;
  if (ip.compare(0, 4, "127.") == 0) {
    error_ = L"Waiting for Wi-Fi/LAN connection...  (type your PIN instead)";
    LeaveCriticalSection(&cs_);
    return;
  }
  LeaveCriticalSection(&cs_);

  if (listen_ == INVALID_SOCKET) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    BOOL yes = TRUE;
    bool ok = s != INVALID_SOCKET;
    if (ok) setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr;
    ZeroMemory(&addr, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<u_short>(cfg.port));
    if (ok) ok = bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && listen(s, 8) == 0;
    if (!ok) {
      if (s != INVALID_SOCKET) closesocket(s);
      EnterCriticalSection(&cs_);
      wchar_t msg[128];
      swprintf(msg, 128, L"Port %lu is busy - retrying...  (type your PIN instead)", cfg.port);
      error_ = msg;
      LeaveCriticalSection(&cs_);
      return;
    }
    listen_ = s;
    InterlockedExchange(&stop_, 0);
    thread_ = CreateThread(nullptr, 0, ThreadProc, this, 0, nullptr);
    if (!thread_) {
      closesocket(listen_);
      listen_ = INVALID_SOCKET;
      EnterCriticalSection(&cs_);
      error_ = L"Could not start the phone login - type your PIN instead";
      LeaveCriticalSection(&cs_);
      return;
    }
  }
  EnterCriticalSection(&cs_);
  ip_ = ip;
  error_.clear();
  LeaveCriticalSection(&cs_);
}

void PhoneServer::Stop() {
  InterlockedExchange(&stop_, 1);
  if (thread_) {
    WaitForSingleObject(thread_, 5000);
    CloseHandle(thread_);
    thread_ = nullptr;
  }
  if (listen_ != INVALID_SOCKET) {
    closesocket(listen_);
    listen_ = INVALID_SOCKET;
  }
}

bool PhoneServer::Ready() {
  EnterCriticalSection(&cs_);
  bool r = error_.empty() && listen_ != INVALID_SOCKET;
  LeaveCriticalSection(&cs_);
  return r;
}

std::wstring PhoneServer::StatusText() {
  EnterCriticalSection(&cs_);
  std::wstring e = error_;
  if (e.empty() && listen_ == INVALID_SOCKET) e = L"Starting phone login...";
  LeaveCriticalSection(&cs_);
  return e;
}

std::string PhoneServer::NewQrUrl() {
  if (!Ready()) return std::string();
  EnterCriticalSection(&cs_);
  token_ = RandomTokenUrlSafe(16);
  tokenTime_ = GetTickCount64();
  // number matching: the PC shows one number, the phone shows it among two others
  int nums[3];
  nums[0] = 10 + RandomBelow(90);
  do nums[1] = 10 + RandomBelow(90); while (nums[1] == nums[0]);
  do nums[2] = 10 + RandomBelow(90); while (nums[2] == nums[0] || nums[2] == nums[1]);
  code_ = std::to_string(nums[0]);
  for (int i = 2; i > 0; i--) {  // shuffle
    int j = RandomBelow(i + 1);
    int t = nums[i];
    nums[i] = nums[j];
    nums[j] = t;
  }
  choices_ = std::to_string(nums[0]) + "," + std::to_string(nums[1]) + "," + std::to_string(nums[2]);
  char port[16];
  snprintf(port, sizeof(port), "%lu", cfg_.port);
  std::string url = "http://" + ip_ + ":" + port + "/u?t=" + token_;
  LeaveCriticalSection(&cs_);
  return url;
}

bool PhoneServer::QrExpired() {
  EnterCriticalSection(&cs_);
  bool e = token_.empty() || GetTickCount64() - tokenTime_ >= cfg_.refreshSeconds * 1000ULL;
  LeaveCriticalSection(&cs_);
  return e;
}

int PhoneServer::SecondsLeft() {
  EnterCriticalSection(&cs_);
  long long left = static_cast<long long>(cfg_.refreshSeconds) * 1000LL - static_cast<long long>(GetTickCount64() - tokenTime_);
  LeaveCriticalSection(&cs_);
  return left > 0 ? static_cast<int>(left / 1000) : 0;
}

void PhoneServer::SetActive(bool active) {
  EnterCriticalSection(&cs_);
  active_ = active;
  LeaveCriticalSection(&cs_);
}

bool PhoneServer::TakeApproval() {
  EnterCriticalSection(&cs_);
  bool a = approved_;
  approved_ = false;
  LeaveCriticalSection(&cs_);
  return a;
}

bool PhoneServer::HasApproval() {
  EnterCriticalSection(&cs_);
  bool a = approved_;
  LeaveCriticalSection(&cs_);
  return a;
}

std::string PhoneServer::Code() {
  EnterCriticalSection(&cs_);
  std::string c = token_.empty() ? std::string() : code_;
  LeaveCriticalSection(&cs_);
  return c;
}

bool PhoneServer::TokenOk(const std::string& t) {
  EnterCriticalSection(&cs_);
  bool ok = active_ && !token_.empty() && ConstantTimeEquals(t, token_) &&
            GetTickCount64() - tokenTime_ < (cfg_.refreshSeconds + 10) * 1000ULL;
  LeaveCriticalSection(&cs_);
  return ok;
}

DWORD WINAPI PhoneServer::ThreadProc(LPVOID self) {
  static_cast<PhoneServer*>(self)->Run();
  return 0;
}

void PhoneServer::Run() {
  while (!stop_) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(listen_, &set);
    timeval tv = {0, 500000};
    int r = select(static_cast<int>(listen_) + 1, &set, nullptr, nullptr, &tv);  // first value is ignored on Windows
    if (stop_) break;
    if (r <= 0) continue;
    SOCKET c = accept(listen_, nullptr, nullptr);
    if (c == INVALID_SOCKET) continue;
    HandleClient(c);  // one at a time: simple, and stops cleanly
    closesocket(c);
  }
}

static std::string UrlDecode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '+') {
      out += ' ';
    } else if (s[i] == '%' && i + 2 < s.size() && isxdigit(static_cast<unsigned char>(s[i + 1])) &&
               isxdigit(static_cast<unsigned char>(s[i + 2]))) {
      out += static_cast<char>(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}

static std::string FormValue(const std::string& form, const std::string& key) {
  size_t start = 0;
  while (start <= form.size()) {
    size_t amp = form.find('&', start);
    std::string pair = form.substr(start, amp == std::string::npos ? std::string::npos : amp - start);
    size_t eq = pair.find('=');
    if (UrlDecode(pair.substr(0, eq)) == key) return eq == std::string::npos ? "" : UrlDecode(pair.substr(eq + 1));
    if (amp == std::string::npos) break;
    start = amp + 1;
  }
  return "";
}

static std::string HtmlEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&#39;"; break;
      default: o += c;
    }
  }
  return o;
}

static const char* kPage =
    "<!doctype html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'><title>PC Login</title><style>"
    "body{font-family:system-ui,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center}"
    ".card{background:#1e293b;padding:28px;border-radius:16px;width:85%;max-width:360px;text-align:center}"
    "input{font-size:28px;width:100%;box-sizing:border-box;padding:12px;border:0;border-radius:10px;text-align:center;letter-spacing:8px;margin:14px 0}"
    "button{font-size:18px;width:100%;padding:14px;border:0;border-radius:10px;background:#3b82f6;color:#fff}"
    ".btn{display:block;font-size:20px;padding:18px;margin:18px 0 8px;border-radius:12px;background:#3b82f6;color:#fff;text-decoration:none;font-weight:600}"
    ".err{color:#f87171}.ok{color:#4ade80}.muted{color:#94a3b8;font-size:14px}"
    "</style></head><body><div class='card'>%BODY%</div></body></html>";

static std::string Expired() {
  return "<h2>&#8987; QR code expired</h2><p class='muted'>Scan the new QR code on the PC screen.</p>";
}

std::string PhoneServer::HandleGet(const std::string& t) {
  if (!TokenOk(t)) return Expired();
  char port[16];
  EnterCriticalSection(&cs_);
  tokenTime_ = GetTickCount64();  // someone scanned it: give them a full minute for the fingerprint
  snprintf(port, sizeof(port), "%lu", cfg_.port);
  std::string host = ip_ + ":" + port;
  LeaveCriticalSection(&cs_);
  std::string intent = "intent://" + host + "/u?t=" + t +
                       "#Intent;scheme=qrlogin;package=com.qrlogin.app;"
                       "S.browser_fallback_url=http%3A%2F%2F" + host + "%2Fnoapp;end";
  return "<h2>&#128274; Sign in to the PC</h2>"
         "<a class='btn' href='" + HtmlEscape(intent) + "'>&#128070; Sign in with fingerprint</a>"
         "<p class='muted'>Opens the QR Login app on this phone.</p>";
}

static std::string NoApp() {
  return "<h2 class='err'>&#128241; QR Login app not installed</h2>"
         "<p class='muted'>Sign in to the PC with your password, open QRLoginSetup.exe and click "
         "&quot;Add phone&quot;. Scan that QR code to download the app.</p>";
}

// GET /choices?t=token  ->  "OK 47,12,85" (the app asks you which one is on the PC screen)
std::string PhoneServer::HandleChoices(const std::string& t) {
  if (!TokenOk(t)) return "ERR QR code expired. Scan the new QR code on the PC.";
  int wait = guard_ ? guard_->WaitLeft() : 0;
  if (wait > 0) return "ERR Too many wrong tries. Wait " + std::to_string(wait) + " seconds.";
  EnterCriticalSection(&cs_);
  tokenTime_ = GetTickCount64();  // someone scanned it: give them a full minute
  std::string c = choices_;
  LeaveCriticalSection(&cs_);
  return "OK " + c;
}

// The QR code is used up after a failed try (so guessing the number does not work).
static void Burn(CRITICAL_SECTION* cs, std::string& token) {
  EnterCriticalSection(cs);
  token.clear();
  LeaveCriticalSection(cs);
}

// POST /approve  t=token  n=number  pub=base64(X||Y)
//   sig=base64(DER of SHA256withECDSA over "QRLOGIN|"+t+"|"+n), made by the phone's key after the fingerprint
std::string PhoneServer::HandleApprove(const std::string& t, const std::string& pub, const std::string& sig,
                                       const std::string& n) {
  if (!TokenOk(t)) return "ERR QR code expired. Scan the new QR code on the PC.";
  Config cfg;
  if (!LoadConfig(cfg)) return "ERR QR Login is not set up on this PC.";
  int wait = guard_ ? guard_->WaitLeft() : 0;
  if (wait > 0) return "ERR Too many wrong tries. Wait " + std::to_string(wait) + " seconds.";
  if (n.empty()) return "ERR Please update the QR Login app on your phone (number matching).";

  std::string who = DeviceName(pub);
  std::wstring want = L"ec:" + FromUtf8(pub);
  bool known = false;
  for (const auto& d : cfg.devices)
    if (d == want) known = true;
  std::string err;
  if (!known) {
    err = "ERR This phone is not added to this PC. Use \"Add phone\" in QRLoginSetup.exe.";
    who = "unknown phone";
  } else {
    std::vector<unsigned char> key, der;
    if (!Base64Decode(pub, key) || !Base64Decode(sig, der) || !VerifyEcdsaP256(key, "QRLOGIN|" + t + "|" + n, der))
      err = "ERR Fingerprint signature was not valid.";
  }
  if (err.empty()) {
    EnterCriticalSection(&cs_);
    bool match = !code_.empty() && ConstantTimeEquals(n, code_);
    LeaveCriticalSection(&cs_);
    if (!match) err = "ERR Wrong number. Look at the PC screen and scan the new QR code.";
  }
  if (!err.empty()) {
    Burn(&cs_, token_);
    int locked = guard_ ? guard_->Fail(cfg) : 0;
    AppendHistory("FAILED  " + who + "  (" + err.substr(4) + ")");
    if (locked > 0) {
      AppendHistory("LOCKED  phone sign-in paused for " + std::to_string(locked) + " seconds");
      return "ERR Too many wrong tries. Wait " + std::to_string(locked) + " seconds.";
    }
    return err;
  }

  EnterCriticalSection(&cs_);
  bool stillOk = !token_.empty() && ConstantTimeEquals(t, token_);
  if (stillOk) {
    token_.clear();  // one-time use
    approved_ = true;
  }
  LeaveCriticalSection(&cs_);
  if (!stillOk) return "ERR QR code expired. Scan the new QR code on the PC.";
  if (guard_) guard_->Reset();
  AppendHistory("OK      " + who);
  return "OK";
}

void PhoneServer::HandleClient(SOCKET s) {
  DWORD timeout = 5000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

  std::string req;
  char buf[1024];
  size_t headerEnd = std::string::npos;
  while (req.size() < 8192) {
    int n = recv(s, buf, sizeof(buf), 0);
    if (n <= 0) return;
    req.append(buf, n);
    headerEnd = req.find("\r\n\r\n");
    if (headerEnd != std::string::npos) break;
  }
  if (headerEnd == std::string::npos) return;

  std::string head = req.substr(0, headerEnd);
  std::string body = req.substr(headerEnd + 4);
  size_t sp1 = head.find(' ');
  size_t sp2 = sp1 == std::string::npos ? std::string::npos : head.find(' ', sp1 + 1);
  if (sp2 == std::string::npos) return;
  std::string method = head.substr(0, sp1);
  std::string target = head.substr(sp1 + 1, sp2 - sp1 - 1);

  long contentLength = 0;
  size_t pos = head.find("\r\n");
  while (pos != std::string::npos && pos < head.size()) {
    size_t next = head.find("\r\n", pos + 2);
    std::string line = head.substr(pos + 2, next == std::string::npos ? std::string::npos : next - pos - 2);
    size_t colon = line.find(':');
    if (colon != std::string::npos) {
      std::string name = line.substr(0, colon);
      std::string value = line.substr(colon + 1);
      while (!value.empty() && value[0] == ' ') value.erase(0, 1);
      if (_stricmp(name.c_str(), "Content-Length") == 0) contentLength = strtol(value.c_str(), nullptr, 10);
    }
    pos = next;
  }

  int status = 200;
  std::string html;
  bool plain = false;
  if (contentLength < 0 || contentLength > 2000) {
    status = 400;
    html = "<h2>Bad request</h2>";
  } else {
    while (static_cast<long>(body.size()) < contentLength) {
      int n = recv(s, buf, sizeof(buf), 0);
      if (n <= 0) break;
      body.append(buf, n);
    }
    size_t q = target.find('?');
    std::string path = target.substr(0, q);
    std::string query = q == std::string::npos ? "" : target.substr(q + 1);
    if (method == "GET" && path == "/u") {
      html = HandleGet(FormValue(query, "t"));
    } else if (method == "GET" && path == "/noapp") {
      html = NoApp();
    } else if (method == "POST" && path == "/approve") {
      plain = true;
      html = HandleApprove(FormValue(body, "t"), FormValue(body, "pub"), FormValue(body, "sig"),
                           FormValue(body, "n"));
    } else if (method == "GET" && path == "/choices") {
      plain = true;
      html = HandleChoices(FormValue(query, "t"));
    } else {
      status = 404;
      html = "<h2>Not found</h2>";
    }
  }

  std::string page = html;
  if (!plain) {
    page = kPage;
    page.replace(page.find("%BODY%"), 6, html);
  }
  char head2[256];
  snprintf(head2, sizeof(head2),
           "HTTP/1.1 %d %s\r\nContent-Type: %s; charset=utf-8\r\nCache-Control: no-store\r\n"
           "Connection: close\r\nContent-Length: %zu\r\n",
           status, status == 200 ? "OK" : (status == 404 ? "Not Found" : "Bad Request"),
           plain ? "text/plain" : "text/html", page.size());
  std::string out = head2;
  out += "\r\n" + page;
  size_t sent = 0;
  while (sent < out.size()) {
    int n = send(s, out.data() + sent, static_cast<int>(out.size() - sent), 0);
    if (n <= 0) break;
    sent += n;
  }
  shutdown(s, SD_SEND);
}

// ============================================================ QR image
static HBITMAP NewDib(int px, uint32_t** bits) {
  BITMAPINFO bi;
  ZeroMemory(&bi, sizeof(bi));
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = px;
  bi.bmiHeader.biHeight = -px;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* p = nullptr;
  HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
  *bits = static_cast<uint32_t*>(p);
  return bmp;
}

static uint32_t Mix(uint32_t a, uint32_t b, double t) {
  auto ch = [&](int shift) {
    double x = ((a >> shift) & 255) + ((((b >> shift) & 255) - (double)((a >> shift) & 255)) * t);
    return static_cast<uint32_t>(x < 0 ? 0 : x > 255 ? 255 : x) << shift;
  };
  return 0xFF000000 | ch(16) | ch(8) | ch(0);
}

static void FillXpBackground(uint32_t* bits, int px) {
  for (int y = 0; y < px; y++) {
    uint32_t c = Mix(0xFF7A98E8, 0xFF3F5FCF, static_cast<double>(y) / (px - 1));  // XP blue gradient
    for (int x = 0; x < px; x++) bits[y * px + x] = c;
  }
}

static void FillRect(uint32_t* bits, int px, int x0, int y0, int w, int h, uint32_t c) {
  for (int y = y0; y < y0 + h; y++)
    for (int x = x0; x < x0 + w; x++)
      if (x >= 0 && y >= 0 && x < px && y < px) bits[y * px + x] = c;
}

HBITMAP MakeQrBitmap(const std::string& text, int px) {
  int n = 0;
  std::vector<bool> grid = qr::Encode(text, qr::MEDIUM, n);
  if (n == 0) return MakeOfflineBitmap(px);
  uint32_t* bits = nullptr;
  HBITMAP bmp = NewDib(px, &bits);
  if (!bmp || !bits) return bmp;
  // Full-size QR: white card filling the whole tile, thin orange XP frame on the edge
  int frame = px / 80 < 2 ? 2 : px / 80;
  FillRect(bits, px, 0, 0, px, px, 0xFFF99736);                                  // orange frame
  FillRect(bits, px, frame, frame, px - 2 * frame, px - 2 * frame, 0xFFFFFFFF);  // white
  int inner = px - 2 * frame;
  int module = inner / (n + 4);  // keep a 2-module white quiet zone on each side
  if (module < 1) module = 1;
  int side = module * n;
  int q0 = frame + (inner - side) / 2;
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++)
      if (grid[y * n + x]) FillRect(bits, px, q0 + x * module, q0 + y * module, module, module, 0xFF000000);
  GdiFlush();
  return bmp;
}

HBITMAP MakeOfflineBitmap(int px) {
  uint32_t* bits = nullptr;
  HBITMAP bmp = NewDib(px, &bits);
  if (!bmp || !bits) return bmp;
  FillXpBackground(bits, px);
  HDC dc = CreateCompatibleDC(nullptr);
  if (dc) {
    HGDIOBJ old = SelectObject(dc, bmp);
    HFONT font = CreateFontW(-px / 4, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Tahoma");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT r = {0, 0, px, px};
    DrawTextW(dc, L"QR", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, old);
    DeleteDC(dc);
  }
  GdiFlush();
  for (int i = 0; i < px * px; i++) bits[i] |= 0xFF000000;  // GDI clears alpha; make it opaque again
  return bmp;
}

// ============================================================ logon packing (Kerberos/Negotiate)
HRESULT PackLogon(const std::wstring& domain, const std::wstring& user, const std::wstring& password, bool unlock,
                  BYTE** out, DWORD* outSize) {
  *out = nullptr;
  *outSize = 0;
  DWORD cbDomain = static_cast<DWORD>(domain.size() * sizeof(wchar_t));
  DWORD cbUser = static_cast<DWORD>(user.size() * sizeof(wchar_t));
  DWORD cbPass = static_cast<DWORD>(password.size() * sizeof(wchar_t));
  if (cbDomain > 0xFFFE || cbUser > 0xFFFE || cbPass > 0xFFFE) return E_INVALIDARG;
  DWORD cb = sizeof(KERB_INTERACTIVE_UNLOCK_LOGON) + cbDomain + cbUser + cbPass;
  auto* k = static_cast<KERB_INTERACTIVE_UNLOCK_LOGON*>(CoTaskMemAlloc(cb));
  if (!k) return E_OUTOFMEMORY;
  ZeroMemory(k, cb);
  KERB_INTERACTIVE_LOGON* kil = &k->Logon;
  kil->MessageType = unlock ? KerbWorkstationUnlockLogon : KerbInteractiveLogon;
  BYTE* p = reinterpret_cast<BYTE*>(k) + sizeof(KERB_INTERACTIVE_UNLOCK_LOGON);

  auto pack = [&](const std::wstring& s, DWORD bytes, UNICODE_STRING& us) {
    us.Length = static_cast<USHORT>(bytes);
    us.MaximumLength = static_cast<USHORT>(bytes);
    if (bytes) memcpy(p, s.data(), bytes);
    // relative offset from the start of the buffer (required by LogonUI)
    us.Buffer = reinterpret_cast<PWSTR>(p - reinterpret_cast<BYTE*>(k));
    p += bytes;
  };
  pack(domain, cbDomain, kil->LogonDomainName);
  pack(user, cbUser, kil->UserName);
  pack(password, cbPass, kil->Password);
  *out = reinterpret_cast<BYTE*>(k);
  *outSize = cb;
  return S_OK;
}

HRESULT NegotiateAuthPackage(ULONG* package) {
  HANDLE lsa = nullptr;
  if (LsaConnectUntrusted(&lsa) != STATUS_SUCCESS) return E_FAIL;
  LSA_STRING name;
  name.Buffer = const_cast<PCHAR>("Negotiate");
  name.Length = static_cast<USHORT>(strlen(name.Buffer));
  name.MaximumLength = name.Length + 1;
  ULONG pkg = 0;
  NTSTATUS st = LsaLookupAuthenticationPackage(lsa, &name, &pkg);
  LsaDeregisterLogonProcess(lsa);
  if (st != STATUS_SUCCESS) return E_FAIL;
  *package = pkg;
  return S_OK;
}

}  // namespace core
