// crypto_util.cpp — see crypto_util.h.
#include "crypto_util.h"

#include <windows.h>
#include <bcrypt.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

#include <vector>

#include "file_util.h"

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")

namespace CryptoUtil {
namespace {

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
            ok_ = BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0) == 0;
    }
    ~Sha256() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    bool Update(const void* data, ULONG size) {
        return ok_ && BCryptHashData(hash_, (PUCHAR)data, size, 0) == 0;
    }
    std::string FinishHex() {
        if (!ok_) return {};
        UCHAR digest[32];
        if (BCryptFinishHash(hash_, digest, sizeof(digest), 0) != 0) return {};
        static const char* hex = "0123456789abcdef";
        std::string out;
        for (UCHAR b : digest) { out += hex[b >> 4]; out += hex[b & 15]; }
        return out;
    }
private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    bool ok_ = false;
};

}  // namespace

std::string Sha256Hex(const std::string& bytes) {
    Sha256 h;
    if (!h.Update(bytes.data(), (ULONG)bytes.size())) return {};
    return h.FinishHex();
}

std::string Sha256Handle(void* fileHandle, std::wstring* err) {
    Sha256 h;
    std::vector<char> buf(1 << 16);
    for (;;) {
        DWORD read = 0;
        if (!ReadFile((HANDLE)fileHandle, buf.data(), (DWORD)buf.size(), &read, nullptr)) {
            if (err) *err = L"Read failed: " + FileUtil::LastErrorText(GetLastError());
            return {};
        }
        if (read == 0) break;
        if (!h.Update(buf.data(), read)) {
            if (err) *err = L"Hashing failed.";
            return {};
        }
    }
    return h.FinishHex();
}

std::string Sha256File(const std::wstring& path, std::wstring* err) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (err) *err = L"Cannot open " + path + L": " + FileUtil::LastErrorText(GetLastError());
        return {};
    }
    std::string hex = Sha256Handle(f, err);
    CloseHandle(f);
    return hex;
}

SignatureInfo VerifyAuthenticode(const std::wstring& path) {
    SignatureInfo info;
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG rc = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &data);
    info.code = rc;
    if (rc == ERROR_SUCCESS) {
        info.status = SignatureStatus::Valid;
        if (CRYPT_PROVIDER_DATA* prov = WTHelperProvDataFromStateData(data.hWVTStateData)) {
            if (CRYPT_PROVIDER_SGNR* sgnr = WTHelperGetProvSignerFromChain(prov, 0, FALSE, 0)) {
                if (sgnr->csCertChain > 0 && sgnr->pasCertChain && sgnr->pasCertChain[0].pCert) {
                    wchar_t name[512] = {};
                    CertGetNameStringW(sgnr->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr,
                                       name, 512);
                    info.signer = name;
                }
            }
        }
    } else if (rc == TRUST_E_NOSIGNATURE || rc == TRUST_E_SUBJECT_FORM_UNKNOWN ||
               rc == TRUST_E_PROVIDER_UNKNOWN) {
        info.status = SignatureStatus::NotSigned;
    } else {
        info.status = SignatureStatus::Invalid;  // tampered, expired, untrusted root, ...
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &data);
    return info;
}

bool InstallerSignatureAcceptable(const SignatureInfo& self, const SignatureInfo& installer, std::wstring* reason) {
    if (installer.status == SignatureStatus::Invalid) {
        if (reason) *reason = L"The installer's digital signature is invalid.";
        return false;
    }
    if (self.status == SignatureStatus::Valid) {
        if (installer.status != SignatureStatus::Valid) {
            if (reason) *reason = L"The installer is not digitally signed, but this copy of Dynamic Island is.";
            return false;
        }
        if (installer.signer != self.signer) {
            if (reason) *reason = L"The installer is signed by \"" + installer.signer + L"\", not by \"" + self.signer + L"\".";
            return false;
        }
    }
    return true;
}

}  // namespace CryptoUtil
