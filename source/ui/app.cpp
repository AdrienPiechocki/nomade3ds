// Cycle de vie : onglets, navigation, chargements et interactions.
#include "../core/log.hpp"
#include "../core/lang.hpp"
#include "app.hpp"
#include "layout_const.hpp"
#include "../core/http.hpp"
#include "../core/script.hpp"
#include "../core/text.hpp"
#include "../core/url.hpp"
#include <algorithm>
#include <cmath>
#include <ctime>

using namespace ui;

App::App(Platform& pf, const std::string& dataDir) : pf_(pf), store_(dataDir) {
    newTab(store_.settings.home);
}

App::~App() {
    // Annule tout avant d'attendre, pour quitter vite.
    for (auto& t : tabs_) if (t->loader) t->loader->cancel();
    for (auto& l : retired_) l->cancel();
}

LayoutOptions App::layoutOptions() const {
    LayoutOptions o;
    o.width = kPageW;
    static const float sizes[3] = {12, 14, 17};
    o.baseSize = sizes[store_.settings.textSize];
    o.authorStyles = store_.settings.styles;
    o.showImages = store_.settings.images;
    return o;
}

std::string App::homeHtml() const {
    const SearchEngine e = searchEngine(store_.settings.engine);
    std::string h = "<title>" + std::string(tr("Accueil", "Home")) + "</title><body><center><h1>Nomade</h1>"
                    "<p><small>" + tr("Recherche avec ", "Search with ") + std::string(e.name) + "</small></p>"
                    "<form action=\"" + e.action + "\"><input name=\"" + e.field +
                    "\" placeholder=\"" + tr("Rechercher…", "Search…") + "\"> <button>" +
                    tr("Chercher", "Search") + "</button></form></center>";
    if (!store_.bookmarks.empty()) {
        h += std::string("<h3>") + tr("Favoris", "Bookmarks") + "</h3><ul>";
        for (const Bookmark& b : store_.bookmarks)
            h += "<li><a href=\"" + text::escapeHtml(b.url) + "\">" + text::escapeHtml(b.title) + "</a></li>";
        h += "</ul>";
    }
    return h;
}

void App::retire(std::unique_ptr<Loader> l) {
    if (!l) return;
    l->cancel();
    retired_.push_back(std::move(l));
}

void App::load(Tab& t, const std::string& url, bool post, const std::string& postData) {
    retire(std::move(t.loader));
    LoadRequest r;
    r.url = url;
    r.post = post;
    r.postData = postData;
    r.layout = layoutOptions();
    r.scripts = store_.settings.scripts;
    if (url == "about:home") r.internalHtml = homeHtml();
    else if (text::startsWith(url, "about:")) r.internalHtml = std::string("<title>") + tr("Page vide", "Blank page") + "</title>";
    t.arrived = false;
    t.loader.reset(new Loader(std::move(r), pf_));
    t.imagesPending = false;
}

void App::navigate(Tab& t, const std::string& url, bool push, bool post, const std::string& postData) {
    if (url.empty()) return;
    if (!url::isLoadable(url)) { toast(tr("Adresse non prise en charge", "Unsupported address")); return; }
    if (t.pos >= 0) { t.history[t.pos].x = t.x; t.history[t.pos].y = t.y; }
    std::string frag = url::fragment(url);
    // Simple ancre dans la page courante : rien à télécharger.
    bool samePage = !post && !frag.empty() && t.doc &&
                    url::withoutFragment(url) == url::withoutFragment(t.doc->url);
    if (push) {
        t.history.resize(t.pos + 1);
        t.history.push_back({url, 0, 0});
        if (t.history.size() > 50) t.history.erase(t.history.begin());
        t.pos = t.history.size() - 1;
        t.restoreY = kNoRestore;
    }
    clearSelection();
    if (samePage) {
        retire(std::move(t.loader));
        t.doc->url = url;
        if (&t == &tab()) scrollTo(frag);
        return;
    }
    t.anchor = frag;
    load(t, url, post, postData);
}

void App::open(const std::string& url) { navigate(tab(), url, true); }

void App::back(int delta) {
    Tab& t = tab();
    int target = t.pos + delta;
    if (target < 0 || target >= int(t.history.size())) return;
    t.history[t.pos].x = t.x;
    t.history[t.pos].y = t.y;
    t.pos = target;
    clearSelection();
    Entry e = t.history[target];
    if (t.doc && url::withoutFragment(e.url) == url::withoutFragment(t.doc->url) &&
        (!url::fragment(e.url).empty() || !url::fragment(t.doc->url).empty())) {
        retire(std::move(t.loader));
        t.doc->url = e.url;
        t.x = e.x;
        t.y = e.y;
        clampView();
        return;
    }
    t.anchor.clear();
    t.restoreY = e.y;
    load(t, e.url, false, "");
}

void App::stop() {
    if (!tab().loader) return;
    retire(std::move(tab().loader));
}

void App::reload() {
    Tab& t = tab();
    if (t.pos < 0) return;
    t.restoreY = t.y;
    load(t, t.history[t.pos].url, false, "");
}

void App::newTab(const std::string& url) {
    if (int(tabs_.size()) >= store_.settings.maxTabs) { toast(tr("Nombre maximal d'onglets atteint", "Maximum number of tabs reached")); return; }
    tabs_.emplace_back(new Tab);
    current_ = tabs_.size() - 1;
    tab().lastUsed = frame_;
    clearSelection();
    navigate(tab(), url, true);
    discardBackgroundPages();
}

void App::selectTab(int i) {
    tab().lastUsed = frame_;
    current_ = i;
    tab().lastUsed = frame_;
    clearSelection();
    velX_ = velY_ = 0;
    // La page a été libérée pour économiser la mémoire : on la recharge.
    if (!tab().doc && !tab().loader && tab().pos >= 0) {
        tab().restoreY = tab().y;
        load(tab(), tab().history[tab().pos].url, false, "");
    }
    discardBackgroundPages();
}

void App::closeTab(int i) {
    retire(std::move(tabs_[i]->loader));
    tabs_.erase(tabs_.begin() + i);
    clearSelection();
    if (tabs_.empty()) { current_ = 0; newTab(store_.settings.home); return; }
    if (current_ > i || current_ >= int(tabs_.size())) current_--;
    selectTab(std::max(0, current_));
}

// Trois pages au plus restent en mémoire.
void App::discardBackgroundPages() {
    const int kKeep = 2;  // pages gardées en mémoire
    for (;;) {
        int loaded = 0;
        Tab* oldest = nullptr;
        for (auto& t : tabs_) {
            if (!t->doc && !t->loader) continue;
            loaded++;
            if (t.get() != &tab() && (!oldest || t->lastUsed < oldest->lastUsed)) oldest = t.get();
        }
        if (loaded <= kKeep || !oldest) return;
        retire(std::move(oldest->loader));
        oldest->doc.reset();
    }
}

void App::relayout(Tab& t) {
    if (!t.doc) return;
    // Repère le premier mot visible en comptant depuis la fin : les images
    // chargées plus haut ne changent pas ce compte.
    int fromEnd = -1;
    float offset = 0;
    if (t.y > 8) {
        int after = 0;
        for (int i = int(t.doc->items.size()) - 1; i >= 0; i--) {
            const Item& it = t.doc->items[i];
            if (it.type != ItemType::Text) continue;
            if (it.y + it.h < t.y) break;
            fromEnd = after++;
            offset = it.y - t.y;
        }
    }
    t.doc->layout(layoutOptions(), pf_);
    if (fromEnd >= 0) {
        int after = 0;
        for (int i = int(t.doc->items.size()) - 1; i >= 0; i--) {
            const Item& it = t.doc->items[i];
            if (it.type != ItemType::Text) continue;
            if (after++ == fromEnd) { t.y = it.y - offset; break; }
        }
    }
    if (&t == &tab()) { clearSelection(); clampView(); }
}

// Met à jour l'affichage après l'exécution de JavaScript.
void App::applyScript(Tab& t) {
    std::shared_ptr<Document> d = t.doc;
    if (!d || !d->script) return;
    std::string message = d->script->takeMessage();
    if (!message.empty()) toast(message);
    bool dirty = d->script->takeDirty();
    // Un mot qui change (horloge, compteur) : on le remplace sans tout recalculer.
    for (const Script::TextChange& change : d->script->takeTextChanges()) {
        bool shown = false, done = false;
        for (Item& it : d->items) {
            if (it.node != change.node || it.type != ItemType::Text) continue;
            shown = true;
            if (it.text == change.before) { it.text = change.after; done = true; }
        }
        if (shown && !done) dirty = true;
    }
    // Graphique modifié (curseur qu'on fait glisser) : lui seul est retracé.
    std::vector<const Node*> drawings = d->script->takeDirtyDrawings();
    if (!dirty && !drawings.empty()) {
        auto start = std::chrono::steady_clock::now();
        for (const Node* n : drawings)
            if (!d->redraw(*n)) { dirty = true; break; }
        if (!dirty) {
            auto end = std::chrono::steady_clock::now();
            logLine("graphiques retraces : " + std::to_string(drawings.size()) + " en " +
                    std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count()) + " ms");
            layoutPause_ = end + (end - start) * 2;
        }
    }
    if (dirty) {
        auto start = std::chrono::steady_clock::now();
        d->refresh();
        auto middle = std::chrono::steady_clock::now();
        relayout(t);
        auto ms = [](std::chrono::steady_clock::duration v) {
            return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(v).count());
        };
        logLine("rendu : analyse " + ms(middle - start) + " ms, mise en forme " +
                ms(std::chrono::steady_clock::now() - middle) + " ms");
        // Une page qui change sans cesse ne doit pas occuper la console en permanence.
        auto end = std::chrono::steady_clock::now();
        layoutPause_ = end + (end - start) * 8;
    }
    float wanted = d->script->takeScroll();
    if (wanted >= 0 && &t == &tab()) {
        t.y = wanted - kTopH / t.zoom;  // la cible en haut de l'écran tactile
        velX_ = velY_ = 0;
        clampView();
    }
    std::string next = d->script->takeNavigation();
    // Seulement après une action ou depuis la page affichée.
    if (!next.empty() && &t == &tab()) navigate(t, next, next != d->url);
}

// Faux : la page a traité elle-même l'action (ou a changé de page).
bool App::pageEvent(const Node* n, const char* type) {
    std::shared_ptr<Document> d = tab().doc;
    if (!d || !d->script || !n) return true;
    float scroll = std::max(0.0f, tab().y + kTopH / tab().zoom);
    d->script->setScroll(scroll);
    auto start = std::chrono::steady_clock::now();
    bool allowed = std::string(type) == "tap" ? d->script->tap(n, tapX_, tapY_ - scroll) : d->script->event(n, type);
    applyScript(tab());
    int ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    logLine(std::string("action ") + type + " : " + std::to_string(ms) + " ms");
    return allowed && tab().doc == d && !(tab().loader && !tab().arrived);
}

void App::poll() {
    for (auto& tp : tabs_) {
        Tab& t = *tp;
        if (!t.loader) continue;
        // La page qu'on quitte reste affichée, mais son JavaScript libère sa mémoire.
        // Pas la nouvelle page : la couper ici la priverait de JavaScript pendant
        // que ses images arrivent.
        if (t.doc && !t.arrived) t.doc->script.reset();
        std::shared_ptr<Document> d = t.loader->takeDocument();
        if (d) {
            t.arrived = true;
            t.doc = d;
            t.x = 0;
            // La page s'ouvre sur l'écran tactile, où l'on peut la toucher ; celui du haut
            // se remplit en faisant défiler.
            t.y = -kTopH / t.zoom;
            if (t.pos >= 0) t.history[t.pos].url = d->url;
            if (!text::startsWith(d->url, "about:")) store_.visit(d->url, d->title, time(nullptr));
            if (&t == &tab()) {
                clearSelection();
                velX_ = velY_ = 0;
                if (!t.anchor.empty()) scrollTo(t.anchor);
                else if (t.restoreY != kNoRestore) t.y = t.restoreY;
                clampView();
                // Redirection par script dès l'arrivée : la page est remplacée dans
                // l'historique, sinon « précédent » y renverrait sans fin.
                if (d->script) {
                    std::string next = d->script->takeNavigation();
                    if (!next.empty() && next != d->url) {
                        navigate(t, next, false);
                        continue;
                    }
                }
            }
        }
        for (auto& img : t.loader->takeImages()) {
            if (t.doc && img.first < int(t.doc->images.size())) {
                t.doc->images[img.first].image = img.second;
                t.imagesPending = true;
            }
        }
        bool done = t.loader->done();
        // Regroupe les arrivées d'images pour ne pas remettre en page sans cesse.
        if (t.imagesPending && (done || frame_ % 45 == 0) && !(&t == &tab() && (selA_ >= 0 || touching_))) {
            relayout(t);
            t.imagesPending = false;
        }
        if (done && !t.imagesPending) t.loader.reset();
    }
    // Minuteries de la page affichée ; rien pendant un geste.
    Tab& shown = tab();
    if (shown.doc && shown.doc->script && !touching_ && panel_ == Panel::None) {
        shown.doc->script->setScroll(std::max(0.0f, shown.y + kTopH / shown.zoom));
        shown.doc->script->tick();
        // Une remise en forme au plus deux fois par seconde.
        if (frame_ % 30 == 0 && std::chrono::steady_clock::now() >= layoutPause_) applyScript(shown);
    }
    for (size_t i = 0; i < retired_.size();) {
        if (retired_[i]->done()) retired_.erase(retired_.begin() + i);
        else i++;
    }
}

bool App::loading() const {
    for (const auto& t : tabs_) if (t->loader) return true;
    return false;
}

void App::clampView() {
    Tab& t = tab();
    if (!t.doc) { t.x = t.y = 0; return; }
    float w = viewW(), h = viewH();
    if (t.doc->contentWidth <= w) t.x = -(w - t.doc->contentWidth) / 2;
    else t.x = std::max(0.0f, std::min(t.x, t.doc->contentWidth - w));
    t.y = std::max(minY(), std::min(t.y, std::max(0.0f, t.doc->height - h)));
}

void App::setZoom(float z) {
    Tab& t = tab();
    z = std::max(0.5f, std::min(3.0f, z));
    float cx = t.x + viewW() / 2, cy = t.y + viewH() / 2;
    t.zoom = z;
    t.x = cx - viewW() / 2;
    t.y = cy - viewH() / 2;
    clampView();
}

void App::scrollTo(const std::string& anchor) {
    if (!doc()) return;
    auto it = doc()->anchors.find(anchor);
    if (it != doc()->anchors.end()) tab().y = it->second - kTopH / tab().zoom;  // en haut de l'écran tactile
    else if (anchor == "top") tab().y = minY();
    clampView();
}

void App::cycleMode() {
    mode_ = mode_ == Mode::Scroll ? Mode::Select : mode_ == Mode::Select ? Mode::Zoom : Mode::Scroll;
    clearSelection();
    velX_ = velY_ = 0;
    touching_ = false;
}

void App::urlKeyboard() {
    Tab& t = tab();
    std::string cur = t.pos >= 0 ? t.history[t.pos].url : "";
    if (text::startsWith(cur, "about:")) cur.clear();
    std::string out;
    if (!pf_.keyboard(tr("Adresse ou recherche", "Address or search"), cur, false, clipboard_, out)) return;
    const SearchEngine e = searchEngine(store_.settings.engine);
    navigate(t, url::fromInput(out, std::string(e.action) + "?" + e.field + "="), true);
}

void App::toolbarTap(float x) {
    velX_ = velY_ = 0;
    if (x < kForwardX) back(-1);
    else if (x < kUrlX) back(1);
    else if (x < kModeX) {
        if (x >= kModeX - 26) { if (tab().loader) stop(); else reload(); }
        else urlKeyboard();
    } else if (x < kMenuX) cycleMode();
    else openPanel(Panel::Menu);
}

void App::submit(int form, int button) {
    Document* d = doc();
    if (!d || form < 0) return;
    std::string data;
    for (size_t i = 0; i < d->controls.size(); i++) {
        const Control& c = d->controls[i];
        if (c.form != form || c.name.empty()) continue;
        if (c.type == ControlType::Button) continue;
        if (c.type == ControlType::Submit && int(i) != button) continue;
        if ((c.type == ControlType::Checkbox || c.type == ControlType::Radio) && !c.checked) continue;
        std::string v = c.value;
        if (c.type == ControlType::Select) {
            if (c.options.empty()) continue;
            v = c.options[c.selected].first;
        }
        if (!data.empty()) data += '&';
        data += url::encode(c.name) + "=" + url::encode(v);
    }
    if (d->script) {
        const Node* node = button >= 0 ? d->controls[button].node : nullptr;
        for (const Control& c : d->controls)
            if (c.form == form && !node) node = c.node;
        while (node && node->tag != "form") node = node->parent;
        // La page peut annuler l'envoi, puis elle a pu changer des champs.
        if (node) {
            std::shared_ptr<Document> before = tab().doc;
            if (!pageEvent(node, "submit") || tab().doc != before) return;
            if (form >= int(d->forms.size())) return;
            data.clear();
            for (size_t i = 0; i < d->controls.size(); i++) {
                const Control& c = d->controls[i];
                if (c.form != form || c.name.empty() || c.type == ControlType::Button) continue;
                if (c.type == ControlType::Submit && int(i) != button) continue;
                if ((c.type == ControlType::Checkbox || c.type == ControlType::Radio) && !c.checked) continue;
                std::string v = c.value;
                if (c.type == ControlType::Select) {
                    if (c.options.empty()) continue;
                    v = c.options[c.selected].first;
                }
                if (!data.empty()) data += '&';
                data += url::encode(c.name) + "=" + url::encode(v);
            }
        }
    }
    const Form f = d->forms[form];
    if (f.post) {
        std::string action = url::withoutFragment(f.action);
        navigate(tab(), action, true, true, data);
    } else {
        std::string action = f.action.substr(0, f.action.find_first_of("?#"));
        navigate(tab(), data.empty() ? action : action + "?" + data, true);
    }
}

void App::activateControl(int index) {
    std::shared_ptr<Document> d = tab().doc;
    if (!d) return;
    const Node* node = d->controls[index].node;
    // La page peut modifier la liste des contrôles : on retrouve le nôtre.
    auto find = [&]() -> Control* {
        auto it = d->controlIndex.find(node);
        return tab().doc == d && it != d->controlIndex.end() ? &d->controls[it->second] : nullptr;
    };
    auto event = [&](const char* type) {
        if (d->script && tab().doc == d) pageEvent(node, type);
    };
    Control& c = d->controls[index];
    switch (c.type) {
    case ControlType::Checkbox:
    case ControlType::Radio:
        if (c.type == ControlType::Checkbox) c.checked = !c.checked;
        else {
            for (Control& o : d->controls)
                if (o.type == ControlType::Radio && o.form == c.form && o.name == c.name) o.checked = false;
            c.checked = true;
        }
        event("click");
        event("input");
        event("change");
        break;
    case ControlType::Submit:
        if (!pageEvent(node, "click")) break;
        if (Control* k = find()) submit(k->form, k - d->controls.data());
        break;
    case ControlType::Button: pageEvent(node, "click"); break;
    case ControlType::Select:
        event("click");
        if (Control* k = find()) {
            choiceControl_ = k - d->controls.data();
            openPanel(Panel::Choices);
        }
        break;
    default: {
        event("click");
        Control* k = find();
        if (!k) return;
        std::string out;
        bool password = k->type == ControlType::Password;
        if (!pf_.keyboard(k->label.empty() ? k->name : k->label, k->value, password, clipboard_, out)) return;
        k->value = out;
        event("input");
        event("change");
        k = find();
        if (!k) return;
        // Comme la touche Entrée : un formulaire à champ unique part aussitôt.
        int fields = 0, button = -1;
        for (size_t i = 0; i < d->controls.size(); i++) {
            const Control& o = d->controls[i];
            if (o.form != k->form) continue;
            if (o.type == ControlType::Text || o.type == ControlType::Password ||
                o.type == ControlType::TextArea) fields++;
            if (o.type == ControlType::Submit && button < 0) button = i;
        }
        if (k->type == ControlType::Text && fields == 1 && k->form >= 0) submit(k->form, button);
    }
    }
}

// Active le lien ou le champ le plus proche du point touché.
const Node* App::dragTargetAt(float px, float py) const {
    Document* d = tab().doc.get();
    if (!d || !d->script) return nullptr;
    const Node* found = nullptr;
    float best = 1e9f, area = 0;
    for (const Item& it : d->items) {
        float dx = std::max({it.x - px, 0.0f, px - (it.x + it.w)});
        float dy = std::max({it.y - py, 0.0f, py - (it.y + it.h)});
        float dist = std::sqrt(dx * dx + dy * dy), a = it.w * it.h;
        if (dist >= 7 / tab().zoom || dist > best || (dist == best && a > area) || !it.node) continue;
        const Node* n = it.drawing && dist == 0 ? d->pick(it, px, py) : it.node;
        if (!d->script->draggable(n)) continue;
        found = n;
        best = dist;
        area = a;
    }
    return found;
}

void App::dragPage(const char* type, float px, float py) {
    std::shared_ptr<Document> d = tab().doc;
    if (!d || d != dragDoc_ || !d->script) return;
    float scroll = std::max(0.0f, tab().y + kTopH / tab().zoom);
    d->script->setScroll(scroll);
    auto start = std::chrono::steady_clock::now();
    d->script->pointer(dragNode_, type, px, py - scroll);
    applyScript(tab());
    // Sur console, chaque mouvement peut coûter cher : on attend autant qu'il a duré.
    auto end = std::chrono::steady_clock::now();
    dragNext_ = end + (end - start) / 4;
}

void App::tap(float px, float py) {
    Document* d = doc();
    if (!d) return;
    tapX_ = px;
    tapY_ = py;
    // Le plus précis l'emporte : d'abord ce qui réagit vraiment (lien, champ, bouton),
    // puis le plus proche, puis le plus petit (le bouton plutôt que le fond de sa carte).
    float reach = 7 / tab().zoom, best = reach, area = 0;
    int level = 0;
    const Item* hit = nullptr;
    const Node* node = nullptr;
    Script* js = d->script.get();
    for (const Item& it : d->items) {
        float dx = std::max({it.x - px, 0.0f, px - (it.x + it.w)});
        float dy = std::max({it.y - py, 0.0f, py - (it.y + it.h)});
        float dist = std::sqrt(dx * dx + dy * dy);
        if (dist >= reach) continue;
        bool target = it.link >= 0 || it.type == ItemType::Control;
        const Node* n = it.drawing && dist == 0 ? d->pick(it, px, py) : it.node;
        int l = target ? 2 : js ? js->clickable(n) : 0;
        float a = it.w * it.h;
        if (!l || l < level || (l == level && (dist > best || (dist == best && a > area)))) continue;
        level = l;
        best = dist;
        area = a;
        hit = &it;
        node = n;
    }
    logLine("tap " + std::to_string(px) + "," + std::to_string(py) + " cible " + (hit ? hit->text + " " + (node ? node->tag : "-") + " niveau " + std::to_string(level) : std::string("aucune")));
    if (!hit) return;
    if (hit->type == ItemType::Control) { activateControl(hit->ref); return; }
    // Copies : l'événement peut remettre la page en forme.
    std::string link = hit->link >= 0 ? d->links[hit->link] : "";
    if (js) {
        press_ = {tab().doc, node, link, hit->x, hit->y, hit->w, hit->h, false};
        return;
    }
    if (!link.empty()) navigate(tab(), link, true);
}

void App::runPress() {
    Press p;
    std::swap(p, press_);
    if (tab().doc != p.doc) return;
    const Node* node = p.node;
    std::string link = p.link;
    std::shared_ptr<Document> keep = p.doc;
    if (!pageEvent(node, "tap") || link.empty()) return;
    if (text::startsWith(link, "javascript:")) {
        keep->script->eval(url::decode(link.substr(11)));
        applyScript(tab());
    } else navigate(tab(), link, true);
}

int App::textItemAt(float px, float py) const {
    const Document* d = tab().doc.get();
    if (!d) return -1;
    float best = 1e9f;
    int hit = -1;
    for (size_t i = 0; i < d->items.size(); i++) {
        const Item& it = d->items[i];
        if (it.type != ItemType::Text) continue;
        float dx = std::max({it.x - px, 0.0f, px - (it.x + it.w)});
        float dy = std::max({it.y - py, 0.0f, py - (it.y + it.h)});
        // La ligne touchée l'emporte sur un mot proche d'une autre ligne.
        float score = dy * 1000 + dx;
        if (score < best) { best = score; hit = i; }
    }
    return hit;
}

std::string App::selectedText() const {
    const Document* d = tab().doc.get();
    if (!d || selA_ < 0) return "";
    std::string out;
    const Item* prev = nullptr;
    for (int i = std::min(selA_, selB_); i <= std::max(selA_, selB_) && i < int(d->items.size()); i++) {
        const Item& it = d->items[i];
        if (it.type != ItemType::Text) continue;
        if (prev) {
            if (it.y > prev->y + prev->h + 2) out += '\n';
            else if (it.spaceBefore || it.y >= prev->y + prev->h - 2) out += ' ';
        }
        out += it.text;
        prev = &it;
    }
    return out;
}

void App::updatePage(const Input& in) {
    Tab& t = tab();
    const Settings& s = store_.settings;

    // Boutons physiques
    static const float speeds[3] = {4, 7, 12};
    float speed = speeds[s.scrollSpeed];
    if (std::fabs(in.padY) > 0.15f) { t.y -= in.padY * speed / t.zoom; velY_ = 0; }
    if (std::fabs(in.padX) > 0.15f) { t.x += in.padX * speed / t.zoom; velX_ = 0; }
    if (mode_ == Mode::Zoom) {
        if (in.down & kUp) setZoom(t.zoom + 0.25f);
        if (in.down & kDown) setZoom(t.zoom - 0.25f);
    } else {
        if (in.held & kUp) t.y -= speed / t.zoom;
        if (in.held & kDown) t.y += speed / t.zoom;
    }
    if (in.down & kLeft) t.y -= viewH() * 0.85f;
    if (in.down & kRight) t.y += viewH() * 0.85f;
    if (in.down & kZL) setZoom(t.zoom - 0.25f);
    if (in.down & kZR) setZoom(t.zoom + 0.25f);
    if (in.down & kL) back(-1);
    if (in.down & kR) back(1);
    if (in.down & kB) { if (tab().loader) stop(); else if (selA_ >= 0) clearSelection(); else back(-1); }
    if (in.down & kY) urlKeyboard();
    if (in.down & (kX | kStart)) { openPanel(Panel::Menu); return; }
    if (in.down & kSelect) cycleMode();

    bool pressed = in.touching && !touching_;
    bool released = !in.touching && touching_;
    if (pressed) {
        startX_ = lastX_ = in.tx;
        startY_ = lastY_ = in.ty;
        touching_ = true;
        dragging_ = false;
        dragNode_ = nullptr;
        dragDoc_.reset();
        velX_ = velY_ = 0;
        if (in.ty < kBarH) { touching_ = false; startY_ = -1; toolbarTap(in.tx); touching_ = true; return; }
    }
    if (!touching_) {
        t.x += velX_;
        t.y += velY_;
        velX_ *= 0.92f;
        velY_ *= 0.92f;
        if (std::fabs(velY_) < 0.3f) velY_ = 0;
        if (std::fabs(velX_) < 0.3f) velX_ = 0;
        clampView();
        return;
    }
    if (startY_ < kBarH) {  // geste commencé sur la barre : ignoré jusqu'au relâchement
        if (released) touching_ = false;
        clampView();
        return;
    }
    bool wasDragging = dragging_;
    if (std::fabs(lastX_ - startX_) > 6 || std::fabs(lastY_ - startY_) > 6) dragging_ = true;

    float x = in.touching ? in.tx : lastX_, y = in.touching ? in.ty : lastY_;
    if (in.touching && (std::fabs(x - startX_) > 6 || std::fabs(y - startY_) > 6)) dragging_ = true;

    if (mode_ == Mode::Zoom) {
        bool onButtons = startY_ >= kZoomBarY;
        if (pressed && onButtons) {
            if (x < 60) setZoom(t.zoom - 0.25f);
            else if (x >= 130 && x < 190) setZoom(t.zoom + 0.25f);
            else if (x >= 250) setZoom(1);
        }
        if (!onButtons) {
            float ox = kPageW / 2 - 160 / kOverview;
            if (pressed) {
                float maxTop = t.doc ? std::max(0.0f, t.doc->height - (kZoomBarY - kBarH) / kOverview) : 0;
                overviewY_ = std::max(0.0f, std::min(t.y + viewH() / 2 - (kZoomBarY - kBarH) / kOverview / 2, maxTop));
                float px = x / kOverview + ox, py = (y - kBarH) / kOverview + overviewY_;
                // Toucher hors du cadre le recentre sur le point.
                if (px < t.x || px > t.x + viewW() || py < t.y || py > t.y + viewH()) {
                    t.x = px - viewW() / 2;
                    t.y = py - viewH() / 2;
                }
            } else if (in.touching) {
                t.x += (x - lastX_) / kOverview;
                t.y += (y - lastY_) / kOverview;
            }
        }
    } else {
        float k = t.zoom, below = kTopH / t.zoom;  // l'écran du bas montre la suite
        float px = x / k + t.x, py = (y - kBarH) / k + t.y + below;
        bool onActions = selA_ >= 0 && startY_ >= kActionsY;
        if (mode_ == Mode::Scroll) {
            // Un glissement vers le côté sur un curseur appartient à la page ;
            // vers le haut ou le bas, il la fait toujours défiler.
            if (in.touching && dragging_ && !wasDragging && std::fabs(x - startX_) > std::fabs(y - startY_)) {
                float sx = startX_ / k + t.x, sy = (startY_ - kBarH) / k + t.y + below;
                if (const Node* n = dragTargetAt(sx, sy)) {
                    dragNode_ = n;
                    dragDoc_ = t.doc;
                    logLine("glissement pris par la page");
                    dragPage("pointerdown", sx, sy);
                }
            }
            if (dragNode_) {
                if (released) {
                    dragPage("pointermove", px, py);
                    dragPage("pointerup", px, py);
                    dragNode_ = nullptr;
                    dragDoc_.reset();
                    touching_ = false;
                    velX_ = velY_ = 0;
                } else if (std::chrono::steady_clock::now() >= dragNext_ && (x != lastX_ || y != lastY_)) {
                    dragPage("pointermove", px, py);
                    lastX_ = x;
                    lastY_ = y;
                }
                clampView();
                return;
            }
            if (in.touching && !pressed && dragging_) {
                t.x -= (x - lastX_) / k;
                t.y -= (y - lastY_) / k;
                velX_ = -(x - lastX_) / k;
                velY_ = -(y - lastY_) / k;
            }
            if (released && !dragging_ && y < kStatusY) {
                velX_ = velY_ = 0;
                touching_ = false;
                tap(px, py);
                return;
            }
        } else if (onActions) {
            if (released) {
                std::string sel = selectedText();
                if (x < 110) { clipboard_ = sel.substr(0, 500); toast(tr("Texte copié", "Text copied")); clearSelection(); }
                else if (x < 220) {
                    const SearchEngine e = searchEngine(s.engine);
                    touching_ = false;
                    navigate(t, std::string(e.action) + "?" + e.field + "=" + url::encode(sel.substr(0, 200)), true);
                    return;
                } else clearSelection();
            }
        } else if (in.touching) {
            // Près des bords, la page défile pour étendre la sélection.
            if (!pressed && dragging_) {
                if (y > kStatusY - 14) t.y += 4 / t.zoom;
                if (y < kBarH + 14) t.y -= 4 / t.zoom;
                clampView();
                py = (y - kBarH) / k + t.y + below;
            }
            int i = textItemAt(px, py);
            if (pressed) selA_ = selB_ = i;
            else if (i >= 0) selB_ = i;
        }
    }
    lastX_ = x;
    lastY_ = y;
    if (released) {
        touching_ = false;
        if (std::fabs(velY_) < 2) velY_ = 0;
        if (std::fabs(velX_) < 2) velX_ = 0;
    } else if (mode_ != Mode::Scroll) velX_ = velY_ = 0;
    clampView();
}

bool App::update(const Input& in) {
    frame_++;
    if (toastFrames_ > 0) toastFrames_--;
    poll();
    if (press_.doc) {
        // Une image est d'abord dessinée avec l'appui en évidence.
        if (press_.shown) runPress();
        else press_.shown = true;
    }
    if (panel_ != Panel::None) updatePanel(in);
    else updatePage(in);
    return !quit_;
}
