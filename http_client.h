// http_client.h — HTTPS-only GET for the updater (WinHTTP), behind an
// interface so the update logic can be tested with a fake transport.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace Http {

struct Response {
    int status = 0;                 // HTTP status, 0 if no response
    std::string body;               // when no sink was given
    std::wstring error;             // transport error (empty on success)
    bool cancelled = false;
    uint64_t totalSize = 0;         // full resource size when known (Content-Length / Content-Range)
    bool partial = false;           // 206: the Range request was honoured
};

// Return false to abort (e.g. a write failed).
using Sink = std::function<bool(const char* data, size_t size)>;
using Progress = std::function<void(uint64_t received, uint64_t total)>;

struct Request {
    std::wstring url;
    std::vector<std::wstring> headers;  // "Name: value"
    uint64_t rangeStart = 0;            // > 0 sends "Range: bytes=N-"
    uint64_t maxBytes = 2u * 1024 * 1024;
    Sink sink;                          // null = collect into Response::body
    Progress progress;
};

class Transport {
public:
    virtual ~Transport() = default;
    // Contract: if req.rangeStart > 0 and the server answers 200 (Range ignored),
    // return status 200 WITHOUT delivering the body to the sink.
    virtual Response Get(const Request& req, std::atomic<bool>* cancel) = 0;
    // Aborts an in-flight Get from another thread (used at shutdown).
    virtual void Abort() {}
};

class WinHttpTransport : public Transport {
public:
    explicit WinHttpTransport(std::wstring userAgent);
    ~WinHttpTransport() override;
    Response Get(const Request& req, std::atomic<bool>* cancel) override;
    void Abort() override;

private:
    std::wstring userAgent_;
    std::mutex mutex_;
    void* activeRequest_ = nullptr;  // HINTERNET of the request in flight
    bool aborted_ = false;
};

bool IsHttpsUrl(const std::wstring& url);
std::wstring HostOf(const std::wstring& url);  // lower-case host, "" if not a valid https URL

}  // namespace Http
