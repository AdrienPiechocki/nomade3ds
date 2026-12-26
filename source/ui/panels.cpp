// Menu, onglets, favoris, paramètres et listes déroulantes.
#include "../core/lang.hpp"
#include "app.hpp"
#include "../core/http.hpp"
#include "../core/text.hpp"
#include "../core/url.hpp"
#include <algorithm>
#include <cmath>
#include <ctime>

namespace {
const float kRow = 34, kHeader = 30;
}

void App::openPanel(Panel p) {
    panel_ = p;
    panelSel_ = 0;
    panelScroll_ = 0;
    velX_ = velY_ = 0;
    // Le stylet doit être relevé avant d'agir dans le nouveau panneau.
    dragging_ = true;
}

std::vector<App::Row> App::rows() {
    std::vector<Row> r;
    Settings& s = store_.settings;
    auto cycle = [this](int& value, int count, int base) {
        value = base + (value - base + 1) % count;
        store_.saveSettings();
    };
    switch (panel_) {
    case Panel::Menu:
        r.push_back({tr("Onglets", "Tabs"), std::to_string(tabs_.size()) + " / " + std::to_string(s.maxTabs),
                     [this] { openPanel(Panel::Tabs); panelSel_ = current_; }, nullptr});
        r.push_back({tr("Favoris", "Bookmarks"), std::to_string(store_.bookmarks.size()),
                     [this] { openPanel(Panel::Bookmarks); }, nullptr});
        r.push_back({tr("Historique", "History"), std::to_string(store_.history.size()),
                     [this] { openPanel(Panel::History); }, nullptr});
        r.push_back({tr("Paramètres", "Settings"), "", [this] { openPanel(Panel::Settings); }, nullptr});
        r.push_back({tr("Quitter", "Quit"), "", [this] { quit_ = true; }, nullptr});
        break;
    case Panel::Tabs:
        for (size_t i = 0; i < tabs_.size(); i++) {
            const Tab& t = *tabs_[i];
            std::string title = t.doc ? t.doc->title : t.pos >= 0 ? t.history[t.pos].url : tr("Onglet", "Tab");
            r.push_back({title, int(i) == current_ ? tr("actif", "active") : "",
                         [this, i] { selectTab(i); panel_ = Panel::None; },
                         [this, i] { closeTab(i); }});
        }
        r.push_back({tr("+ Nouvel onglet", "+ New tab"), "", [this] { panel_ = Panel::None; newTab(store_.settings.home); },
                     nullptr, int(tabs_.size()) < s.maxTabs});
        break;
    case Panel::Bookmarks: {
        r.push_back({tr("+ Ajouter la page actuelle", "+ Add current page"), "", [this] {
            Tab& t = tab();
            if (t.pos < 0) return;
            std::string u = t.history[t.pos].url;
            if (text::startsWith(u, "about:")) { toast(tr("Page interne : rien à ajouter", "Internal page: nothing to add")); return; }
            for (const Bookmark& b : store_.bookmarks) if (b.url == u) return;
            std::string title = t.doc ? t.doc->title : u;
            std::replace(title.begin(), title.end(), '\t', ' ');
            store_.bookmarks.push_back({u, title.substr(0, 200)});
            store_.saveBookmarks();
        }, nullptr, store_.bookmarks.size() < 100});
        for (size_t i = 0; i < store_.bookmarks.size(); i++) {
            std::string u = store_.bookmarks[i].url;
            r.push_back({store_.bookmarks[i].title, "",
                         [this, u] { panel_ = Panel::None; navigate(tab(), u, true); },
                         [this, i] { store_.bookmarks.erase(store_.bookmarks.begin() + i); store_.saveBookmarks(); }});
        }
        break;
    }
    case Panel::History: {
        for (size_t i = 0; i < store_.history.size(); i++) {
            const Visit& v = store_.history[i];
            char when[24] = "";
            time_t t = v.time;
            if (const struct tm* m = localtime(&t))
                strftime(when, sizeof when, language() == kEnglish ? "%m/%d %H:%M" : "%d/%m %H:%M", m);
            std::string u = v.url;
            r.push_back({v.title.empty() ? v.url : v.title, when,
                         [this, u] { panel_ = Panel::None; navigate(tab(), u, true); },
                         [this, i] { store_.history.erase(store_.history.begin() + i); store_.saveHistory(); }});
        }
        if (!r.empty())
            r.push_back({tr("Effacer tout l'historique", "Clear all history"), "",
                         [this] { store_.history.clear(); store_.saveHistory(); }, nullptr});
        break;
    }
    case Panel::Settings: {
        const char* sizes[3] = {tr("Petit", "Small"), "Normal", tr("Grand", "Large")};
        const char* speeds[3] = {tr("Lent", "Slow"), tr("Moyen", "Medium"), tr("Rapide", "Fast")};
        r.push_back({tr("Page d'accueil", "Home page"), fit(s.home, 140, 11), [this] {
            std::string out;
            std::string cur = store_.settings.home == "about:home" ? "" : store_.settings.home;
            if (!pf_.keyboard(tr("Page d'accueil (vide : par défaut)", "Home page (empty: default)"), cur, false, clipboard_, out)) return;
            const SearchEngine e = searchEngine(store_.settings.engine);
            std::string u = url::fromInput(out, std::string(e.action) + "?" + e.field + "=");
            store_.settings.home = u.empty() ? "about:home" : u;
            store_.saveSettings();
        }, nullptr});
        r.push_back({tr("Recherche", "Search engine"), searchEngine(s.engine).name,
                     [this, cycle] { cycle(store_.settings.engine, kEngineCount, 0); }, nullptr});
        auto restyle = [this] {
            store_.saveSettings();
            for (auto& t : tabs_) relayout(*t);
        };
        r.push_back({"Langue / Language", s.lang == kEnglish ? "English" : "Français", [this] {
            store_.settings.lang = store_.settings.lang == kEnglish ? kFrench : kEnglish;
            language() = store_.settings.lang;
            store_.saveSettings();
            // Les pages d'accueil ouvertes sont réécrites dans la nouvelle langue.
            for (auto& t : tabs_)
                if (t->pos >= 0 && t->history[t->pos].url == "about:home") load(*t, "about:home", false, "");
        }, nullptr});
        r.push_back({tr("Taille du texte", "Text size"), sizes[s.textSize], [this, restyle] {
            store_.settings.textSize = (store_.settings.textSize + 1) % 3; restyle(); }, nullptr});
        r.push_back({tr("Thème", "Theme"), s.dark ? tr("Sombre", "Dark") : tr("Clair", "Light"), [this, restyle] {
            store_.settings.dark = !store_.settings.dark; restyle(); }, nullptr});
        r.push_back({tr("Images", "Images"), s.images ? tr("Oui", "Yes") : tr("Non", "No"), [this, restyle] {
            store_.settings.images = !store_.settings.images; restyle(); }, nullptr});
        r.push_back({tr("Styles des sites", "Site styles"), s.styles ? tr("Oui", "Yes") : tr("Non", "No"), [this] {
            store_.settings.styles = !store_.settings.styles; store_.saveSettings();
            toast(tr("Rechargez la page pour appliquer", "Reload the page to apply")); }, nullptr});
        r.push_back({"JavaScript", s.scripts ? tr("Oui (limité)", "Yes (limited)") : tr("Non", "No"), [this] {
            store_.settings.scripts = !store_.settings.scripts;
            store_.saveSettings();
            toast(tr("Rechargez la page pour appliquer", "Reload the page to apply")); }, nullptr});
        r.push_back({tr("Vitesse de défilement", "Scroll speed"), speeds[s.scrollSpeed],
                     [this, cycle] { cycle(store_.settings.scrollSpeed, 3, 0); }, nullptr});
        r.push_back({tr("Onglets maximum", "Maximum tabs"), std::to_string(s.maxTabs),
                     [this, cycle] { cycle(store_.settings.maxTabs, 7, 2); }, nullptr});
        r.push_back({tr("Effacer les cookies et l'historique", "Clear cookies and history"), "", [this] {
            http::clearCookies();
            for (auto& t : tabs_) {
                if (t->pos < 0) continue;
                Entry e = t->history[t->pos];
                t->history.assign(1, e);
                t->pos = 0;
            }
            store_.history.clear();
            store_.saveHistory();
            clipboard_.clear();
            toast(tr("Données effacées", "Data cleared"));
        }, nullptr});
        break;
    }
    case Panel::Choices: {
        Document* d = doc();
        if (!d || choiceControl_ < 0 || choiceControl_ >= int(d->controls.size())) break;
        const Control& ctl = d->controls[choiceControl_];
        for (size_t i = 0; i < ctl.options.size(); i++) {
            r.push_back({ctl.options[i].second, int(i) == ctl.selected ? "✓" : "", [this, d, i] {
                panel_ = Panel::None;
                if (doc() != d || d->controls[choiceControl_].selected == int(i)) return;
                const Node* node = d->controls[choiceControl_].node;
                d->controls[choiceControl_].selected = i;
                // La page est prévenue du choix, comme dans un navigateur.
                if (d->script) {
                    pageEvent(node, "input");
                    if (doc() == d) pageEvent(node, "change");
                }
            }, nullptr});
        }
        break;
    }
    case Panel::None: break;
    }
    return r;
}

void App::updatePanel(const Input& in) {
    std::vector<Row> list = rows();
    int n = list.size();
    auto goBack = [this] {
        if (panel_ == Panel::Tabs || panel_ == Panel::Bookmarks || panel_ == Panel::Settings ||
            panel_ == Panel::History) openPanel(Panel::Menu);
        else panel_ = Panel::None;
    };
    if (in.down & kB) { goBack(); return; }
    if (in.down & (kX | kStart)) { panel_ = Panel::None; return; }
    if (n && (in.down & (kUp | kDown))) {
        panelSel_ = (panelSel_ + ((in.down & kDown) ? 1 : n - 1)) % n;
        float y = panelSel_ * kRow;
        panelScroll_ = std::max(std::min(panelScroll_, y), y + kRow - (240 - kHeader));
    }
    if ((in.down & kA) && panelSel_ < n && list[panelSel_].enabled) { list[panelSel_].action(); return; }

    if (in.touching && !touching_) {
        touching_ = true;
        dragging_ = false;
        startX_ = lastX_ = in.tx;
        startY_ = lastY_ = in.ty;
    } else if (in.touching) {
        if (std::fabs(in.ty - startY_) > 6) dragging_ = true;
        if (dragging_) panelScroll_ -= in.ty - lastY_;
        lastX_ = in.tx;
        lastY_ = in.ty;
    } else if (touching_) {
        touching_ = false;
        if (!dragging_) {
            if (startY_ < kHeader) { if (startX_ < 120) goBack(); return; }
            int i = int((startY_ - kHeader + panelScroll_) / kRow);
            if (i >= 0 && i < n) {
                panelSel_ = i;
                if (list[i].remove && startX_ >= 284) list[i].remove();
                else if (list[i].enabled) list[i].action();
                return;
            }
        }
    }
    float max = std::max(0.0f, n * kRow - (240 - kHeader));
    panelScroll_ = std::max(0.0f, std::min(panelScroll_, max));
}
