#include "log.hpp"
#include "lang.hpp"
#include "loader.hpp"
#include "http.hpp"
#include "script.hpp"
#include "text.hpp"
#include "url.hpp"
#include <algorithm>
#include <new>

namespace {
// Limites adaptées à la mémoire de l'ancienne 3DS.
const size_t kMaxHtml = 1024 * 1024;
const size_t kMaxCss = 1536 * 1024;       // par feuille
const size_t kMaxCssTotal = 3072 * 1024;  // toutes les feuilles d'une page
const int kMaxSheets = 32;  // GitHub, par exemple, en a plus de dix
const size_t kMaxImageBytes = 768 * 1024;
const size_t kImageBudget = 3 * 1024 * 1024;  // pixels décodés, par page
const size_t kMaxScript = 384 * 1024;          // par fichier
const size_t kMaxScriptTotal = 768 * 1024;
const size_t kMaxScripts = 40;
const int kMaxFetches = 10;                    // fetch() d'une page
const size_t kMaxFetch = 1600 * 1024;

std::string originOf(const std::string& u) {
    size_t a = u.find("://");
    if (a == std::string::npos) return "";
    return text::lower(u.substr(0, u.find_first_of("/?#", a + 3)));
}

std::string metaCharset(const std::string& html) {
    std::string head = text::lower(html.substr(0, 4096));
    size_t p = head.find("charset=");
    if (p == std::string::npos) return "";
    p += 8;
    while (p < head.size() && (head[p] == '"' || head[p] == '\'')) p++;
    size_t e = p;
    while (e < head.size() && (isalnum((unsigned char)head[e]) || head[e] == '-' || head[e] == '_')) e++;
    return head.substr(p, e - p);
}

std::string messagePage(const std::string& title, const std::string& detail, const std::string& link) {
    std::string h = "<title>" + text::escapeHtml(title) + "</title><h2>" + text::escapeHtml(title) +
                    "</h2><p>" + text::escapeHtml(detail) + "</p>";
    if (!link.empty()) h += "<p><a href=\"" + text::escapeHtml(link) + "\">" + tr("Réessayer", "Retry") + "</a></p>";
    return h;
}

void styles(const Node& n, Document& d, const std::string& base, int& sheets, size_t& cssBytes,
            const std::atomic<bool>& cancel, std::atomic<size_t>& progress, float width) {
    if (cancel) return;
    if (n.tag == "noscript" || n.isText()) return;
    if (n.tag == "style") d.css.add(n.textContent(), int(width));
    else if (n.tag == "link" && text::lower(n.get("rel")).find("stylesheet") != std::string::npos &&
             text::lower(n.get("rel")).find("alternate") == std::string::npos) {
        std::string media = text::lower(n.get("media"));
        std::string u = url::resolve(base, n.get("href"));
        // Les feuilles de polices ne servent à rien : la console a la sienne.
        bool wanted = media.find("print") == std::string::npos && u.find("//fonts.googleapis.com/") == std::string::npos &&
                      url::isLoadable(u) && !n.get("href").empty();
        if (wanted && (sheets >= kMaxSheets || cssBytes >= kMaxCssTotal)) logLine("css ignore (limite) " + u);
        else if (wanted) {
            sheets++;
            http::Request r;
            r.url = u;
            r.maxBytes = std::min(kMaxCss, kMaxCssTotal - cssBytes);
            r.cancel = &cancel;
            r.progress = &progress;
            http::Response res = http::fetch(r);
            if (res.ok() && res.status < 400) {
                cssBytes += res.body.size();
                d.css.add(res.body, int(width));
            }
            logLine("css " + std::to_string(res.status) + " " + std::to_string(res.body.size()) + " o" +
                    (res.truncated ? " TRONQUE " : " ") + res.error + " regles " + std::to_string(d.css.ruleCount()) + " " + u);
        }
    }
    for (const auto& c : n.children) styles(*c, d, base, sheets, cssBytes, cancel, progress, width);
}

// Sources des scripts classiques, dans l'ordre de la page.
void scripts(Node& n, const std::string& base, std::vector<std::pair<Node*, std::string>>& out, size_t& bytes,
             const std::atomic<bool>& cancel, std::atomic<size_t>& progress) {
    if (cancel || n.isText()) return;
    if (n.tag == "script") {
        std::string type = text::lower(n.get("type"));
        if (!type.empty() && type.find("javascript") == std::string::npos) return;  // données, modules
        if (out.size() >= kMaxScripts || bytes >= kMaxScriptTotal) return;
        std::string code;
        if (const std::string* src = n.attr("src")) {
            http::Request r;
            r.url = url::resolve(base, *src);
            if (!url::isLoadable(r.url)) return;
            r.maxBytes = std::min(kMaxScript, kMaxScriptTotal - bytes);
            r.cancel = &cancel;
            r.progress = &progress;
            http::Response res = http::fetch(r);
            // Un script coupé ne s'analyserait pas.
            if (!res.ok() || res.truncated || res.status >= 400) return;
            code = text::toUtf8(res.body, res.charset);
        } else code = n.textContent();
        if (code.size() > kMaxScript) return;
        bytes += code.size();
        if (!code.empty()) out.emplace_back(&n, std::move(code));
        return;
    }
    for (const auto& c : n.children) scripts(*c, base, out, bytes, cancel, progress);
}
}

Loader::Loader(LoadRequest req, const FontMetrics& fm) : req_(std::move(req)), fm_(fm) {
    if (!worker_.start([this] { run(); })) done_ = true;
}

Loader::~Loader() {
    cancel_ = true;
    worker_.join();
}

std::shared_ptr<Document> Loader::takeDocument() {
    Lock l(mutex_);
    std::shared_ptr<Document> d;
    d.swap(ready_);
    return d;
}

std::vector<std::pair<int, std::shared_ptr<Image>>> Loader::takeImages() {
    Lock l(mutex_);
    std::vector<std::pair<int, std::shared_ptr<Image>>> v;
    v.swap(images_);
    return v;
}

std::shared_ptr<Document> Loader::build() {
    auto doc = std::make_shared<Document>();
    std::string html;
    doc->url = req_.url;
    bool network = req_.internalHtml.empty();
    bool active = false;  // JavaScript pour cette page
    if (!network) html = req_.internalHtml;
    else {
        http::Request r;
        r.url = url::withoutFragment(req_.url);
        r.post = req_.post;
        r.postData = req_.postData;
        r.maxBytes = kMaxHtml;
        r.cancel = &cancel_;
        r.progress = &progress_;
        http::Response res = http::fetch(r);
        if (cancel_) return nullptr;
        if (!res.ok()) {
            html = messagePage(tr("Page inaccessible", "Page unavailable"), res.error, req_.url);
            network = false;
        } else {
            std::string frag = url::fragment(req_.url);
            doc->url = res.finalUrl + (frag.empty() ? "" : "#" + frag);
            const std::string& ct = res.contentType;
            if (ct.find("image/") == 0) {
                html = "<body><img src=\"" + text::escapeHtml(res.finalUrl) + "\"></body>";
            } else if (ct.empty() || ct.find("html") != std::string::npos) {
                std::string cs = res.charset.empty() ? metaCharset(res.body) : res.charset;
                html = text::toUtf8(res.body, cs);
                active = req_.scripts;
            } else if (ct.find("text/") == 0 || ct.find("json") != std::string::npos ||
                       ct.find("xml") != std::string::npos) {
                html = "<pre>" + text::escapeHtml(text::toUtf8(res.body, res.charset)) + "</pre>";
            } else {
                html = messagePage(tr("Contenu non pris en charge", "Unsupported content"), ct, "");
            }
            if (res.truncated) html += tr("<p><b>[Page trop longue : suite non chargée]</b></p>", "<p><b>[Page too long: the rest was not loaded]</b></p>");
            if (html.empty())
                html = messagePage(tr("Page vide", "Empty page"), tr("Code HTTP ", "HTTP code ") + std::to_string(res.status), req_.url);
        }
    }
    doc->dom = parseHtml(html, active);
    doc->collect();
    if (req_.layout.authorStyles) {
        int sheets = 0;
        size_t cssBytes = 0;
        styles(*doc->dom, *doc, doc->url, sheets, cssBytes, cancel_, progress_, req_.layout.width);
    } else {
        doc->css = StyleSheet();
    }
    if (active && !cancel_) {
        std::vector<std::pair<Node*, std::string>> code;
        size_t bytes = 0;
        scripts(*doc->dom, doc->url, code, bytes, cancel_, progress_);
        doc->script = std::make_shared<Script>(*doc);
        std::string origin = originOf(doc->url);
        int fetches = 0;
        // Comme un navigateur : un autre site n'est lisible que s'il l'autorise, et sans cookies.
        Fetcher fetcher = [this, origin, &fetches](const std::string& u, Fetched& out) {
            if (cancel_ || !url::isLoadable(u) || originOf(u).empty() || ++fetches > kMaxFetches) return false;
            bool same = originOf(u) == origin;
            http::Request r;
            r.url = url::withoutFragment(u);
            r.maxBytes = kMaxFetch;
            r.timeout = 60;  // les gros fichiers de données sont lents à arriver sur la console
            r.cookies = same;
            if (!same) r.origin = origin;
            r.cancel = &cancel_;
            r.progress = &progress_;
            http::Response res = http::fetch(r);
            logLine("fetch " + std::to_string(res.status) + " " + std::to_string(res.body.size()) + " o" +
                    (res.truncated ? " TRONQUE " : " ") + res.error + " " + u);
            if (!res.ok() || res.truncated) return false;
            if (originOf(res.finalUrl) != origin &&
                (same || (res.allowOrigin != "*" && text::lower(res.allowOrigin) != origin))) return false;
            out = {int(res.status), res.finalUrl, res.contentType, text::toUtf8(res.body, res.charset)};
            return true;
        };
        logLine("scripts : " + std::to_string(code.size()) + " a executer, " + req_.url);
        doc->script->load(code, &cancel_, fetcher);
        logLine("scripts finis, erreurs " + std::to_string(doc->script->errors()));
        if (doc->script->takeDirty()) doc->refresh();
    }
    if (doc->title.empty()) doc->title = doc->url;
    doc->layout(req_.layout, fm_);
    // Page entièrement fabriquée par du JavaScript que Nomade n'exécute pas (modules, ou
    // scripts désactivés) : on le dit, plutôt que de montrer un écran blanc.
    bool blank = std::none_of(doc->items.begin(), doc->items.end(), [](const Item& i) {
        return i.type != ItemType::Rect || i.drawing;
    });
    std::string lowered = blank ? text::lower(html) : std::string();
    if (blank && !cancel_ && lowered.find(active ? "type=\"module\"" : "<script") != std::string::npos) {
        auto notice = std::make_shared<Document>();
        notice->url = doc->url;
        notice->title = doc->title;
        notice->dom = parseHtml(messagePage(
            tr("Page sans contenu", "Page with no content"),
            active ? tr("Ce site construit sa page avec un JavaScript trop récent pour Nomade.",
                        "This site builds its page with JavaScript that is too modern for Nomade.")
                   : tr("Ce site a besoin de JavaScript. Vous pouvez l'activer dans les paramètres.",
                        "This site needs JavaScript. You can turn it on in the settings."), ""), false);
        notice->collect();
        notice->layout(req_.layout, fm_);
        doc = notice;
    }
    return cancel_ ? nullptr : doc;
}

void Loader::run() {
    bool published = false;
    try {
        std::shared_ptr<Document> doc = build();
        std::vector<std::string> urls;
        if (doc) {
            for (const auto& i : doc->images) urls.push_back(i.url);
            Lock l(mutex_);
            ready_ = doc;
            published = true;
        }
        doc.reset();  // à partir d'ici la page appartient à l'interface
        size_t used = 0;
        for (size_t i = 0; i < urls.size() && !cancel_ && req_.layout.showImages; i++) {
            http::Request r;
            r.url = urls[i];
            r.maxBytes = kMaxImageBytes;
            r.cancel = &cancel_;
            r.progress = &progress_;
            http::Response res = http::fetch(r);
            if (!res.ok() || res.truncated || res.status >= 400) continue;
            std::shared_ptr<Image> img = decodeImage(res.body, 392, 512);
            if (!img || used + img->rgba.size() > kImageBudget) continue;
            used += img->rgba.size();
            Lock l(mutex_);
            images_.emplace_back(int(i), img);
        }
    } catch (const std::bad_alloc&) {
        // Page déjà affichée : on renonce seulement aux images restantes.
        if (published) { done_ = true; return; }
        auto doc = std::make_shared<Document>();
        doc->url = req_.url;
        doc->title = tr("Mémoire insuffisante", "Out of memory");
        doc->dom = parseHtml(messagePage(tr("Mémoire insuffisante", "Out of memory"),
            tr("Cette page est trop lourde pour la console. Fermez des onglets ou désactivez les images.", "This page is too heavy for the console. Close some tabs or turn images off."), ""));
        doc->layout(req_.layout, fm_);
        Lock l(mutex_);
        ready_ = doc;
    }
    done_ = true;
}
