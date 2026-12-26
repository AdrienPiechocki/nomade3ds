#include "../core/lang.hpp"
#include "storage.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

const SearchEngine kEngines[] = {
    {"DuckDuckGo Lite", "https://lite.duckduckgo.com/lite/", "q"},
    {"FrogFind", "http://frogfind.com/", "q"},
    {"Wikipédia", "https://fr.wikipedia.org/w/index.php", "search"},
};
const int kEngineCount = 3;

namespace {
const size_t kMaxHistory = 100;
}

SearchEngine searchEngine(int i) {
    SearchEngine e = kEngines[i];
    if (i == 2 && language() == kEnglish) e = {"Wikipedia", "https://en.wikipedia.org/w/index.php", "search"};
    return e;
}

namespace {
std::vector<std::string> readLines(const std::string& path) {
    std::vector<std::string> lines;
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return lines;
    char buf[2100];
    while (fgets(buf, sizeof buf, f)) {
        buf[strcspn(buf, "\r\n")] = 0;
        lines.push_back(buf);
    }
    fclose(f);
    return lines;
}

// Écrit à côté puis renomme : une coupure ne vide pas le fichier.
void writeFile(const std::string& path, const std::string& content) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return;
    bool ok = fwrite(content.data(), 1, content.size(), f) == content.size();
    ok = fclose(f) == 0 && ok;
    if (!ok) return;
    remove(path.c_str());  // la carte SD ne permet pas d'écraser en renommant
    rename(tmp.c_str(), path.c_str());
}
}

Storage::Storage(const std::string& dir) : dir_(dir) {
    for (const std::string& l : readLines(dir_ + "/settings.txt")) {
        size_t e = l.find('=');
        if (e == std::string::npos) continue;
        std::string k = l.substr(0, e), v = l.substr(e + 1);
        int n = atoi(v.c_str());
        if (k == "home" && !v.empty()) settings.home = v;
        else if (k == "engine") settings.engine = std::max(0, std::min(n, kEngineCount - 1));
        else if (k == "images") settings.images = n != 0;
        else if (k == "styles") settings.styles = n != 0;
        else if (k == "dark") settings.dark = n != 0;
        else if (k == "scripts") settings.scripts = n != 0;
        else if (k == "textSize") settings.textSize = std::max(0, std::min(n, 2));
        else if (k == "maxTabs") settings.maxTabs = std::max(2, std::min(n, 8));
        else if (k == "scrollSpeed") settings.scrollSpeed = std::max(0, std::min(n, 2));
        else if (k == "lang") settings.lang = n == kEnglish ? kEnglish : kFrench;
    }
    language() = settings.lang;
    for (const std::string& l : readLines(dir_ + "/bookmarks.txt")) {
        size_t t = l.find('\t');
        if (t != std::string::npos) bookmarks.push_back({l.substr(0, t), l.substr(t + 1)});
    }
    for (const std::string& l : readLines(dir_ + "/history.txt")) {
        size_t a = l.find('\t'), b = a == std::string::npos ? a : l.find('\t', a + 1);
        if (b != std::string::npos && history.size() < kMaxHistory)
            history.push_back({atoll(l.c_str()), l.substr(a + 1, b - a - 1), l.substr(b + 1)});
    }
}

void Storage::saveSettings() const {
    const Settings& s = settings;
    std::string o = "home=" + s.home + "\n";
    auto put = [&](const char* k, int v) { o += std::string(k) + "=" + std::to_string(v) + "\n"; };
    put("engine", s.engine);
    put("images", s.images);
    put("styles", s.styles);
    put("dark", s.dark);
    put("scripts", s.scripts);
    put("textSize", s.textSize);
    put("maxTabs", s.maxTabs);
    put("scrollSpeed", s.scrollSpeed);
    put("lang", s.lang);
    writeFile(dir_ + "/settings.txt", o);
}

void Storage::saveBookmarks() const {
    std::string o;
    for (const Bookmark& b : bookmarks) o += b.url + "\t" + b.title + "\n";
    writeFile(dir_ + "/bookmarks.txt", o);
}

void Storage::visit(const std::string& url, const std::string& title, long long time) {
    // Une ligne par visite : une adresse trop longue ne se relirait pas en entier.
    if (url.size() > 1600 || url.find_first_of("\t\r\n") != std::string::npos) return;
    std::string name = title.substr(0, 200);
    for (char& c : name)
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    for (size_t i = 0; i < history.size(); i++)
        if (history[i].url == url) {
            history.erase(history.begin() + i);
            break;
        }
    history.insert(history.begin(), {time, url, name});
    if (history.size() > kMaxHistory) history.resize(kMaxHistory);
    saveHistory();
}

void Storage::saveHistory() const {
    std::string o;
    for (const Visit& v : history) o += std::to_string(v.time) + "\t" + v.url + "\t" + v.title + "\n";
    writeFile(dir_ + "/history.txt", o);
}
