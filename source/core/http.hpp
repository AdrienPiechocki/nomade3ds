#pragma once
#include <atomic>
#include <string>

namespace http {
struct Response {
    long status = 0;
    std::string body, finalUrl, contentType, charset, error;
    std::string allowOrigin;  // en-tête Access-Control-Allow-Origin
    bool truncated = false;
    bool ok() const { return error.empty(); }
};
struct Request {
    std::string url;
    std::string postData;
    bool post = false;
    bool cookies = true;
    std::string origin;  // en-tête Origin (requêtes d'un script vers un autre site)
    long timeout = 0;    // durée totale maximale en secondes, 0 : sans limite
    size_t maxBytes = 1024 * 1024;
    const std::atomic<bool>* cancel = nullptr;
    std::atomic<size_t>* progress = nullptr;
};
void init(const std::string& caFile, const std::string& cookieFile);
void shutdown();
void clearCookies();
Response fetch(const Request& req);
}
