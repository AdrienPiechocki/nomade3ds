#include "url.hpp"
#include <cstdlib>
#include "text.hpp"
#include <cctype>
#include <vector>

namespace url {
namespace {
std::string schemeOf(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '+' || s[i] == '-' || s[i] == '.')) i++;
    if (i == 0 || i >= s.size() || s[i] != ':') return "";
    return text::lower(s.substr(0, i));
}

std::string normalizePath(const std::string& p) {
    std::vector<std::string> out;
    size_t i = 1;
    bool trailing = false;
    while (i <= p.size()) {
        size_t j = p.find('/', i);
        if (j == std::string::npos) j = p.size();
        std::string seg = p.substr(i, j - i);
        bool last = j == p.size();
        if (seg == "..") { if (!out.empty()) out.pop_back(); trailing = last; }
        else if (seg == ".") trailing = last;
        else { out.push_back(seg); trailing = false; }
        i = j + 1;
    }
    std::string r;
    for (const auto& s : out) r += "/" + s;
    if (trailing || r.empty()) r += "/";
    return r;
}
}

std::string withoutFragment(const std::string& u) { return u.substr(0, u.find('#')); }

std::string fragment(const std::string& u) {
    size_t h = u.find('#');
    return h == std::string::npos ? "" : u.substr(h + 1);
}

std::string resolve(const std::string& base, const std::string& refIn) {
    std::string ref;
    for (char c : text::trim(refIn)) {
        if (c == '\n' || c == '\r' || c == '\t') continue;
        if (c == ' ') ref += "%20";
        else ref += c;
    }
    if (ref.empty()) return withoutFragment(base);
    if (!schemeOf(ref).empty()) return ref;
    size_t colon = base.find("://");
    if (colon == std::string::npos) return ref;
    std::string scheme = base.substr(0, colon);
    if (ref.compare(0, 2, "//") == 0) return scheme + ":" + ref;
    if (ref[0] == '#') return withoutFragment(base) + ref;
    size_t pathStart = base.find_first_of("/?#", colon + 3);
    std::string origin = base.substr(0, pathStart);
    std::string path = pathStart == std::string::npos ? "/" : base.substr(pathStart);
    path = path.substr(0, path.find_first_of("?#"));
    if (path.empty()) path = "/";
    if (ref[0] == '?') return origin + path + ref;
    size_t q = ref.find_first_of("?#");
    std::string refPath = ref.substr(0, q);
    std::string suffix = q == std::string::npos ? "" : ref.substr(q);
    std::string full = refPath[0] == '/' ? refPath : path.substr(0, path.rfind('/') + 1) + refPath;
    return origin + normalizePath(full) + suffix;
}

std::string encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '*') o += char(c);
        else if (c == ' ') o += '+';
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

std::string fromInput(const std::string& inputIn, const std::string& searchPrefix) {
    std::string in = text::trim(inputIn);
    if (in.empty()) return "";
    if (text::startsWith(in, "about:") || in.find("://") != std::string::npos) return in;
    bool spaces = in.find(' ') != std::string::npos;
    std::string host = in.substr(0, in.find_first_of("/?#"));
    bool looksHost = !spaces && (host.find('.') != std::string::npos || host.find("localhost") == 0);
    if (looksHost && host.back() != '.' && host.front() != '.') return "https://" + in;
    return searchPrefix + encode(in);
}

bool isLoadable(const std::string& u) {
    std::string s = schemeOf(u);
    return s == "http" || s == "https" || s == "about";
}

std::string decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            o += char(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else o += s[i];
    }
    return o;
}
}
