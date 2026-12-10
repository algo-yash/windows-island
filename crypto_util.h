// crypto_util.h — SHA-256 (Windows CNG) and Authenticode verification (WinVerifyTrust).
#pragma once

#include <string>

namespace CryptoUtil {

// Lower-case hex SHA-256. Empty string on failure.
std::string Sha256Hex(const std::string& bytes);
std::string Sha256File(const std::wstring& path, std::wstring* err = nullptr);
// Hashes through an already-open handle (from the current position to EOF).
std::string Sha256Handle(void* fileHandle, std::wstring* err = nullptr);

enum class SignatureStatus { Valid, NotSigned, Invalid };

struct SignatureInfo {
    SignatureStatus status = SignatureStatus::NotSigned;
    std::wstring signer;  // leaf certificate subject (simple display name) when Valid
    long code = 0;        // WinVerifyTrust HRESULT
};

// Embedded Authenticode signature of a PE file. Revocation is not checked
// online (an offline PC must still be able to update); expiry and chain are.
SignatureInfo VerifyAuthenticode(const std::wstring& path);

// Update trust policy:
//  - an installer with a broken/invalid signature is always rejected;
//  - if the running app is signed, the installer must be validly signed by the
//    same signer;
//  - if the running app is unsigned (development / unsigned release), SHA-256
//    from the HTTPS manifest is the integrity check.
bool InstallerSignatureAcceptable(const SignatureInfo& self, const SignatureInfo& installer, std::wstring* reason);

}  // namespace CryptoUtil
