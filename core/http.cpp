#include "core/http.hpp"

#include <windows.h>

#include <winhttp.h>

#include <array>
#include <atomic>
#include <stop_token>
#include <string_view>

#include "core/version.hpp"

namespace stc::core::http {
namespace {

struct Handle {
    std::atomic<HINTERNET> h = nullptr;
    explicit Handle(HINTERNET v) : h(v) {}
    ~Handle() { close(); }
    // Also from another thread: a call that waits on the handle returns with an error.
    void close() {
        if (const HINTERNET old = h.exchange(nullptr); old != nullptr) {
            WinHttpCloseHandle(old);
        }
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

std::wstring widen(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string failed(const char* call) { return std::string(call) + " failed: " + std::to_string(GetLastError()); }

// The ETag header; those are ASCII.
std::string etag_of(HINTERNET request) {
    DWORD size = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &size,
                        WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) {
        return {};
    }
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size,
                             WINHTTP_NO_HEADER_INDEX)) {
        return {};
    }
    std::string out;
    for (const wchar_t c : value) {
        if (c >= L' ' && c < 127) {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

}  // namespace

Response get(const Request& request) {
    Response out;
    const std::wstring url = widen(request.url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        out.error = "not an https address";
        return out;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    const std::wstring agent = widen(std::string("steam-tracer-cleaner/") + kAppVersion);
    const Handle session{WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session) {
        out.error = failed("WinHttpOpen");
        return out;
    }
    WinHttpSetTimeouts(session.h, request.connect_timeout_ms, request.connect_timeout_ms, request.timeout_ms,
                       request.timeout_ms);
    const Handle connection{WinHttpConnect(session.h, host.c_str(), parts.nPort, 0)};
    if (!connection) {
        out.error = failed("WinHttpConnect");
        return out;
    }
    Handle call{WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!call) {
        out.error = failed("WinHttpOpenRequest");
        return out;
    }
    const std::stop_callback on_stop(request.stop, [&call] { call.close(); });
    for (const auto& [name, value] : request.headers) {
        const std::wstring line = widen(name + ": " + value);
        WinHttpAddRequestHeaders(call.h, line.c_str(), static_cast<DWORD>(-1),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }
    if (!WinHttpSendRequest(call.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        out.error = failed("WinHttpSendRequest");
        return out;
    }
    if (!WinHttpReceiveResponse(call.h, nullptr)) {
        out.error = failed("WinHttpReceiveResponse");
        return out;
    }
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(call.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        out.error = failed("WinHttpQueryHeaders");
        return out;
    }
    out.etag = etag_of(call.h);

    std::array<char, 16 * 1024> buffer{};
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(call.h, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            out.error = failed("WinHttpReadData");
            return out;
        }
        if (read == 0) {
            break;
        }
        if (out.body.size() + read > request.max_bytes) {
            out.body.clear();
            out.error = "the answer is longer than " + std::to_string(request.max_bytes) + " bytes";
            return out;
        }
        out.body.append(buffer.data(), read);
    }
    out.status = static_cast<int>(status);
    return out;
}

}  // namespace stc::core::http
