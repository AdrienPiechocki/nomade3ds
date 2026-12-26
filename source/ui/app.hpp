#pragma once
#include <chrono>
#include "layout_const.hpp"
const float kNoRestore = -1e9f;
#include "../core/loader.hpp"
#include "platform.hpp"
#include "storage.hpp"
#include <functional>

enum class Mode { Scroll, Select, Zoom };

class App {
public:
    App(Platform& pf, const std::string& dataDir);
    ~App();
    bool update(const Input& in);  // faux : quitter
    void draw(Canvas& c);
    bool loading() const;
    void open(const std::string& url);

private:
    struct Entry { std::string url; float x = 0, y = 0; };
    struct Tab {
        std::vector<Entry> history;
        int pos = -1;
        std::shared_ptr<Document> doc;
        std::unique_ptr<Loader> loader;
        float x = 0, y = 0, zoom = 1;
        std::string anchor;   // ancre à atteindre à l'arrivée de la page
        float restoreY = kNoRestore;  // position à retrouver après chargement
        bool imagesPending = false;
        bool arrived = false;  // la page demandée est là ; seules ses images arrivent encore
        int lastUsed = 0;
    };
    enum class Panel { None, Menu, Tabs, Bookmarks, Settings, Choices, History };
    struct Row {
        std::string label, detail;
        std::function<void()> action, remove;
        bool enabled = true;
    };

    Tab& tab() { return *tabs_[current_]; }
    const Tab& tab() const { return *tabs_[current_]; }
    Document* doc() { return tab().doc.get(); }

    void navigate(Tab& t, const std::string& url, bool push, bool post = false,
                  const std::string& postData = "");
    void load(Tab& t, const std::string& url, bool post, const std::string& postData);
    void back(int delta);
    void stop();
    void reload();
    void newTab(const std::string& url);
    void selectTab(int i);
    void closeTab(int i);
    void retire(std::unique_ptr<Loader> l);
    void poll();
    void relayout(Tab& t);
    void applyScript(Tab& t);             // effets demandés par la page
    bool pageEvent(const Node* n, const char* type);
    void discardBackgroundPages();
    LayoutOptions layoutOptions() const;
    std::string homeHtml() const;

    float viewW() const { return ui::kPageW / tab().zoom; }
    // Hauteur de page visible sur les deux écrans.
    float viewH() const { return (ui::kTopH + ui::kBottomH) / tab().zoom; }
    // La page peut descendre d'un écran : son début se touche alors sur l'écran du bas.
    float minY() const { return -ui::kTopH / tab().zoom; }
    void clampView();
    void setZoom(float z);
    void scrollTo(const std::string& anchor);

    void openPanel(Panel p);
    std::vector<Row> rows();
    void updatePanel(const Input& in);
    void updatePage(const Input& in);
    void toolbarTap(float x);
    void urlKeyboard();
    void cycleMode();
    void tap(float px, float py);
    const Node* dragTargetAt(float px, float py) const;
    void dragPage(const char* type, float px, float py);
    void activateControl(int index);
    void submit(int form, int button);
    int textItemAt(float px, float py) const;
    std::string selectedText() const;
    void clearSelection() { selA_ = selB_ = -1; }
    void toast(const std::string& s) { toast_ = s; toastFrames_ = 150; }

    void drawPage(Canvas& c, float camX, float camY, float scale, float ox, float oy,
                  float height, bool highlight);
    void drawToolbar(Canvas& c);
    void drawPanel(Canvas& c);
    std::string fit(const std::string& s, float width, float size) const;

    Platform& pf_;
    Storage store_;
    std::vector<std::unique_ptr<Tab>> tabs_;
    std::vector<std::unique_ptr<Loader>> retired_;
    int current_ = 0;
    int frame_ = 0;
    std::chrono::steady_clock::time_point layoutPause_;  // pas de remise en forme automatique avant
    bool quit_ = false;
    Mode mode_ = Mode::Scroll;

    Panel panel_ = Panel::None;
    int panelSel_ = 0;
    float panelScroll_ = 0;
    int choiceControl_ = -1;

    // Geste au stylet
    bool touching_ = false, dragging_ = false;
    float startX_ = 0, startY_ = 0, lastX_ = 0, lastY_ = 0;
    // Glissement transmis à la page (curseur d'un graphique) au lieu de la faire défiler.
    const Node* dragNode_ = nullptr;
    std::shared_ptr<Document> dragDoc_;
    std::chrono::steady_clock::time_point dragNext_;
    float tapX_ = 0, tapY_ = 0;  // point touché, dans la page
    // Appui sur une page avec scripts : montré à l'écran avant d'être traité, car la
    // page peut mettre plusieurs secondes à répondre.
    struct Press {
        std::shared_ptr<Document> doc;
        const Node* node = nullptr;
        std::string link;
        float x = 0, y = 0, w = 0, h = 0;
        bool shown = false;
    } press_;
    void runPress();
    float velX_ = 0, velY_ = 0;
    float overviewY_ = 0;  // figé pendant un glisser en mode zoom

    int selA_ = -1, selB_ = -1;
    std::string clipboard_;
    std::string toast_;
    int toastFrames_ = 0;
};
