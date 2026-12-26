#pragma once
#include <string>
#include <vector>

struct Settings {
    std::string home = "about:home";
    int engine = 0;
    bool images = true;
    bool styles = true;
    bool dark = false;
    bool scripts = false;  // JavaScript : désactivé par défaut
    int textSize = 1;   // 0 petit, 1 normal, 2 grand
    int maxTabs = 5;    // 2..8
    int scrollSpeed = 1;
    int lang = 1;       // 0 français, 1 anglais
};

struct Bookmark { std::string url, title; };

struct Visit { long long time; std::string url, title; };

struct SearchEngine { const char* name; const char* action; const char* field; };
extern const SearchEngine kEngines[];
extern const int kEngineCount;
SearchEngine searchEngine(int i);  // adaptés à la langue

class Storage {
public:
    explicit Storage(const std::string& dir);
    Settings settings;
    std::vector<Bookmark> bookmarks;
    void saveSettings() const;
    void saveBookmarks() const;
    std::vector<Visit> history;  // la plus récente en premier
    void visit(const std::string& url, const std::string& title, long long time);
    void saveHistory() const;

private:
    std::string dir_;
};
