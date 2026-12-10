// http_client.cpp — see http_client.h.
#include "http_client.h"

#include <windows.h>
#include <winhttp.h>

#include <cwctype>

#include "file_util.h"

namespace Http {
namespace {

constexpr DWORD kResolveTimeoutMs = 10000;
constexpr DWORD kConnectTimeoutMs = 10000;
constexpr DWORD kSendTimeoutMs = 15000;
constexpr DWORD kReceiveTimeoutMs = 30000;

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

std::wstring HeaderString(HINTERNET req, DWORD query) {
    DWORD size = 0;
    WinHttpQueryHeaders(req, query, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) return {};
    std::wstring out(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(req, query, WINHTTP_HEADER_NAME_BY_INDEX, &out[0], &size, WINHTTP_NO_HEADER_INDEX))
        return {};
    out.resize(size / sizeof(wchar_t));
    return out;
}

}  // namespace

bool IsHttpsUrl(const std::wstring& url) { return !HostOf(url).empty(); }

std::wstring HostOf(const std::wstring& url) {
    if (url.size() < 9 || _wcsnicmp(url.c_str(), L"https://", 8) != 0 || url.size() > 2048) return {};
    size_t start = 8;
    size_t end = url.find_first_of(L"/?#", start);
    std::wstring authority = url.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
    if (authority.empty() || authority.find(L'@') != std::wstring::npos) return {};  // no userinfo
    size_t colon = authority.find(L':');
    std::wstring host = authority.substr(0, colon);
    if (colon != std::wstring::npos && authority.substr(colon) != L":443") return {};  // default port only
    for (auto& c : host) {
        c = (wchar_t)towlower(c);
        if (!(iswalnum(c) || c == L'.' || c == L'-')) return {};
    }
    if (host.empty() || host.front() == L'.' || host.back() == L'.') return {};
    return host;
}

WinHttpTransport::WinHttpTransport(std::wstring userAgent) : userAgent_(std::move(userAgent)) {}
WinHttpTransport::~WinHttpTransport() = default;

void WinHttpTransport::Abort() {
    std::lock_guard<std::mutex> lock(mutex_);
    aborted_ = true;
    if (activeRequest_) WinHttpCloseHandle((HINTERNET)activeRequest_);  // unblocks a pending call
    activeRequest_ = nullptr;
}

Response WinHttpTransport::Get(const Request& req, std::atomic<bool>* cancel) {
    Response r;
    if (!IsHttpsUrl(req.url)) {
        r.error = L"Refusing a non-HTTPS URL.";
        return r;
    }
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(req.url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        r.error = L"Invalid URL.";
        return r;
    }
    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo) path += std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);

    Handle session, connect;
    session.h = WinHttpOpen(userAgent_.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h)  // AUTOMATIC_PROXY needs Windows 8.1+
        session.h = WinHttpOpen(userAgent_.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        r.error = L"WinHttpOpen failed: " + FileUtil::LastErrorText(GetLastError());
        return r;
    }
    WinHttpSetTimeouts(session.h, kResolveTimeoutMs, kConnectTimeoutMs, kSendTimeoutMs, kReceiveTimeoutMs);
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000 /* TLS 1.3 */;
    if (!WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }
    connect.h = WinHttpConnect(session.h, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect.h) {
        r.error = L"Cannot connect: " + FileUtil::LastErrorText(GetLastError());
        return r;
    }
    HINTERNET request = WinHttpOpenRequest(connect.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request) {
        r.error = L"Cannot create request: " + FileUtil::LastErrorText(GetLastError());
        return r;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (aborted_) {
            WinHttpCloseHandle(request);
            r.cancelled = true;
            return r;
        }
        activeRequest_ = request;
    }
    auto release = [&] {
        std::lock_guard<std::mutex> lock(mutex_);
        if (activeRequest_ == request) {
            WinHttpCloseHandle(request);
            activeRequest_ = nullptr;
        }
    };

    // Follow redirects (GitHub release assets redirect to a CDN) but never downgrade to HTTP.
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));

    std::wstring headers;
    for (const auto& h : req.headers) headers += h + L"\r\n";
    if (req.rangeStart > 0) headers += L"Range: bytes=" + std::to_wstring(req.rangeStart) + L"-\r\n";

    BOOL ok = WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                 headers.empty() ? 0 : (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(request, nullptr);
    if (!ok) {
        DWORD e = GetLastError();
        r.cancelled = (cancel && cancel->load()) || e == ERROR_WINHTTP_OPERATION_CANCELLED;
        r.error = r.cancelled ? L"Cancelled." : L"Network error: " + FileUtil::LastErrorText(e);
        release();
        return r;
    }

    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    r.status = (int)status;
    const uint64_t contentLength = _wcstoui64(HeaderString(request, WINHTTP_QUERY_CONTENT_LENGTH).c_str(), nullptr, 10);
    r.totalSize = contentLength;
    if (status == 206) {
        r.partial = true;
        const std::wstring range = HeaderString(request, WINHTTP_QUERY_CONTENT_RANGE);  // bytes a-b/total
        size_t slash = range.find(L'/');
        if (slash != std::wstring::npos) r.totalSize = _wcstoui64(range.c_str() + slash + 1, nullptr, 10);
    }
    if (status != 200 && status != 206) {
        release();
        return r;  // caller reports the status
    }
    if (req.rangeStart > 0 && status == 200) {
        // The server ignored our Range header. Do not read the body: the caller
        // truncates its partial file and asks again from byte 0.
        release();
        return r;
    }
    if (contentLength > req.maxBytes) {
        r.error = L"The response is larger than allowed.";
        release();
        return r;
    }

    uint64_t received = req.rangeStart * (r.partial ? 1 : 0);
    std::vector<char> buf(64 * 1024);
    for (;;) {
        if (cancel && cancel->load()) {
            r.cancelled = true;
            r.error = L"Cancelled.";
            break;
        }
        DWORD read = 0;
        if (!WinHttpReadData(request, buf.data(), (DWORD)buf.size(), &read)) {
            DWORD e = GetLastError();
            r.cancelled = (cancel && cancel->load()) || e == ERROR_WINHTTP_OPERATION_CANCELLED;
            r.error = r.cancelled ? L"Cancelled." : L"Download interrupted: " + FileUtil::LastErrorText(e);
            break;
        }
        if (read == 0) break;
        received += read;
        if (received > req.maxBytes) {
            r.error = L"The response is larger than allowed.";
            break;
        }
        if (req.sink) {
            if (!req.sink(buf.data(), read)) {
                r.error = L"Could not save the download.";
                break;
            }
        } else {
            r.body.append(buf.data(), read);
        }
        if (req.progress) req.progress(received, r.totalSize);
    }
    release();
    return r;
}

}  // namespace Http
