#pragma once

// A small HTTPS GET on WinHTTP, for the few requests the app makes: the release check, the
// translation files from the project's repository and the exe of an automatic update. Blocking;
// call it from a worker thread.

#include <cstddef>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace stc::core::http {

struct Request {
    std::string url;  // https only
    std::vector<std::pair<std::string, std::string>> headers;
    std::size_t max_bytes = 64 * 1024;  // a longer body is an error
    int connect_timeout_ms = 3000;
    int timeout_ms = 5000;  // for sending, and for each wait on the server
    std::stop_token stop;   // ends the request at once, also in the middle of a wait
};

struct Response {
    int status = 0;     // 0: no answer; `error` says why (technical, for the log)
    std::string body;
    std::string etag;
    std::string error;
};

// Follows redirects between https addresses. Sends the app's name and version and nothing else
// that identifies the user.
Response get(const Request& request);

}  // namespace stc::core::http
