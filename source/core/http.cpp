#include "lang.hpp"
#include "http.hpp"
#include "sync.hpp"
#include "text.hpp"
#include <cstdio>
#include <vector>
#include <curl/curl.h>

namespace http {
namespace {
std::string gCa, gCookies;
CURLSH* gShare = nullptr;
Mutex gLocks[CURL_LOCK_DATA_LAST];
const char* kUserAgent = "Mozilla/5.0 (Nintendo 3DS; Mobile) Nomade3DS/1.0";

void lockCb(CURL*, curl_lock_data d, curl_lock_access, void*) { gLocks[d].lock(); }
void unlockCb(CURL*, curl_lock_data d, void*) { gLocks[d].unlock(); }

struct Sink { Response* res; const Request* req; };

size_t onData(char* p, size_t size, size_t n, void* user) {
    Sink* s = static_cast<Sink*>(user);
    size_t len = size * n;
    size_t room = s->req->maxBytes - s->res->body.size();
    if (s->req->progress) s->req->progress->fetch_add(len);
    if (len > room) {
        s->res->body.append(p, room);
        s->res->truncated = true;
        return 0;  // interrompt le transfert : on garde le début
    }
    s->res->body.append(p, len);
    return len;
}

size_t onHeader(char* p, size_t size, size_t n, void* user) {
    Response* res = static_cast<Response*>(user);
    std::string line(p, size * n), low = text::lower(line);
    if (low.compare(0, 5, "http/") == 0) res->allowOrigin.clear();  // redirection suivie
    else if (low.compare(0, 28, "access-control-allow-origin:") == 0) res->allowOrigin = text::trim(line.substr(28));
    return size * n;
}

int onProgress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const Request* r = static_cast<const Request*>(user);
    return r->cancel && r->cancel->load() ? 1 : 0;
}
}

// Les requêtes se suivent sur les mêmes connexions : sur la console, chaque négociation
// TLS coûte cher. Deux réserves, pour ne jamais mêler les requêtes avec et sans cookies.
namespace {
const size_t kIdle = 2;
Mutex gPoolLock;
std::vector<CURL*> gPool[2];

CURL* take(bool cookies) {
    gPoolLock.lock();
    CURL* c = nullptr;
    if (!gPool[cookies].empty()) {
        c = gPool[cookies].back();
        gPool[cookies].pop_back();
    }
    gPoolLock.unlock();
    if (c) curl_easy_reset(c);  // garde les connexions ouvertes
    else c = curl_easy_init();
    return c;
}

void give(CURL* c, bool cookies) {
    gPoolLock.lock();
    bool keep = gPool[cookies].size() < kIdle;
    if (keep) gPool[cookies].push_back(c);
    gPoolLock.unlock();
    if (!keep) curl_easy_cleanup(c);
}
}

void init(const std::string& caFile, const std::string& cookieFile) {
    gCa = caFile;
    gCookies = cookieFile;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    gShare = curl_share_init();
    curl_share_setopt(gShare, CURLSHOPT_LOCKFUNC, lockCb);
    curl_share_setopt(gShare, CURLSHOPT_UNLOCKFUNC, unlockCb);
    curl_share_setopt(gShare, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE);
}

void shutdown() {
    for (auto& pool : gPool) {
        for (CURL* c : pool) curl_easy_cleanup(c);
        pool.clear();
    }
    if (gShare) curl_share_cleanup(gShare);
    gShare = nullptr;
    curl_global_cleanup();
}

void clearCookies() {
    CURL* c = curl_easy_init();
    if (c) {
        curl_easy_setopt(c, CURLOPT_SHARE, gShare);
        curl_easy_setopt(c, CURLOPT_COOKIEFILE, "");
        curl_easy_setopt(c, CURLOPT_COOKIELIST, "ALL");
        curl_easy_cleanup(c);
    }
    remove(gCookies.c_str());
}

Response fetch(const Request& req) {
    Response res;
    res.finalUrl = req.url;
    CURL* c = take(req.cookies);
    if (!c) { res.error = tr("Mémoire insuffisante", "Out of memory"); return res; }
    Sink sink{&res, &req};
    char err[CURL_ERROR_SIZE] = {0};
    curl_easy_setopt(c, CURLOPT_URL, req.url.c_str());
    if (req.cookies) {
        curl_easy_setopt(c, CURLOPT_SHARE, gShare);
        curl_easy_setopt(c, CURLOPT_COOKIEFILE, gCookies.c_str());
        curl_easy_setopt(c, CURLOPT_COOKIEJAR, gCookies.c_str());
    }
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, onHeader);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &res);
    if (req.timeout) curl_easy_setopt(c, CURLOPT_TIMEOUT, req.timeout);
    curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
    // Une redirection ne doit jamais sortir de HTTP(S).
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 64L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &req);
    if (!gCa.empty()) curl_easy_setopt(c, CURLOPT_CAINFO, gCa.c_str());
    curl_slist* headers = curl_slist_append(nullptr, "Accept: text/html,application/xhtml+xml,text/plain,image/png,image/jpeg,image/gif;q=0.9,*/*;q=0.5");
    headers = curl_slist_append(headers, tr("Accept-Language: fr,fr-FR;q=0.9,en;q=0.6", "Accept-Language: en,en-US;q=0.9,fr;q=0.6"));
    if (!req.origin.empty()) headers = curl_slist_append(headers, ("Origin: " + req.origin).c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    if (req.post) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, long(req.postData.size()));
        curl_easy_setopt(c, CURLOPT_COPYPOSTFIELDS, req.postData.c_str());
    }
    CURLcode rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &res.status);
    char* s = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &s) == CURLE_OK && s) res.finalUrl = s;
    s = nullptr;
    if (curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &s) == CURLE_OK && s) {
        std::string ct = text::lower(s);
        res.contentType = text::trim(ct.substr(0, ct.find(';')));
        size_t p = ct.find("charset=");
        if (p != std::string::npos) {
            std::string cs = ct.substr(p + 8, ct.find(';', p) - p - 8);
            std::string clean;
            for (char ch : cs) if (ch != '"' && ch != '\'' && ch != ' ') clean += ch;
            res.charset = clean;
        }
    }
    if (rc != CURLE_OK && !(rc == CURLE_WRITE_ERROR && res.truncated)) {
        if (rc == CURLE_ABORTED_BY_CALLBACK) res.error = tr("Chargement interrompu", "Loading interrupted");
        else if (rc == CURLE_PEER_FAILED_VERIFICATION)
            res.error = tr("Certificat refusé. Vérifiez la date de la console. ", "Certificate rejected. Check the console date. ") + std::string(err);
        else res.error = err[0] ? err : curl_easy_strerror(rc);
    }
    curl_slist_free_all(headers);
    if (req.cookies) curl_easy_setopt(c, CURLOPT_COOKIELIST, "FLUSH");  // écrit le fichier
    // Rien ne doit garder de pointeur vers cette requête.
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, nullptr);
    give(c, req.cookies);
    return res;
}
}
