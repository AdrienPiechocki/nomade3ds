#pragma once
#include <atomic>
#include <string>

namespace http {
struct Response {
    long status = 0;
    std::string body, finalUrl, contentType, charset, error;
    bool truncated = false;
    bool ok() const { return error.empty(); }
};
struct Request {
    std::string url;
    std::string postData;
    bool post = false;
    size_t maxBytes = 1024 * 1024;
    const std::atomic<bool>* cancel = nullptr;
    std::atomic<size_t>* progress = nullptr;
};
void init(const std::string& caFile, const std::string& cookieFile);
void shutdown();
void clearCookies();
Response fetch(const Request& req);
}
