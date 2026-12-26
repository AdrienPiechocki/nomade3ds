#include "text.hpp"
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace text {

uint32_t nextCodepoint(const std::string& s, size_t& i) {
    unsigned char c = s[i++];
    if (c < 0x80) return c;
    int extra = (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    if (extra < 0) return 0xFFFD;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra; k++) {
        if (i >= s.size() || (s[i] & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (s[i++] & 0x3F);
    }
    return cp;
}

void appendUtf8(std::string& o, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF) cp = 0xFFFD;
    if (cp < 0x80) o += char(cp);
    else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 63)); }
    else if (cp < 0x10000) {
        o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 63)); o += char(0x80 | (cp & 63));
    } else {
        o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 63));
        o += char(0x80 | ((cp >> 6) & 63)); o += char(0x80 | (cp & 63));
    }
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\f");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n\f");
    return s.substr(a, b - a + 1);
}

bool startsWith(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }

namespace {
struct Entity { const char* name; uint32_t cp; };
const Entity kEntities[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0},
    {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122}, {"euro", 0x20AC}, {"pound", 0xA3},
    {"yen", 0xA5}, {"cent", 0xA2}, {"sect", 0xA7}, {"deg", 0xB0}, {"plusmn", 0xB1},
    {"times", 0xD7}, {"divide", 0xF7}, {"middot", 0xB7}, {"bull", 0x2022}, {"hellip", 0x2026},
    {"ndash", 0x2013}, {"mdash", 0x2014}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
    {"sbquo", 0x201A}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E},
    {"laquo", 0xAB}, {"raquo", 0xBB}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A},
    {"larr", 0x2190}, {"uarr", 0x2191}, {"rarr", 0x2192}, {"darr", 0x2193},
    {"agrave", 0xE0}, {"aacute", 0xE1}, {"acirc", 0xE2}, {"auml", 0xE4}, {"ccedil", 0xE7},
    {"egrave", 0xE8}, {"eacute", 0xE9}, {"ecirc", 0xEA}, {"euml", 0xEB}, {"icirc", 0xEE},
    {"iuml", 0xEF}, {"ntilde", 0xF1}, {"ocirc", 0xF4}, {"ouml", 0xF6}, {"ugrave", 0xF9},
    {"uacute", 0xFA}, {"ucirc", 0xFB}, {"uuml", 0xFC}, {"szlig", 0xDF}, {"oelig", 0x153},
    {"Agrave", 0xC0}, {"Eacute", 0xC9}, {"Egrave", 0xC8}, {"Ccedil", 0xC7}, {"OElig", 0x152},
    {"ensp", ' '}, {"emsp", ' '}, {"thinsp", ' '}, {"shy", 0}, {"zwj", 0}, {"zwnj", 0},
};
// Les références 128-159 désignent en pratique des caractères Windows-1252.
const uint32_t kCp1252[32] = {
    0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039,
    0x152, 0x8D, 0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
}

std::string decodeEntities(const std::string& s) {
    if (s.find('&') == std::string::npos) return s;
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '&') { o += s[i++]; continue; }
        size_t j = i + 1;
        if (j < s.size() && s[j] == '#') {
            j++;
            int base = 10;
            if (j < s.size() && (s[j] == 'x' || s[j] == 'X')) { base = 16; j++; }
            char* end = nullptr;
            unsigned long cp = strtoul(s.c_str() + j, &end, base);
            if (end == s.c_str() + j) { o += s[i++]; continue; }
            if (cp >= 128 && cp < 160) cp = kCp1252[cp - 128];
            appendUtf8(o, cp);
            i = end - s.c_str();
            if (i < s.size() && s[i] == ';') i++;
            continue;
        }
        while (j < s.size() && j - i < 10 && isalnum((unsigned char)s[j])) j++;
        std::string name = s.substr(i + 1, j - i - 1);
        const Entity* found = nullptr;
        for (const Entity& e : kEntities) if (name == e.name) { found = &e; break; }
        if (!found) { o += s[i++]; continue; }
        if (found->cp) appendUtf8(o, found->cp);
        i = j;
        if (i < s.size() && s[i] == ';') i++;
    }
    return o;
}

std::string toUtf8(const std::string& body, const std::string& charset) {
    std::string cs = lower(charset);
    if (cs != "iso-8859-1" && cs != "iso-8859-15" && cs != "windows-1252" && cs != "latin1")
        return body;
    std::string o;
    o.reserve(body.size() + body.size() / 8);
    for (unsigned char c : body) {
        uint32_t cp = c;
        if (c >= 128 && c < 160) cp = kCp1252[c - 128];
        if (cs == "iso-8859-15" && c == 0xA4) cp = 0x20AC;
        appendUtf8(o, cp);
    }
    return o;
}

std::string escapeHtml(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

const char* substitute(uint32_t c) {
    switch (c) {
    case 0x2212: case 0x2012: case 0x2013: case 0x2014: case 0x2015: return "-";
    case 0x2018: case 0x2019: case 0x201a: case 0x2032: return "'";
    case 0x201c: case 0x201d: case 0x201e: case 0x2033: return "\"";
    case 0x2026: return "...";
    case 0x2264: return "<=";
    case 0x2265: return ">=";
    case 0x2248: return "~";
    case 0x2039: return "<";
    case 0x203a: return ">";
    case 0x2192: case 0x27f6: case 0x21d2: return "->";
    case 0x2190: return "<-";
    case 0x2191: case 0x25b2: case 0x25b4: return "^";
    case 0x2193: case 0x25bc: case 0x25be: return "v";
    case 0x25b6: case 0x25b8: return ">";
    case 0x2022: case 0x25cf: case 0x25cb: return "\xc2\xb7";
    case 0x2044: case 0x2215: return "/";
    case 0x00a0: return " ";
    case 0x0153: return "oe";
    case 0x0152: return "OE";
    case 0x20ac: return "EUR";
    default: return "";  // pictogrammes et symboles sans équivalent
    }
}

std::string displayable(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        size_t start = i;
        uint32_t c = nextCodepoint(s, i);
        if (c == 0xad || (c >= 0x200b && c <= 0x200f) || (c >= 0x2060 && c <= 0x2064) || c == 0xfeff ||
            (c >= 0xfe00 && c <= 0xfe0f)) continue;
        if ((c >= 0x2000 && c <= 0x200a) || c == 0x202f || c == 0x205f) out += ' ';
        else if (c == 0x2010 || c == 0x2011) out += '-';
        else out.append(s, start, i - start);
    }
    return out;
}
}
