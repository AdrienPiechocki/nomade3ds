#include "log.hpp"
#include "svg.hpp"
#include "lang.hpp"
#include "document.hpp"
#include "text.hpp"
#include "url.hpp"
#include <cstdlib>
#include <cstring>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace {
const size_t kMaxItems = 30000;
const Color kBorder = 0x9aa0a6ff;
const float kPad = 4;  // marge de la page à gauche et à droite

struct Ctx { int link = -1; Color bg = 0; };

int luminance(Color c) {
    return (299 * int(c >> 24) + 587 * int((c >> 16) & 255) + 114 * int((c >> 8) & 255)) / 1000;
}

// Une image ou un mot d'une ligne en cours ; box non vide : un bloc en ligne
// déjà mis en page, à déplacer à sa place définitive.
struct Piece {
    Item item;
    std::vector<Item> box;
};
struct Float { float x1, x2, bottom; bool right; };
struct Widths { float min = 0, max = 0; };
struct Frame { int bg = -1, bottom = -1, left = -1, right = -1; };

// Marges, bordures et remplissages résolus, bornés pour un écran de 400 pixels.
struct Box {
    float m[4], p[4], b[4];
    float left() const { return m[kSideLeft] + b[kSideLeft] + p[kSideLeft]; }
    float right() const { return m[kSideRight] + b[kSideRight] + p[kSideRight]; }
    float frame() const { return b[kSideLeft] + p[kSideLeft] + p[kSideRight] + b[kSideRight]; }
};

Box boxOf(const Style& s, float containing) {
    Box x;
    for (int i = 0; i < 4; i++) {
        bool vertical = i == kSideTop || i == kSideBottom;
        // Sur 400 pixels, les grandes marges d'un site de bureau mangeraient la page.
        float max = vertical ? 32 : std::min(containing * 0.1f, 24.0f);
        x.m[i] = std::max(0.0f, std::min(s.margin[i].resolve(containing), max));
        x.p[i] = std::max(0.0f, std::min(s.padding[i].resolve(containing), max));
        x.b[i] = s.border[i];
    }
    return x;
}

bool isSpaceOnly(const std::string& s) { return s.find_first_not_of(" \t\r\n\f") == std::string::npos; }

std::string transformed(const std::string& s, Transform t) {
    if (t == Transform::None) return s;
    std::string o;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = text::nextCodepoint(s, i);
        bool upper = t == Transform::Upper;
        if (upper && ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7))) c -= 32;
        else if (!upper && ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))) c += 32;
        text::appendUtf8(o, c);
    }
    return o;
}

class Layouter {
public:
    Layouter(Document& d, const LayoutOptions& o, const FontMetrics& f) : d_(d), opt_(o), fm_(f) {}

    bool redraw(const Node& n) {
        auto style = d_.styleCache.find(&n);
        if (style == d_.styleCache.end()) return false;
        for (const Item& it : d_.items)  // les autres dessins affichés gardent leur place
            if (it.drawing) drawn_.insert(it.node);
        bool found = false;
        for (Item& it : d_.items) {
            if (it.node != &n || !it.drawing) continue;
            std::shared_ptr<Image> img = trace(n, style->second, it.drawing->w, it.drawing->h);
            if (!img) return false;
            it.drawing = img;
            found = true;
        }
        return found;
    }

    void run() {
        d_.items.clear();
        d_.links.clear();
        d_.anchors.clear();
        d_.boxes.clear();
        d_.background = 0;
        d_.contentWidth = opt_.width;
        if (d_.styleBase != opt_.baseSize || d_.styleAuthor != opt_.authorStyles) {
            d_.styleCache.clear();
            d_.styleBase = opt_.baseSize;
            d_.styleAuthor = opt_.authorStyles;
        }
        left_ = kPad;
        right_ = opt_.width - kPad;
        y_ = 2;
        lineX_ = left_;
        Style root;
        root.display = Display::Block;
        root.size = opt_.baseSize;
        if (d_.dom) for (const auto& c : d_.dom->children) node(*c, root, Ctx());
        flush();
        clearFloats(0);
        d_.height = y_ + 6;
        overlays();
        forgetDrawings();
    }

private:
    const Node* cur_ = nullptr;
    std::unordered_set<const Node*> drawn_;  // dessins repris par cette mise en forme
    struct Current {
        Layouter& l;
        const Node* node;
        const Node* before;
        float top;
        size_t first;
        float minHeight = 0;  // élément en ligne : sa ligne n'est pas encore posée
        Current(Layouter& layouter, const Node& n) : l(layouter), node(&n), before(layouter.cur_), top(layouter.y_), first(layouter.d_.items.size()) { l.cur_ = node; }
        ~Current() {
            l.cur_ = before;
            if (!l.d_.script) return;
            // Largeur : celle de ce qui a été dessiné pour l'élément.
            float x0 = 1e9f, x1 = -1e9f;
            for (size_t i = first; i < l.d_.items.size(); i++) {
                x0 = std::min(x0, l.d_.items[i].x);
                x1 = std::max(x1, l.d_.items[i].x + l.d_.items[i].w);
            }
            if (x1 < x0) { x0 = l.left_; x1 = l.right_; }
            l.d_.boxes[node] = {top, std::max(top + minHeight, l.y_), x0, x1};
        }
    };
    bool full() const { return d_.items.size() >= kMaxItems; }

    struct Floating { const Node* node; const Style* style; Ctx ctx; };
    std::vector<Floating> floating_;
    bool inOverlay_ = false;

    // Valeur « 12px » posée par un script dans l'attribut style, -1 sinon.
    static float pixels(const Node& n, const char* property) {
        const std::string style = ";" + n.get("style");
        const std::string key = std::string(property) + ":";
        for (size_t at = style.find(key); at != std::string::npos; at = style.find(key, at + 1)) {
            size_t before = style.find_last_not_of(' ', at - 1);
            if (before == std::string::npos || style[before] != ';') continue;
            char* end = nullptr;
            float v = std::strtof(style.c_str() + at + key.size(), &end);
            if (end && std::strncmp(end, "px", 2) == 0) return std::max(0.0f, v);
        }
        return -1;
    }

    void overlays() {
        inOverlay_ = true;
        std::vector<Floating> list;
        list.swap(floating_);
        for (const Floating& f : list) {
            float x = std::min(pixels(*f.node, "left"), float(opt_.width - 60));
            float width = pixels(*f.node, "width");
            if (width < 60) width = opt_.width - x - kPad;
            left_ = x;
            right_ = std::min(float(opt_.width), x + width);
            y_ = pixels(*f.node, "top");
            lineX_ = left_;
            lastMargin_ = 0;
            size_t first = d_.items.size();
            node(*f.node, *f.style, f.ctx);
            flush();
            for (size_t i = first; i < d_.items.size(); i++) d_.items[i].overlay = true;
            d_.height = std::max(d_.height, y_ + 6);
        }
        inOverlay_ = false;
    }

    const Style& styleOf(const Node& n, const Style& parent) {
        auto it = d_.styleCache.find(&n);
        if (it != d_.styleCache.end()) return it->second;
        return d_.styleCache.emplace(&n, d_.css.compute(n, parent, opt_.baseSize, opt_.authorStyles))
            .first->second;
    }

    static bool isBox(const Style& s) {
        return s.display != Display::Inline && s.display != Display::None;
    }

    void node(const Node& n, const Style& parent, Ctx ctx) {
        if (full()) return;
        if (n.isText()) { textRun(n.text, parent, ctx); return; }
        const Style& s = styleOf(n, parent);
        if (s.display == Display::None) return;
        if (const std::string* id = n.attr("id")) d_.anchors.emplace(*id, y_);
        const std::string& t = n.tag;
        if (s.absolute && d_.script && !inOverlay_ && s.display != Display::None) {
            const std::string role = n.get("role");
            if ((role == "dialog" || role == "tooltip") && pixels(n, "left") >= 0 && pixels(n, "top") >= 0) {
                floating_.push_back({&n, &s, ctx});
                return;
            }
        }
        Current current(*this, n);  // élément auquel rattacher ce qui est dessiné
        bool noLink = false;
        if (t == "a") {
            if (const std::string* name = n.attr("name")) d_.anchors.emplace(*name, y_);
            if (const std::string* href = n.attr("href")) {
                std::string u = url::resolve(d_.url, *href);
                if (url::isLoadable(u) || (d_.script && href->compare(0, 11, "javascript:") == 0)) {
                    if (!url::isLoadable(u)) u = *href;
                    ctx.link = d_.links.size(); d_.links.push_back(u);
                } else noLink = true;
            }
        }
        if ((t == "html" || t == "body") && s.background) d_.background = s.background;
        if (s.background & 0xff) ctx.bg = blend(s.background, ctx.bg);

        if (t == "br") {
            if (line_.empty()) y_ += lineHeight(s);
            else flush();
            return;
        }
        if (t == "img") { image(n, s, ctx); return; }
        if (t == "svg") { drawing(n, s, ctx); return; }
        int ctl = controlOf(n);
        if (ctl >= 0) { control(ctl, s, ctx); return; }
        if (t == "iframe") {
            std::string src = url::resolve(d_.url, n.get("src"));
            if (!n.get("src").empty() && url::isLoadable(src)) {
                flush();
                Ctx c = ctx; c.link = d_.links.size(); d_.links.push_back(src);
                Style ls = s; ls.underline = true;
                textRun(tr("[Cadre intégré]", "[Embedded frame]"), ls, c);
                flush();
            }
            return;
        }

        if (s.display == Display::Inline) {
            Style plain;
            const Style* st = &s;
            if (noLink) { plain = s; plain.underline = false; st = &plain; }
            current.minHeight = lineHeight(*st);
            inlineElement(n, *st, ctx);
        } else if (s.floating) floatBox(n, s, ctx);
        else if (s.display == Display::InlineBlock) inlineBlock(n, s, ctx);
        else {
            flush();
            if (s.clear) clearFloats(0);
            block(n, s, ctx, left_, right_ - left_, -1);
        }
    }

    void inlineElement(const Node& n, const Style& s, const Ctx& ctx) {
        float width = right_ - left_;
        Box b = boxOf(s, width);
        pendingGap_ += b.left();
        size_t first = line_.size();
        for (const auto& c : n.children) node(*c, s, ctx);
        pendingGap_ += b.right();
        // Fond des éléments en ligne, sur la partie restée sur la ligne.
        if (s.background)
            for (size_t i = first; i < line_.size(); i++)
                if (line_[i].item.type == ItemType::Text && line_[i].box.empty())
                    line_[i].item.ref = int(s.background);
    }

    float lineHeight(const Style& s) const { return std::ceil(s.size * s.lineHeight); }

    void rect(float x, float y, float w, float h, Color c) {
        Item it;
        it.node = cur_;
        it.x = x; it.y = y; it.w = w; it.h = h; it.color = c;
        d_.items.push_back(it);
    }

    // Met en page un bloc dans la bande [x, x + avail]. forced >= 0 impose la
    // largeur de sa boîte bordure (flottants, blocs en ligne, éléments flex).
    void block(const Node& n, const Style& s, const Ctx& ctx, float x, float avail, float forced) {
        Current current(*this, n);  // les colonnes et les cellules passent ici sans node()
        if (full()) return;
        avail = std::max(avail, 20.0f);
        Box b = boxOf(s, avail);
        float width = forced;
        if (width < 0) {
            width = avail - b.m[kSideLeft] - b.m[kSideRight];
            float natural = width;
            if (s.width.set() && s.display != Display::Table)
                width = s.width.resolve(avail) + (s.borderBox || s.width.unit == Len::Pct ? 0 : b.frame());
            if (s.maxWidth.set())
                width = std::min(width, s.maxWidth.resolve(avail) + (s.borderBox ? 0 : b.frame()));
            if (s.minWidth.set()) width = std::max(width, std::min(natural, s.minWidth.resolve(avail)));
            width = std::max(20.0f, std::min(width, natural));
            float free = avail - width - b.m[kSideLeft] - b.m[kSideRight];
            if (free > 0) {
                bool autoLeft = s.margin[kSideLeft].unit == Len::Auto, autoRight = s.margin[kSideRight].unit == Len::Auto;
                if (autoLeft) b.m[kSideLeft] += autoRight ? free / 2 : free;
                else if (s.align == Align::Center && s.display == Display::Table) b.m[kSideLeft] += free / 2;
            }
        }

        // Marges verticales : les marges adjacentes fusionnent.
        if (y_ > 4) y_ += std::max(0.0f, b.m[kSideTop] - lastMargin_);
        lastMargin_ = 0;

        float bx = x + b.m[kSideLeft], top = y_;
        size_t bgAt = d_.items.size();
        bool bg = (s.background & 0xff) && n.tag != "html" && n.tag != "body";
        if (bg) rect(bx, top, width, 0, s.background);

        float oldLeft = left_, oldRight = right_;
        Align oldAlign = align_;
        std::vector<Float> outer;
        bool context = s.contain || forced >= 0 || s.layout != Layout::Flow;
        if (context) outer.swap(floats_);
        left_ = bx + b.b[kSideLeft] + b.p[kSideLeft];
        right_ = std::max(left_ + 16, bx + width - b.b[kSideRight] - b.p[kSideRight]);
        y_ += b.b[kSideTop] + b.p[kSideTop];
        float contentTop = y_;
        lineX_ = left_;
        align_ = s.align;

        if (n.tag == "hr") {
            if (!b.b[kSideTop] && !b.b[kSideBottom]) { rect(left_, y_, right_ - left_, 1, kBorder); y_ += 1; }
        } else {
            if (s.display == Display::ListItem && !s.noBullet && s.layout == Layout::Flow) marker(n, s, ctx);
            if (s.display == Display::Table) table(n, s, ctx);
            else if (s.layout == Layout::Flex) flex(n, s, ctx);
            else if (s.layout == Layout::Grid) grid(n, s, ctx);
            else for (const auto& c : n.children) node(*c, s, ctx);
        }
        flush();
        if (context) {
            clearFloats(0);
            floats_.swap(outer);
        }
        bool empty = y_ <= contentTop;
        // Une bordure remet les marges des enfants à l'intérieur du cadre.
        if (b.b[kSideBottom] || b.p[kSideBottom]) lastMargin_ = 0;
        y_ += b.p[kSideBottom] + b.b[kSideBottom];

        float h = y_ - top;
        Frame frame;
        if (bg) {
            frame.bg = int(bgAt);
            d_.items[bgAt].h = h;
            if (h <= 0) d_.items[bgAt].w = 0;
        }
        if (h > 0 && !(empty && n.tag != "hr" && !b.p[kSideTop] && !b.p[kSideBottom])) {
            auto color = [&](int i) { return s.borderColor[i] ? s.borderColor[i] : kBorder; };
            if (b.b[kSideTop]) rect(bx, top, width, b.b[kSideTop], color(kSideTop));
            auto edge = [&](int& index, float ex, float ey, float ew, float eh, Color c) {
                index = int(d_.items.size());
                rect(ex, ey, ew, eh, c);
            };
            if (b.b[kSideBottom])
                edge(frame.bottom, bx, y_ - b.b[kSideBottom], width, b.b[kSideBottom], color(kSideBottom));
            if (b.b[kSideLeft]) edge(frame.left, bx, top, b.b[kSideLeft], h, color(kSideLeft));
            if (b.b[kSideRight])
                edge(frame.right, bx + width - b.b[kSideRight], top, b.b[kSideRight], h, color(kSideRight));
        }

        left_ = oldLeft;
        right_ = oldRight;
        align_ = oldAlign;
        if (b.m[kSideBottom] > lastMargin_) { y_ += b.m[kSideBottom] - lastMargin_; lastMargin_ = b.m[kSideBottom]; }
        lineX_ = left_;
        frame_ = frame;
    }

    // Largeur de la boîte bordure d'un élément qui s'ajuste à son contenu.
    float fitWidth(const Node& n, const Style& s, float avail) {
        Box b = boxOf(s, avail);
        float max = avail - b.m[kSideLeft] - b.m[kSideRight];
        float w = s.width.set() ? s.width.resolve(avail) + (s.borderBox || s.width.unit == Len::Pct ? 0 : b.frame())
                                : intrinsic(n, s).max - b.m[kSideLeft] - b.m[kSideRight];
        if (s.maxWidth.set()) w = std::min(w, s.maxWidth.resolve(avail) + (s.borderBox ? 0 : b.frame()));
        if (s.minWidth.set()) w = std::max(w, s.minWidth.resolve(avail));
        return std::max(8.0f, std::min(std::ceil(w), max));
    }

    void floatBox(const Node& n, const Style& s, const Ctx& ctx) {
        flush();
        if (s.clear) clearFloats(0);
        float avail = right_ - left_;
        Box b = boxOf(s, avail);
        float width = fitWidth(n, s, avail);
        float outer = width + b.m[kSideLeft] + b.m[kSideRight];
        // Trop large pour laisser du texte à côté : un bloc ordinaire.
        if (outer > avail - 90) {
            clearFloats(0);
            block(n, s, ctx, left_, avail, s.width.set() || s.maxWidth.set() ? width : -1);
            return;
        }
        float x1, x2;
        band(x1, x2);
        if (x2 - x1 < outer) { clearFloats(0); x1 = left_; x2 = right_; }
        bool right = s.floating > 0;
        float x = right ? x2 - outer : x1;
        float saveY = y_, saveMargin = lastMargin_;
        lastMargin_ = 0;
        block(n, s, ctx, x, outer, width);
        floats_.push_back({x, x + outer, y_, right});
        y_ = saveY;
        lastMargin_ = saveMargin;
    }

    void inlineBlock(const Node& n, const Style& s, const Ctx& ctx) {
        float avail = right_ - left_;
        Box b = boxOf(s, avail);
        float width = fitWidth(n, s, avail);
        float outer = width + b.m[kSideLeft] + b.m[kSideRight];
        Piece piece;
        bool space = pendingSpace_;
        float gap = pendingGap_;
        // Mise en page sur place, puis on détache les éléments pour les placer.
        std::vector<Piece> line;
        line.swap(line_);
        float saveY = y_, saveX = lineX_, saveMargin = lastMargin_;
        float saveStart = lineStart_, saveEnd = lineEnd_;
        size_t start = d_.items.size();
        pendingSpace_ = false;
        pendingGap_ = 0;
        lastMargin_ = 0;
        block(n, s, ctx, 0, outer, width);
        float height = y_ - saveY;
        piece.box.assign(std::make_move_iterator(d_.items.begin() + start), std::make_move_iterator(d_.items.end()));
        d_.items.resize(start);
        line.swap(line_);
        y_ = saveY;
        lineX_ = saveX;
        lineStart_ = saveStart;
        lineEnd_ = saveEnd;
        lastMargin_ = saveMargin;
        if (piece.box.empty() || height <= 0) return;
        piece.item.w = outer;
        piece.item.h = height;
        piece.item.y = saveY;  // origine de la mise en page provisoire
        piece.item.spaceBefore = space;
        pendingGap_ = gap;
        place(std::move(piece), fm_.width(" ", s.size, false, false));
    }

    void marker(const Node& n, const Style& s, const Ctx& ctx) {
        std::string m = "•";
        const Node* p = n.parent;
        if (p && p->tag == "ol") {
            int i = atoi(p->get("start").c_str());
            if (i == 0) i = 1;
            for (const auto& c : p->children) {
                if (c.get() == &n) break;
                if (c->tag == "li") i++;
            }
            m = std::to_string(i) + ".";
        }
        Item it = textItem(m, s, ctx);
        it.w = fm_.width(m, s.size, s.bold, s.mono);
        it.x = std::max(0.0f, left_ - it.w - 3);
        it.y = y_;
        // La puce s'aligne sur la première ligne, sans en faire partie.
        d_.items.push_back(it);
    }

    // Couleur réellement vue : un fond à 6 % d'opacité sur du noir reste sombre.
    Color blend(Color top, Color under) const {
        uint32_t a = top & 0xff;
        if (a == 0xff) return top;
        if (!under) under = d_.background ? d_.background : 0xffffffff;
        Color out = 0xff;
        for (int shift = 8; shift < 32; shift += 8)
            out |= (((top >> shift) & 0xff) * a + ((under >> shift) & 0xff) * (255 - a)) / 255 << shift;
        return out;
    }

    Item textItem(const std::string& word, const Style& s, const Ctx& ctx) const {
        Item it;
        it.node = cur_;
        it.type = ItemType::Text;
        it.text = word;
        it.size = s.size;
        it.h = lineHeight(s);
        it.color = s.color;
        // Le style d'une page est lu partiellement : on écarte les couleurs illisibles.
        Color bg = ctx.bg ? ctx.bg : d_.background;
        if (bg) {
            bool dark = luminance(bg) < 110;
            if (it.color && std::abs(luminance(it.color) - luminance(bg)) < 60) it.color = 0;
            if (!it.color && dark) it.color = ctx.link >= 0 ? 0x9ecbffff : 0xf1f3f4ff;
        } else if (it.color && luminance(it.color) > 200) it.color = 0;
        it.bold = s.bold;
        it.italic = s.italic;
        it.underline = s.underline;
        it.strike = s.strike;
        it.mono = s.mono;
        it.link = ctx.link;
        it.ref = 0;  // pour le texte : couleur de fond
        return it;
    }

    // Bande libre entre les flottants à la hauteur courante.
    void band(float& x1, float& x2) const {
        x1 = left_;
        x2 = right_;
        for (const Float& f : floats_) {
            if (f.bottom <= y_) continue;
            if (f.right) x2 = std::min(x2, f.x1);
            else x1 = std::max(x1, f.x2);
        }
    }

    void clearFloats(float below) {
        float bottom = below;
        for (const Float& f : floats_) bottom = std::max(bottom, f.bottom);
        if (!floats_.empty() && bottom > y_) { y_ = bottom; lastMargin_ = 0; }
        floats_.clear();
    }

    void startLine(float need) {
        for (;;) {
            band(lineStart_, lineEnd_);
            if (lineEnd_ - lineStart_ >= std::min(need, right_ - left_) || floats_.empty()) break;
            // Pas la place à côté des flottants : on descend sous le premier.
            float next = 1e9f;
            for (const Float& f : floats_) if (f.bottom > y_) next = std::min(next, f.bottom);
            if (next >= 1e9f) break;
            y_ = next;
        }
        lineX_ = lineStart_;
    }

    void place(Piece piece, float spaceWidth) {
        float gap = piece.item.spaceBefore && !line_.empty() ? spaceWidth : 0;
        gap += pendingGap_;
        if (!line_.empty() && lineX_ + gap + piece.item.w > lineEnd_ + 0.5f) { flush(); gap = pendingGap_; }
        if (line_.empty()) startLine(piece.item.w);
        pendingGap_ = 0;
        piece.item.x = lineX_ + gap;
        lineX_ = piece.item.x + piece.item.w;
        line_.push_back(std::move(piece));
        lastMargin_ = 0;
    }

    void placeItem(Item it, float spaceWidth) {
        Piece p;
        p.item = std::move(it);
        place(std::move(p), spaceWidth);
    }

    void textRun(const std::string& str, const Style& s, const Ctx& ctx) {
        if (s.pre) { preRun(str, s, ctx); return; }
        float space = fm_.width(" ", s.size, s.bold, s.mono);
        size_t i = 0, n = str.size();
        while (i < n && !full()) {
            size_t a = str.find_first_not_of(" \t\r\n\f", i);
            if (a == std::string::npos) { pendingSpace_ = true; return; }
            if (a > i) pendingSpace_ = true;
            size_t b = str.find_first_of(" \t\r\n\f", a);
            if (b == std::string::npos) b = n;
            word(transformed(str.substr(a, b - a), s.transform), s, ctx, pendingSpace_, space);
            pendingSpace_ = false;
            i = b;
        }
    }

    void word(const std::string& w, const Style& s, const Ctx& ctx, bool spaceBefore, float space) {
        Item it = textItem(w, s, ctx);
        it.spaceBefore = spaceBefore;
        it.w = fm_.width(w, s.size, s.bold, s.mono);
        float avail = right_ - left_;
        if (it.w <= avail) { placeItem(std::move(it), space); return; }
        // Mot plus large que la ligne (URL…) : on le coupe.
        size_t i = 0;
        bool first = true;
        while (i < w.size() && !full()) {
            std::string part;
            float pw = 0;
            while (i < w.size()) {
                size_t j = i;
                text::nextCodepoint(w, j);
                std::string ch = w.substr(i, j - i);
                float cw = fm_.width(ch, s.size, s.bold, s.mono);
                if (!part.empty() && pw + cw > avail) break;
                part += ch;
                pw += cw;
                i = j;
            }
            Item p = textItem(part, s, ctx);
            p.spaceBefore = first && spaceBefore;
            p.w = pw;
            first = false;
            placeItem(std::move(p), space);
        }
    }

    void preLine(std::string rest, const Style& s, const Ctx& ctx) {
        while (!rest.empty() && !full()) {
            if (line_.empty()) startLine(20);
            float avail = right_ - lineX_, used = 0;
            size_t fit = 0, space = 0;  // octets qui tiennent, et dernière coupure propre
            while (fit < rest.size()) {
                size_t j = fit;
                text::nextCodepoint(rest, j);
                float cw = fm_.width(rest.substr(fit, j - fit), s.size, s.bold, s.mono);
                if (used + cw > avail) break;
                used += cw;
                if (rest[fit] == ' ') space = j;
                fit = j;
            }
            if (fit < rest.size()) {
                if (space > fit / 2) fit = space;
                else if (!line_.empty() && used < avail / 2) { flush(); continue; }
                if (!fit) text::nextCodepoint(rest, fit);  // cadre minuscule : au moins un caractère
            }
            Piece p;
            p.item = textItem(rest.substr(0, fit), s, ctx);
            p.item.w = fm_.width(p.item.text, s.size, s.bold, s.mono);
            p.item.x = lineX_;
            lineX_ += p.item.w;
            line_.push_back(std::move(p));
            lastMargin_ = 0;
            rest.erase(0, fit);
            if (!rest.empty()) flush();
        }
    }

    // Texte préformaté : les lignes et les espaces sont gardés, et une ligne trop longue
    // revient à la ligne pour rester dans son cadre.
    void preRun(const std::string& str, const Style& s, const Ctx& ctx) {
        size_t i = 0;
        while (i <= str.size() && !full()) {
            size_t e = str.find('\n', i);
            bool last = e == std::string::npos;
            std::string l = str.substr(i, last ? std::string::npos : e - i);
            std::string exp;
            for (char c : l) {
                if (c == '\t') exp += "    ";
                else if (c != '\r') exp += c;
            }
            if (exp.size() > 600) exp.resize(600);
            preLine(exp, s, ctx);
            if (last) break;
            if (line_.empty()) { if (i > 0) y_ += lineHeight(s); }
            else flush();
            i = e + 1;
        }
    }

    void flush() {
        pendingSpace_ = false;
        pendingGap_ = 0;
        if (line_.empty()) { lineX_ = left_; return; }
        float h = 0;
        for (const Piece& p : line_) h = std::max(h, p.item.h);
        float shift = 0;
        float free = lineEnd_ - lineX_;
        if (free > 0 && align_ == Align::Center) shift = free / 2;
        if (free > 0 && align_ == Align::Right) shift = free;
        for (Piece& p : line_) {
            float x = p.item.x + shift, y = y_ + h - p.item.h;
            if (p.box.empty()) {
                p.item.x = x;
                p.item.y = y;
                d_.contentWidth = std::max(d_.contentWidth, x + p.item.w + 4);
                d_.items.push_back(std::move(p.item));
            } else {
                float dy = y - p.item.y;
                for (Item& it : p.box) {
                    it.x += x;
                    it.y += dy;
                    d_.items.push_back(std::move(it));
                }
            }
        }
        line_.clear();
        y_ += h;
        lineX_ = left_;
    }

    void image(const Node& n, const Style& s, const Ctx& ctx) {
        std::string alt = n.get("alt");
        auto found = d_.imageIndex.find(&n);
        const Image* img = nullptr;
        if (found != d_.imageIndex.end()) img = d_.images[found->second].image.get();
        if (!img || !opt_.showImages) {
            // Image absente : on montre son texte de remplacement.
            // Dans une case trop étroite (logo), mieux vaut rien qu'une lettre par ligne.
            // alt="" : image décorative, à ne pas signaler.
                std::string label = !alt.empty() ? "[" + alt + "]" : ctx.link >= 0 && !n.attr("alt") ? "[image]" : "";
            if (!label.empty() && textWidths(label, s).min <= right_ - left_) textRun(label, s, ctx);
            return;
        }
        float max = right_ - left_;
        float aw = atof(n.get("width").c_str()), ah = atof(n.get("height").c_str());
        if (n.get("width").find('%') != std::string::npos) aw = 0;
        if (s.width.set()) aw = s.width.resolve(max), ah = 0;
        float w = aw > 0 ? aw : img->naturalW;
        float h = ah > 0 ? ah : img->naturalH * (w / std::max(1, img->naturalW));
        if (aw <= 0 && ah > 0) w = img->naturalW * (ah / std::max(1, img->naturalH));
        if (s.maxWidth.set() && s.maxWidth.unit == Len::Px) max = std::min(max, s.maxWidth.v);
        if (w > max) { h *= max / w; w = max; }
        if (w < 2 || h < 2) return;
        Item it;
        it.node = cur_;
        it.type = ItemType::Image;
        it.ref = found->second;
        it.link = ctx.link;
        it.w = std::floor(w);
        it.h = std::floor(h);
        it.spaceBefore = pendingSpace_;
        pendingSpace_ = false;
        bool isBlock = s.display == Display::Block;
        if (isBlock) flush();
        Align saved = align_;
        if (isBlock && s.margin[kSideLeft].unit == Len::Auto) align_ = Align::Center;
        placeItem(std::move(it), fm_.width(" ", s.size, false, false));
        if (isBlock) flush();
        align_ = saved;
    }

    // Trace un <svg> (ou reprend le tracé précédent).
    std::shared_ptr<Image> trace(const Node& n, const Style& s, int w, int h) {
        const size_t kBudget = 5 * 1024 * 1024;
        SvgSource src = svgSource(n, *d_.dom, d_.css, s, w, h, opt_.authorStyles);
        std::string key = src.shapes;
        for (const ImageLabel& l : src.labels)
            key += l.text + std::to_string(int(l.x)) + ',' + std::to_string(int(l.y)) + ',' + std::to_string(l.color);
        size_t hash = std::hash<std::string>()(key);
        drawn_.insert(&n);
        auto found = d_.drawings.find(&n);
        if (found != d_.drawings.end() && found->second.first == hash) return found->second.second;
        auto pow2 = [](int v) { int p = 8; while (p < v) p *= 2; return size_t(p); };
        auto cost = [&](const Image& i) { return pow2(i.w) * pow2(i.h) * 4; };
        if (found != d_.drawings.end()) {
            if (found->second.second) d_.drawingBytes -= cost(*found->second.second);
            d_.drawings.erase(found);
        }
        // Les pages redessinent leurs graphiques en remplaçant les éléments : les anciens
        // tracés rendent leur place.
        if (d_.drawingBytes + pow2(w) * pow2(h) * 4 > kBudget) forgetDrawings();
        if (d_.drawingBytes + pow2(w) * pow2(h) * 4 > kBudget) {
            logLine("dessin ignore, memoire des dessins pleine : " + std::to_string(w) + "x" + std::to_string(h));
            return nullptr;
        }
        std::shared_ptr<Image> img = svgRender(std::move(src), w, h);
        if (!img) logLine("dessin impossible : " + std::to_string(w) + "x" + std::to_string(h));
        if (img) d_.drawingBytes += cost(*img);
        d_.drawings[&n] = {hash, img};
        return img;
    }

    static size_t textureBytes(const Image& img) {
        size_t w = 8, h = 8;
        while (w < size_t(img.w)) w *= 2;
        while (h < size_t(img.h)) h *= 2;
        return w * h * 4;
    }

    // Libère les dessins que la mise en forme en cours n'a pas (encore) repris.
    void forgetDrawings() {
        for (auto it = d_.drawings.begin(); it != d_.drawings.end();) {
            if (drawn_.count(it->first)) { ++it; continue; }
            if (it->second.second) d_.drawingBytes -= textureBytes(*it->second.second);
            it = d_.drawings.erase(it);
        }
    }

    void drawing(const Node& n, const Style& s, const Ctx& ctx) {
        SvgSize size = svgSize(n, s, right_ - left_);
        if (!opt_.showImages || size.w < 4 || size.h < 4) return;
        // Les grands décors placés derrière le texte le repousseraient.
        if (s.absolute && size.w > 200 && n.get("aria-hidden") == "true") return;
        Item it;
        it.node = cur_;
        it.type = ItemType::Image;
        it.drawing = trace(n, s, int(size.w), int(size.h));
        if (!it.drawing) return;
        it.link = ctx.link;
        it.w = size.w;
        it.h = size.h;
        it.spaceBefore = pendingSpace_;
        pendingSpace_ = false;
        bool isBlock = s.display == Display::Block;
        if (isBlock) flush();
        Align saved = align_;
        if (isBlock && s.margin[kSideLeft].unit == Len::Auto) align_ = Align::Center;
        placeItem(std::move(it), fm_.width(" ", s.size, false, false));
        if (isBlock) flush();
        align_ = saved;
    }

    float controlWidth(const Control& c, float size) const {
        switch (c.type) {
        case ControlType::Hidden:
        case ControlType::Button: return 0;
        case ControlType::Checkbox:
        case ControlType::Radio: return std::ceil(size * 1.25f);
        case ControlType::Submit: return fm_.width(c.label, size, false, false) + 14;
        case ControlType::TextArea: return 392;
        case ControlType::Select: return 130;
        default: return 190;
        }
    }

    // Numéro du champ de formulaire, ou -1. Avec JavaScript, un simple bouton se met
    // en forme comme n'importe quel élément : son contenu s'affiche et reste cliquable.
    int controlOf(const Node& n) const {
        auto it = d_.controlIndex.find(&n);
        if (it == d_.controlIndex.end()) return -1;
        if (d_.script && n.tag == "button" && d_.controls[it->second].type == ControlType::Button) return -1;
        return it->second;
    }

    void control(int index, const Style& s, const Ctx& ctx) {
        const Control& c = d_.controls[index];
        // Sans JavaScript, un simple bouton ne fait rien : on ne l'affiche pas.
        if (c.type == ControlType::Hidden || c.type == ControlType::Button) return;
        float avail = right_ - left_;
        Item it;
        it.node = cur_;
        it.type = ItemType::Control;
        it.ref = index;
        it.link = ctx.link;
        it.size = s.size;
        it.h = std::ceil(s.size * 1.25f) + 4;
        if (c.type == ControlType::Checkbox || c.type == ControlType::Radio) it.h = std::ceil(s.size * 1.25f);
        if (c.type == ControlType::TextArea) it.h = std::ceil(s.size * 1.25f) * 3;
        it.w = controlWidth(c, s.size);
        if (s.width.set() && c.type != ControlType::Checkbox && c.type != ControlType::Radio)
            it.w = std::max(it.w * 0.5f, s.width.resolve(avail));
        it.w = std::min(it.w, avail);
        it.spaceBefore = pendingSpace_;
        pendingSpace_ = false;
        bool isBlock = s.display == Display::Block;
        if (isBlock) flush();
        placeItem(std::move(it), fm_.width(" ", s.size, false, false));
        if (isBlock) flush();
    }

    // --- Flex et grille --------------------------------------------------

    struct Child { const Node* node; const Style* style; Widths w; float basis = 0, width = 0, margins = 0; };

    void children(const Node& n, const Style& s, const Ctx& ctx, std::vector<Child>& out) {
        for (const auto& c : n.children) {
            if (c->isText()) {
                if (!isSpaceOnly(c->text)) out.push_back({c.get(), nullptr, {}});
                continue;
            }
            const Style& cs = styleOf(*c, s);
            if (cs.display == Display::None) continue;
            int ctl = controlOf(*c);
            if (ctl >= 0) {
                ControlType t = d_.controls[ctl].type;
                if (t == ControlType::Hidden || t == ControlType::Button) continue;
            }
            out.push_back({c.get(), &cs, {}});
        }
        (void)ctx;
    }

    // Un élément flex : boîte de largeur imposée, ou contenu en ligne.
    void flexItem(const Child& c, const Style& s, const Ctx& ctx, float x, float outer) {
        float saveL = left_, saveR = right_;
        lastMargin_ = 0;
        const Node& n = *c.node;
        bool plain = n.isText() || n.tag == "img" || n.tag == "svg" || n.tag == "br" || controlOf(n) >= 0;
        if (plain) {
            left_ = x;
            right_ = x + std::max(outer, 8.0f);
            lineX_ = left_;
            node(n, s, ctx);
            flush();
        } else {
            Ctx cc = ctx;
            if (n.tag == "a" && n.attr("href")) {
                std::string u = url::resolve(d_.url, n.get("href"));
                if (url::isLoadable(u)) { cc.link = d_.links.size(); d_.links.push_back(u); }
            }
            if (const std::string* id = n.attr("id")) d_.anchors.emplace(*id, y_);
            if (c.style->background & 0xff) cc.bg = blend(c.style->background, cc.bg);
            Box b = boxOf(*c.style, outer);
            block(n, *c.style, cc, x, outer, std::max(8.0f, outer - b.m[kSideLeft] - b.m[kSideRight]));
        }
        left_ = saveL;
        right_ = saveR;
        lineX_ = left_;
    }

    void flex(const Node& n, const Style& s, const Ctx& ctx) {
        float avail = right_ - left_;
        std::vector<Child> items;
        children(n, s, ctx, items);
        if (items.empty()) return;
        if (s.reverse) std::reverse(items.begin(), items.end());
        if (s.column) {
            bool first = true;
            for (const Child& c : items) {
                if (!first) y_ += s.rowGap;
                first = false;
                float w = -1;
                if (s.items != ItemsAlign::Stretch && c.style && isBox(*c.style)) w = fitWidth(*c.node, *c.style, avail);
                float x = left_;
                if (w >= 0 && s.items == ItemsAlign::Center) x += (avail - w) / 2;
                if (w >= 0 && s.items == ItemsAlign::End) x += avail - w;
                flexItem(c, s, ctx, x, w >= 0 ? w : avail);
            }
            return;
        }
        for (Child& c : items) {
            const Style& cs = c.style ? *c.style : s;
            c.w = c.style ? intrinsic(*c.node, cs) : textWidths(c.node->text, s);
            Box b = boxOf(cs, avail);
            c.margins = c.style ? b.m[kSideLeft] + b.m[kSideRight] : 0;
            float basis = c.w.max;
            const Len& l = c.style && c.style->basis.set() ? c.style->basis : cs.width;
            if (c.style && l.set() && !(l.unit == Len::Pct && l.v == 0))
                basis = l.resolve(avail) + c.margins + (cs.borderBox || l.unit == Len::Pct ? 0 : b.frame());
            else if (c.style && c.style->basis.unit == Len::Pct && c.style->grow > 0) basis = c.w.min;
            c.basis = std::min(avail, std::max(basis, std::min(c.w.min, avail)));
        }
        // Lignes : un site prévu pour un grand écran passe à la ligne au besoin.
        float sumMin = 0;
        for (const Child& c : items) sumMin += std::min(c.w.min, avail);
        sumMin += s.colGap * (items.size() - 1);
        bool wrap = s.wrap || sumMin > avail;
        size_t i = 0;
        bool firstRow = true;
        while (i < items.size() && !full()) {
            size_t j = i;
            float used = 0;
            while (j < items.size()) {
                float add = items[j].basis + (j > i ? s.colGap : 0);
                if (wrap && j > i && used + add > avail + 0.5f) break;
                used += add;
                j++;
            }
            if (!firstRow) y_ += s.rowGap;
            firstRow = false;
            flexRow(items, i, j, used, s, ctx, avail);
            i = j;
        }
    }

    void flexRow(std::vector<Child>& items, size_t i, size_t j, float used, const Style& s, const Ctx& ctx,
                 float avail) {
        float free = avail - used, grow = 0, shrinkable = 0;
        for (size_t k = i; k < j; k++) {
            items[k].width = items[k].basis;
            if (items[k].style) grow += items[k].style->grow;
            shrinkable += std::max(0.0f, items[k].basis - items[k].w.min);
        }
        float offset = 0, between = s.colGap;
        if (free > 0 && grow > 0) {
            for (size_t k = i; k < j; k++)
                if (items[k].style) items[k].width += free * items[k].style->grow / grow;
        } else if (free > 0) {
            size_t count = j - i;
            // Une marge automatique pousse les éléments qui la suivent au bout.
            size_t pushed = j;
            for (size_t k = i; k < j && pushed == j; k++)
                if (items[k].style && items[k].style->margin[kSideLeft].unit == Len::Auto) pushed = k;
            if (pushed == j) {
                if (s.justify == Justify::Center) offset = free / 2;
                else if (s.justify == Justify::End) offset = free;
                else if (s.justify == Justify::Between && count > 1) between += free / (count - 1);
                else if (s.justify == Justify::Around) { between += free / count; offset = free / count / 2; }
            }
        } else if (free < 0 && shrinkable > 0) {
            for (size_t k = i; k < j; k++)
                items[k].width += free * std::max(0.0f, items[k].basis - items[k].w.min) / shrinkable;
        }
        float top = y_, bottom = y_, x = left_ + offset;
        struct Range { size_t from, to; float height; Frame frame; };
        std::vector<Range> ranges;
        for (size_t k = i; k < j; k++) {
            const Child& c = items[k];
            if (free > 0 && grow == 0 && c.style && c.style->margin[kSideLeft].unit == Len::Auto) x += free, free = 0;
            float w = std::max(8.0f, std::min(c.width, left_ + avail - x));
            y_ = top;
            size_t from = d_.items.size();
            frame_ = Frame();
            flexItem(c, s, ctx, x, w);
            bool box = c.style && !c.node->isText() && c.node->tag != "img" && c.node->tag != "svg" && controlOf(*c.node) < 0;
            ranges.push_back({from, d_.items.size(), y_ - top, box ? frame_ : Frame()});
            bottom = std::max(bottom, y_);
            x += w + between;
        }
        float rowHeight = bottom - top;
        for (const Range& r : ranges) {
            float dy = s.items == ItemsAlign::Center ? (rowHeight - r.height) / 2
                     : s.items == ItemsAlign::End ? rowHeight - r.height : 0;
            if (dy > 0) for (size_t k = r.from; k < r.to; k++) d_.items[k].y += std::floor(dy);
            // Les cartes d'une même rangée ont la même hauteur.
            float grow = rowHeight - r.height;
            if (s.items != ItemsAlign::Stretch || grow <= 0) continue;
            if (r.frame.bg >= 0) d_.items[r.frame.bg].h += grow;
            if (r.frame.left >= 0) d_.items[r.frame.left].h += grow;
            if (r.frame.right >= 0) d_.items[r.frame.right].h += grow;
            if (r.frame.bottom >= 0) d_.items[r.frame.bottom].y += grow;
        }
        y_ = bottom;
        lastMargin_ = 0;
    }

    void grid(const Node& n, const Style& s, const Ctx& ctx) {
        float avail = right_ - left_;
        std::vector<Child> items;
        children(n, s, ctx, items);
        int cols = s.columns;
        if (s.columnMin > 0) cols = int((avail + s.colGap) / (s.columnMin + s.colGap));
        cols = std::max(1, std::min(cols, 8));
        // Grille de mise en page (12 colonnes…) : un élément devenu trop étroit
        // prend toute la largeur, comme sur un téléphone.
        bool spans = false;
        for (const Child& c : items) if (c.style && c.style->span != 1) spans = true;
        if (spans) { spannedGrid(items, std::max(1, std::min(s.columns, 24)), s, ctx, avail); return; }
        // Des colonnes trop étroites pour leur contenu sont réduites en nombre.
        float widest = 0;
        for (Child& c : items) {
            c.w = c.style ? intrinsic(*c.node, *c.style) : textWidths(c.node->text, s);
            widest = std::max(widest, c.w.min);
        }
        while (cols > 1 && (avail - s.colGap * (cols - 1)) / cols < std::min(widest, avail)) cols--;
        float w = (avail - s.colGap * (cols - 1)) / cols;
        float rowTop = y_, rowBottom = y_;
        for (size_t i = 0; i < items.size() && !full(); i++) {
            int col = i % cols;
            if (col == 0 && i) { rowTop = rowBottom + s.rowGap; rowBottom = rowTop; }
            y_ = rowTop;
            flexItem(items[i], s, ctx, left_ + col * (w + s.colGap), w);
            rowBottom = std::max(rowBottom, y_);
        }
        y_ = rowBottom;
        lastMargin_ = 0;
    }

    void spannedGrid(std::vector<Child>& items, int cols, const Style& s, const Ctx& ctx, float avail) {
        float gap = std::min(s.colGap, avail / (cols * 2));
        float unit = (avail - gap * (cols - 1)) / cols;
        float rowTop = y_, rowBottom = y_;
        int col = 0;
        for (const Child& c : items) {
            if (full()) break;
            int span = c.style ? c.style->span : 1;
            if (span < 0 || span > cols) span = cols;
            float w = unit * span + gap * (span - 1);
            float min = c.style ? intrinsic(*c.node, *c.style).min : textWidths(c.node->text, s).min;
            if (w < std::min(170.0f, avail) || min > w) { span = cols; w = avail; }
            if (col + span > cols) col = 0;
            if (col == 0) { rowTop = rowBottom + (rowBottom > y_ || y_ > rowTop ? s.rowGap : 0); rowBottom = rowTop; }
            y_ = rowTop;
            flexItem(c, s, ctx, left_ + col * (unit + gap), w);
            rowBottom = std::max(rowBottom, y_);
            col = (col + span) % cols;
        }
        y_ = rowBottom;
        lastMargin_ = 0;
    }

    // --- Largeurs naturelles --------------------------------------------

    Widths textWidths(const std::string& str, const Style& s) const {
        Widths w;
        float space = fm_.width(" ", s.size, s.bold, s.mono);
        size_t i = 0;
        while (i < str.size() && w.max < 2000) {
            size_t a = str.find_first_not_of(" \t\r\n\f", i);
            if (a == std::string::npos) break;
            size_t b = str.find_first_of(" \t\r\n\f", a);
            if (b == std::string::npos) b = str.size();
            float x = fm_.width(transformed(str.substr(a, b - a), s.transform), s.size, s.bold, s.mono);
            w.min = std::max(w.min, std::min(x, 160.0f));
            w.max += x + (w.max > 0 ? space : 0);
            i = b;
        }
        return w;
    }

    // Largeur minimale (mot le plus long) et idéale (tout sur une ligne),
    // marges comprises. Mémorisée : chaque nœud n'est mesuré qu'une fois.
    Widths intrinsic(const Node& n, const Style& s) {
        auto found = intrinsic_.find(&n);
        if (found != intrinsic_.end()) return found->second;
        Widths w;
        int ctl = controlOf(n);
        if (ctl >= 0) {
            w.max = std::min(controlWidth(d_.controls[ctl], s.size), 190.0f);
            w.min = std::min(w.max, 60.0f);
        } else if (n.tag == "svg") {
            SvgSize size = svgSize(n, s, opt_.width);
            w.max = size.w;
            w.min = std::min(size.w, 48.0f);
        } else if (n.tag == "img") {
            auto it = d_.imageIndex.find(&n);
            float x = atof(n.get("width").c_str());
            if (s.width.unit == Len::Px) x = s.width.v;
            if (x <= 0 && it != d_.imageIndex.end() && d_.images[it->second].image)
                x = d_.images[it->second].image->naturalW;
            if (x <= 0) x = textWidths(n.get("alt"), s).max;
            w.max = std::min(x, 392.0f);
            w.min = std::min(w.max, 80.0f);
        } else {
            float line = 0;
            bool row = s.display == Display::Row || (s.layout == Layout::Flex && !s.column);
            int count = 0;
            for (const auto& c : n.children) {
                Widths cw;
                bool isBlock = false;
                if (c->isText()) {
                    if (isSpaceOnly(c->text)) { if (line > 0 && !row) line += s.size * 0.3f; continue; }
                    cw = textWidths(c->text, s);
                } else {
                    const Style& cs = styleOf(*c, s);
                    if (cs.display == Display::None) continue;
                    if (c->tag == "br") { line = 0; continue; }
                    cw = intrinsic(*c, cs);
                    isBlock = !cs.floating &&
                              (cs.display == Display::Block || cs.display == Display::ListItem ||
                               cs.display == Display::Table || cs.display == Display::Row);
                }
                if (row) {
                    line += cw.max + (count++ ? s.colGap : 0);
                    w.min = s.wrap || s.display == Display::Row ? std::max(w.min, cw.min) : w.min + cw.min;
                    w.max = std::max(w.max, line);
                } else {
                    w.min = std::max(w.min, cw.min);
                    if (isBlock) { w.max = std::max(w.max, cw.max); line = 0; }
                    else { line += cw.max; w.max = std::max(w.max, line); }
                }
            }
        }
        if (s.display != Display::Inline) {
            Box b = boxOf(s, 392);
            if (s.width.unit == Len::Px && n.tag != "img" && n.tag != "svg") w.min = w.max = s.width.v;
            float frame = b.left() + b.right();
            w.min += frame;
            w.max += frame;
        } else {
            w.min += boxOf(s, 392).left() + boxOf(s, 392).right();
            w.max += boxOf(s, 392).left() + boxOf(s, 392).right();
        }
        w.max = std::min(w.max, 2000.0f);
        w.min = std::min(w.min, w.max);
        intrinsic_[&n] = w;
        return w;
    }

    // --- Tableaux -------------------------------------------------------

    struct CellInfo { const Node* node; int span; };

    void rows(const Node& n, std::vector<const Node*>& out) {
        for (const auto& c : n.children) {
            if (c->tag == "tr") out.push_back(c.get());
            else if (c->tag == "tbody" || c->tag == "thead" || c->tag == "tfoot") rows(*c, out);
        }
    }

    void table(const Node& n, const Style& s, const Ctx& ctx) {
        for (const auto& c : n.children) if (c->tag == "caption") node(*c, s, ctx);
        std::vector<const Node*> trs;
        rows(n, trs);
        std::vector<std::vector<CellInfo>> grid;
        size_t cols = 0;
        for (const Node* tr : trs) {
            std::vector<CellInfo> r;
            size_t used = 0;
            for (const auto& c : tr->children) {
                if (c->tag != "td" && c->tag != "th") continue;
                int span = std::max(1, std::min(20, atoi(c->get("colspan").c_str())));
                r.push_back({c.get(), span});
                used += span;
            }
            cols = std::max(cols, used);
            grid.push_back(std::move(r));
        }
        float avail = right_ - left_;
        std::vector<float> minW(std::min<size_t>(cols, 24), 8), maxW(minW.size(), 8);
        for (size_t r = 0; r < grid.size(); r++) {
            const Style& rs = styleOf(*trs[r], s);
            size_t col = 0;
            for (const CellInfo& c : grid[r]) {
                if (c.span == 1 && col < minW.size()) {
                    Widths w = intrinsic(*c.node, styleOf(*c.node, rs));
                    minW[col] = std::max(minW[col], std::min(w.min, 130.0f) + 8);
                    maxW[col] = std::max(maxW[col], std::min(w.max, 1000.0f) + 8);
                }
                col += c.span;
            }
        }
        float sumMin = 0, sumMax = 0;
        for (size_t i = 0; i < minW.size(); i++) { sumMin += minW[i]; sumMax += maxW[i]; }
        // Trop de colonnes pour l'écran : les cellules sont empilées.
        bool stack = minW.size() <= 1 || sumMin > avail || cols > 24;
        std::vector<float> width(minW.size(), 0);
        if (!stack) {
            for (size_t i = 0; i < width.size(); i++) {
                if (sumMax <= avail) width[i] = maxW[i];
                else width[i] = minW[i] + (avail - sumMin) * (maxW[i] - minW[i]) / std::max(1.0f, sumMax - sumMin);
            }
        }
        float oldLeft = left_, oldRight = right_;
        size_t r = 0;
        Ctx tableCtx = ctx;
        if (s.background & 0xff) tableCtx.bg = blend(s.background, tableCtx.bg);
        for (const Node* tr : trs) {
            const auto& cells = grid[r++];
            const Style& rs = styleOf(*tr, s);
            if (rs.display == Display::None || full()) continue;
            if (const std::string* id = tr->attr("id")) d_.anchors.emplace(*id, y_);
            float top = y_, bottom = y_, x = oldLeft;
            size_t rowBg = d_.items.size();
            if (rs.background & 0xff) rect(oldLeft, top, avail, 0, rs.background);
            Ctx rowCtx = tableCtx;
            if (rs.background & 0xff) rowCtx.bg = blend(rs.background, rowCtx.bg);
            size_t col = 0;
            for (const CellInfo& c : cells) {
                const Style& cs = styleOf(*c.node, rs);
                float w = 0;
                if (!stack) {
                    for (int k = 0; k < c.span && col + k < width.size(); k++) w += width[col + k];
                    col += c.span;
                }
                if (cs.display == Display::None) { x += w; continue; }
                Ctx cellCtx = rowCtx;
                if (cs.background & 0xff) cellCtx.bg = blend(cs.background, cellCtx.bg);
                float cx = stack ? oldLeft : x;
                float cw = stack ? avail : std::max(8.0f, std::min(w, oldRight - x));
                if (!stack) y_ = top;
                lastMargin_ = 0;
                // Deux pixels entre les colonnes sans remplissage propre.
                float gap = !stack && boxOf(cs, cw).right() < 4 ? 6 : 0;
                block(*c.node, cs, cellCtx, cx, cw, std::max(8.0f, cw - gap));
                bottom = std::max(bottom, y_);
                x += w;
            }
            y_ = stack ? y_ : bottom;
            if ((rs.background & 0xff) && rowBg < d_.items.size()) d_.items[rowBg].h = y_ - top;
            left_ = oldLeft;
            right_ = oldRight;
            lineX_ = left_;
        }
        lastMargin_ = 0;
    }

    Document& d_;
    const LayoutOptions& opt_;
    const FontMetrics& fm_;
    std::vector<Piece> line_;
    std::vector<Float> floats_;
    std::unordered_map<const Node*, Widths> intrinsic_;
    float left_ = 0, right_ = 0, y_ = 0, lineX_ = 0, lastMargin_ = 0;
    float lineStart_ = 0, lineEnd_ = 0, pendingGap_ = 0;
    Align align_ = Align::Left;
    Frame frame_;
    bool pendingSpace_ = false;
};
}

const Node* Document::pick(const Item& item, float x, float y) const {
    if (!item.drawing || !item.node || !dom || item.node->tag != "svg" || item.w <= 0 || item.h <= 0) return item.node;
    auto style = styleCache.find(item.node);
    if (style == styleCache.end()) return item.node;
    float w = item.drawing->w, h = item.drawing->h;
    const Node* shape = svgPick(*item.node, *dom, css, style->second, w, h, true, (x - item.x) * w / item.w,
                                (y - item.y) * h / item.h);
    return shape ? shape : item.node;
}

void Document::layout(const LayoutOptions& opt, const FontMetrics& fm) {
    laidOut_ = opt;
    metrics_ = &fm;
    Layouter(*this, opt, fm).run();
}

bool Document::redraw(const Node& svg) {
    return metrics_ && Layouter(*this, laidOut_, *metrics_).redraw(svg);
}
