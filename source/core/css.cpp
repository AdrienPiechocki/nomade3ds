#include "css.hpp"
#include "text.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_set>

bool parseColor(const std::string& v, Color& out);

namespace {

bool hasSelect(const Node& n, int depth = 0) {
    if (n.tag == "select") return true;
    if (depth < 2)
        for (const auto& c : n.children)
            if (hasSelect(*c, depth + 1)) return true;
    return false;
}

// Boîte qui enveloppe une roulette (role="listbox"), à côté d'un <select>.
bool isPicker(const Node& n) {
    if (n.isText() || !n.parent) return false;
    bool list = false;
    for (const auto& c : n.children)
        if (const std::string* role = c->attr("role")) list = list || *role == "listbox";
    if (!list) return false;
    for (const auto& k : n.parent->children)
        if (k.get() != &n && hasSelect(*k)) return true;
    return false;
}
const size_t kMaxRules = 12000;

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    int paren = 0;
    char quote = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '(') paren++;
        else if (c == ')') paren--;
        else if (c == sep && paren <= 0) { out.push_back(s.substr(start, i - start)); start = i + 1; }
    }
    out.push_back(s.substr(start));
    return out;
}

using Decls = std::vector<std::pair<std::string, std::string>>;

Decls parseDecls(const std::string& body) {
    static const std::unordered_set<std::string> known = {
        "display", "color", "background", "background-color", "font", "font-weight", "font-style", "font-size",
        "font-family", "line-height", "text-align", "text-decoration", "text-transform", "font-variant", "font-variant-caps", "white-space",
        "visibility", "opacity", "list-style", "list-style-type", "position", "left", "height", "max-height",
        "width", "max-width", "min-width", "overflow", "box-sizing", "float", "clear",
        "margin", "margin-top", "margin-right", "margin-bottom", "margin-left", "margin-inline", "margin-block",
        "padding", "padding-top", "padding-right", "padding-bottom", "padding-left", "padding-inline",
        "padding-block", "border", "border-top", "border-right", "border-bottom", "border-left",
        "border-width", "border-style", "border-color", "border-top-width", "border-bottom-width",
        "border-left-width", "border-right-width", "border-top-color", "border-bottom-color",
        "border-left-color", "border-right-color", "flex", "flex-direction", "flex-wrap", "flex-flow",
        "flex-grow", "flex-basis", "justify-content", "align-items", "gap", "row-gap", "column-gap",
        "grid-gap", "grid-template-columns", "grid-column", "grid-column-end",
        // Dessins SVG
        "fill", "stroke", "stroke-width", "fill-opacity", "stroke-opacity", "stroke-dasharray", "stroke-linecap",
        "stroke-linejoin", "fill-rule", "text-anchor", "vector-effect", "stop-color", "stop-opacity"};
    Decls out;
    for (const std::string& d : split(body, ';')) {
        size_t c = d.find(':');
        if (c == std::string::npos) continue;
        std::string name = text::lower(text::trim(d.substr(0, c)));
        bool variable = name.size() > 2 && name[0] == '-' && name[1] == '-';
        if (!variable && !known.count(name)) continue;
        std::string value = text::lower(text::trim(d.substr(c + 1)));
        if (value.size() > 300) continue;
        size_t imp = value.find("!important");
        if (imp != std::string::npos) {
            value = text::trim(value.substr(0, imp));
            name.insert(0, "!");  // appliquée après les déclarations ordinaires
        }
        out.emplace_back(name, value);
    }
    return out;
}

bool nameChar(char c) { return isalnum((unsigned char)c) || c == '-' || c == '_' || (unsigned char)c >= 128; }

// Renvoie faux pour les sélecteurs non pris en charge (pseudo-classes, frères).
bool parseSelector(const std::string& sel, Rule& rule) {
    size_t i = 0, n = sel.size();
    bool child = false;
    while (i < n) {
        if (isspace((unsigned char)sel[i])) { i++; continue; }
        if (sel[i] == '>') { child = true; i++; continue; }
        Compound c;
        c.child = child;
        child = false;
        bool any = false;
        while (i < n && !isspace((unsigned char)sel[i]) && sel[i] != '>') {
            char kind = sel[i];
            if (kind == '*') { i++; any = true; continue; }
            if (kind == '[') {
                AttrTest a;
                size_t j = i + 1;
                auto blank = [&] { while (j < n && isspace((unsigned char)sel[j])) j++; };
                blank();
                while (j < n && nameChar(sel[j])) a.name += sel[j++];
                blank();
                if (j < n && sel[j] != ']') {
                    if (sel[j] != '=') a.op = sel[j++];
                    if (j >= n || sel[j] != '=') return false;
                    if (!a.op) a.op = '=';
                    j++;
                    blank();
                    char quote = j < n && (sel[j] == '"' || sel[j] == '\'') ? sel[j++] : 0;
                    while (j < n && (quote ? sel[j] != quote : sel[j] != ']' && !isspace((unsigned char)sel[j]))) a.value += sel[j++];
                    if (quote) j++;
                    blank();
                    if (j < n && (sel[j] == 'i' || sel[j] == 's')) { j++; blank(); }
                }
                if (j >= n || sel[j] != ']' || a.name.empty()) return false;
                a.name = text::lower(a.name);
                c.attrs.push_back(std::move(a));
                rule.weight += 100;
                any = true;
                i = j + 1;
                continue;
            }
            if (kind == '.' || kind == '#') i++;
            else if (kind == '\\') kind = 'a';  // nom de balise échappé
            else if (kind == ':') {
                if (sel.compare(i, 5, ":root") == 0 && (i + 5 >= n || !nameChar(sel[i + 5]))) {
                    c.tag = "html"; rule.weight += 100; any = true; i += 5; continue;
                }
                if (sel.compare(i, 5, ":link") == 0 && (i + 5 >= n || !nameChar(sel[i + 5]))) { i += 5; continue; }
                return false;
            } else if (!nameChar(kind)) return false;
            size_t j = i;
            std::string name;
            while (j < n && (nameChar(sel[j]) || (sel[j] == '\\' && j + 1 < n))) {
                if (sel[j] == '\\') j++;
                name += sel[j++];
            }
            if (j == i) return false;
            if (kind == '.') { c.classes.push_back(name); rule.weight += 100; }
            else if (kind == '#') { c.id = name; rule.weight += 10000; }
            else { c.tag = text::lower(name); rule.weight += 1; }
            any = true;
            i = j;
        }
        if (!any) return false;
        rule.chain.push_back(std::move(c));
    }
    return !rule.chain.empty() && rule.chain.size() <= 6;
}

bool mediaApplies(const std::string& queryIn, int width) {
    for (const std::string& q : split(text::lower(queryIn), ',')) {
        if (q.find("print") != std::string::npos || q.find("speech") != std::string::npos) continue;
        if (q.find("prefers-") != std::string::npos || q.find("not ") != std::string::npos) continue;
        bool ok = true;
        for (size_t p = q.find("width"); p != std::string::npos; p = q.find("width", p + 5)) {
            // Forme « 620px <= width » : la borne précède.
            size_t l = p;
            while (l > 0 && q[l - 1] == ' ') l--;
            bool orEqual = l > 0 && q[l - 1] == '=';
            if (orEqual) l--;
            if (l > 0 && (q[l - 1] == '<' || q[l - 1] == '>')) {
                bool atLeast = q[l - 1] == '<';
                size_t start = q.rfind('(', l - 1);
                if (start != std::string::npos) {
                    char* end = nullptr;
                    float v = strtof(q.c_str() + start + 1, &end);
                    while (*end == ' ') end++;
                    if (*end == 'e' || *end == 'r') v *= 16;
                    if (atLeast ? (width < v || (!orEqual && width == v)) : (width > v || (!orEqual && width == v)))
                        ok = false;
                }
            }
            size_t o = q.find_first_not_of(' ', p + 5);
            if (o == std::string::npos || (q[o] != '<' && q[o] != '>')) continue;
            bool atLeast = q[o] == '>';
            const char* num = q.c_str() + o + 1;
            bool strict = *num != '=';
            if (!strict) num++;
            char* end = nullptr;
            float v = strtof(num, &end);
            while (*end == ' ') end++;
            if (*end == 'e' || *end == 'r') v *= 16;
            if (atLeast ? (width < v || (strict && width == v)) : (width > v || (strict && width == v))) ok = false;
        }
        for (const char* feature : {"min-width", "max-width"}) {
            size_t p = q.find(feature);
            if (p == std::string::npos) continue;
            size_t c = q.find(':', p);
            if (c == std::string::npos) continue;
            float v = strtof(q.c_str() + c + 1, nullptr);
            if (q.find("em", c) != std::string::npos) v *= 16;
            if (feature[1] == 'i' ? width < v : width > v) ok = false;
        }
        if (ok) return true;
    }
    return false;
}

bool hasClass(const std::string& list, const std::string& cls) {
    size_t p = 0;
    while ((p = list.find(cls, p)) != std::string::npos) {
        bool a = p == 0 || isspace((unsigned char)list[p - 1]);
        size_t e = p + cls.size();
        bool b = e == list.size() || isspace((unsigned char)list[e]);
        if (a && b) return true;
        p = e;
    }
    return false;
}

bool matchCompound(const Compound& c, const Node& n) {
    if (!c.tag.empty() && c.tag != n.tag) return false;
    if (!c.id.empty()) { const std::string* id = n.attr("id"); if (!id || *id != c.id) return false; }
    if (!c.classes.empty()) {
        const std::string* cl = n.attr("class");
        if (!cl) return false;
        for (const auto& k : c.classes) if (!hasClass(*cl, k)) return false;
    }
    for (const AttrTest& a : c.attrs) {
        const std::string* v = n.attr(a.name.c_str());
        if (!v) return false;
        size_t len = a.value.size();
        bool ok = !a.op ? true
                : a.op == '=' ? *v == a.value
                : a.op == '~' ? hasClass(*v, a.value)
                : a.op == '|' ? *v == a.value || v->compare(0, len + 1, a.value + "-") == 0
                : !len ? false
                : a.op == '^' ? v->compare(0, len, a.value) == 0
                : a.op == '$' ? v->size() >= len && v->compare(v->size() - len, len, a.value) == 0
                : a.op == '*' && v->find(a.value) != std::string::npos;
        if (!ok) return false;
    }
    return true;
}

// Découpe une valeur sur les espaces, sans couper les parenthèses.
std::vector<std::string> words(const std::string& v) {
    std::vector<std::string> out;
    for (const std::string& w : split(v, ' ')) if (!w.empty()) out.push_back(w);
    return out;
}

const std::string* lookup(const Vars* v, const std::string& name) {
    for (; v; v = v->parent.get()) {
        auto it = v->own.find(name);
        if (it != v->own.end()) return &it->second;
    }
    return nullptr;
}

// Remplace var(--x, repli). La profondeur et la taille sont bornées.
std::string substitute(const std::string& v, const Vars* vars, int depth) {
    size_t p = v.find("var(");
    if (p == std::string::npos) return v;
    if (depth > 8) return "";
    int level = 0;
    size_t i = p + 3;
    for (; i < v.size(); i++) {
        if (v[i] == '(') level++;
        else if (v[i] == ')' && --level == 0) break;
    }
    if (i >= v.size()) return "";
    std::string inner = v.substr(p + 4, i - p - 4);
    std::vector<std::string> parts = split(inner, ',');
    std::string name = text::trim(parts[0]), value;
    if (const std::string* found = lookup(vars, name)) value = substitute(*found, vars, depth + 1);
    else if (parts.size() > 1) value = substitute(text::trim(inner.substr(inner.find(',') + 1)), vars, depth + 1);
    std::string out = v.substr(0, p) + value + substitute(v.substr(i + 1), vars, depth + 1);
    return out.size() > 600 ? "" : out;
}

// Évalue une longueur, y compris calc(), min(), max() et clamp().
// Les pourcentages restent à part : on ne les mélange pas aux pixels.
struct Calc {
    const char* s;
    float em, base;
    bool ok = true;
    int depth = 0;
    struct Val { float v = 0; bool pct = false, number = false; };

    void space() { while (*s == ' ') s++; }
    Val expr() {
        Val a = term();
        for (;;) {
            space();
            if (*s != '+' && *s != '-') return a;
            char op = *s++;
            Val b = term();
            if (a.pct != b.pct && a.v != 0 && b.v != 0) ok = false;
            a.pct = a.v != 0 ? a.pct : b.pct;
            a.v = op == '+' ? a.v + b.v : a.v - b.v;
            a.number = a.number && b.number;
        }
    }
    Val term() {
        Val a = factor();
        for (;;) {
            space();
            if (*s != '*' && *s != '/') return a;
            char op = *s++;
            Val b = factor();
            if (op == '/') { if (b.v == 0) ok = false; else a.v /= b.v; }
            else a.v *= b.v;
            a.pct = a.pct || b.pct;
            a.number = a.number && b.number;
        }
    }
    Val factor() {
        space();
        Val r;
        if (++depth > 20) { ok = false; return r; }
        if (*s == '(') { s++; r = expr(); close(); }
        else if (isalpha((unsigned char)*s)) {
            std::string fn;
            while (isalpha((unsigned char)*s)) fn += *s++;
            if (*s != '(') { ok = false; return r; }
            s++;
            r = expr();
            std::vector<Val> args{r};
            space();
            while (*s == ',' && args.size() < 8) { s++; args.push_back(expr()); space(); }
            close();
            if (fn == "min") for (const Val& a : args) r.v = std::min(r.v, a.v);
            else if (fn == "max") for (const Val& a : args) r.v = std::max(r.v, a.v);
            else if (fn == "clamp" && args.size() == 3) {
                r = args[1];
                r.v = std::max(args[0].v, std::min(args[1].v, args[2].v));
            } else if (fn != "calc") ok = false;
        } else {
            char* end = nullptr;
            r.v = strtof(s, &end);
            if (end == s) { ok = false; return r; }
            s = end;
            std::string unit;
            while (isalpha((unsigned char)*s) || *s == '%') unit += *s++;
            float scale = base / 16.0f;
            if (unit.empty()) r.number = true;
            else if (unit == "%") r.pct = true;
            else if (unit == "em") r.v *= em;
            else if (unit == "rem") r.v *= base;
            else if (unit == "pt") r.v *= 1.333f * scale;
            else if (unit == "px") r.v *= scale;
            else if (unit == "ch" || unit == "ex") r.v *= em * 0.5f;
            else if (unit == "vw") r.v *= 4;
            else if (unit == "vh") r.v *= 2.4f;
            else ok = false;
        }
        depth--;
        return r;
    }
    void close() { space(); if (*s == ')') s++; else ok = false; }
};

Len length(const std::string& v, float em, float base) {
    Len l;
    if (v == "auto") { l.unit = Len::Auto; return l; }
    Calc c{v.c_str(), em, base};
    Calc::Val r = c.expr();
    c.space();
    if (!c.ok || *c.s || !std::isfinite(r.v)) return l;
    // Un nombre sans unité n'est une longueur que s'il vaut zéro (ou dans calc avec unités).
    if (r.number) r.v *= base / 16.0f;
    l.v = std::max(-4000.0f, std::min(4000.0f, r.v));
    l.unit = r.pct ? Len::Pct : Len::Px;
    return l;
}

// Valeurs 1 à 4 côtés : haut, droite, bas, gauche.
void sides(Len (&out)[4], const std::string& v, float em, float base) {
    std::vector<std::string> w = words(v);
    if (w.empty() || w.size() > 4) return;
    Len t = length(w[0], em, base);
    Len r = w.size() > 1 ? length(w[1], em, base) : t;
    out[kSideTop] = t;
    out[kSideRight] = r;
    out[kSideBottom] = w.size() > 2 ? length(w[2], em, base) : t;
    out[kSideLeft] = w.size() > 3 ? length(w[3], em, base) : r;
}

int sideIndex(const std::string& s) {
    return s == "top" ? kSideTop : s == "right" ? kSideRight : s == "bottom" ? kSideBottom : s == "left" ? kSideLeft : -1;
}

void borderShorthand(Style& s, int side, const std::string& v, float base) {
    float width = 1;
    Color color = 0;
    bool visible = false;
    for (const std::string& w : words(v)) {
        Color c;
        if (w == "solid" || w == "dashed" || w == "dotted" || w == "double" || w == "inset" || w == "outset" ||
            w == "groove" || w == "ridge") visible = true;
        else if (w == "thin") width = 1;
        else if (w == "medium") width = 2;
        else if (w == "thick") width = 3;
        else if (parseColor(w, c)) color = c;
        else if (w == "transparent") visible = false;
        else { Len l = length(w, s.size, base); if (l.unit == Len::Px) width = l.v > 0 ? std::max(1.0f, l.v) : 0; }
    }
    s.border[side] = visible ? std::min(width, 6.0f) : 0;
    s.borderColor[side] = color;
}

void borderProperty(Style& s, const std::string& name, const std::string& v, float base) {
    if (name == "border") { for (int i = 0; i < 4; i++) borderShorthand(s, i, v, base); return; }
    std::string rest = name.substr(7);  // après « border- »
    std::string what = rest;
    int side = -1;
    size_t dash = rest.find('-');
    int first = sideIndex(rest.substr(0, dash));
    if (first >= 0) {
        side = first;
        if (dash == std::string::npos) { borderShorthand(s, side, v, base); return; }
        what = rest.substr(dash + 1);
    }
    std::vector<std::string> w = words(v);
    if (w.empty()) return;
    for (int i = 0; i < 4; i++) {
        if (side >= 0 && i != side) continue;
        // Ordre haut, droite, bas, gauche pour les formes à plusieurs valeurs.
        size_t k = w.size() == 1 ? 0 : w.size() == 2 ? i % 2 : w.size() == 3 ? (i == 3 ? 1 : i) : i;
        const std::string& x = w[std::min(k, w.size() - 1)];
        Color c;
        if (what == "color") { if (parseColor(x, c)) s.borderColor[i] = c; else if (x == "transparent") s.border[i] = 0; }
        else if (what == "width") {
            Len l = length(x, s.size, base);
            if (l.unit == Len::Px) s.border[i] = l.v > 0 ? std::min(6.0f, std::max(1.0f, l.v)) : 0;
        } else if (what == "style") {
            if (x == "none" || x == "hidden") s.border[i] = 0;
            else if (s.border[i] == 0) s.border[i] = 1;
        }
    }
}

void gridTemplate(Style& s, const std::string& v, float base) {
    s.columns = 0;
    s.columnMin = 0;
    if (v.find("auto-f") != std::string::npos) {
        size_t p = v.find("minmax(");
        float min = 0;
        if (p != std::string::npos) {
            std::string first = v.substr(p + 7, v.find(',', p) - p - 7);
            Len l = length(text::trim(first), s.size, base);
            if (l.unit == Len::Px) min = l.v;
        }
        s.columnMin = min > 0 ? min : 130;
        return;
    }
    for (const std::string& w : words(v)) {
        if (text::startsWith(w, "repeat(")) s.columns += std::max(1, std::min(12, atoi(w.c_str() + 7)));
        else if (w[0] != '[') s.columns++;
    }
}

void apply(Style& s, const std::string& name, const std::string& v, const Style& parent, float base,
           Display natural) {
    if (name == "display") {
        // Les éléments jamais affichés (script, head…) le restent.
        if (natural == Display::None) return;
        bool inlineByNature = natural == Display::Inline || natural == Display::InlineBlock;
        Display block = inlineByNature ? Display::Block : natural;
        s.layout = Layout::Flow;
        if (v == "none") s.display = Display::None;
        else if (v == "inline") s.display = Display::Inline;
        else if (v == "inline-block") s.display = Display::InlineBlock;
        else if (v == "block" || v == "flow-root") { s.display = block; if (v[0] == 'f') s.contain = true; }
        else if (v == "flex" || v == "grid") { s.display = block; s.layout = v[0] == 'f' ? Layout::Flex : Layout::Grid; }
        else if (v == "inline-flex" || v == "inline-grid") {
            s.display = Display::InlineBlock;
            s.layout = v[7] == 'f' ? Layout::Flex : Layout::Grid;
        } else if (v.compare(0, 5, "table") == 0 || v == "list-item" || v == "revert" || v == "initial")
            s.display = natural;
    } else if (name == "visibility") {
        if (v == "hidden") s.display = Display::None;
    } else if (name == "color") {
        Color c; if (parseColor(v, c)) s.color = c;
    } else if (name == "background" || name == "background-color") {
        Color c;
        if (parseColor(v, c)) s.background = c;
        else if (v == "none" || v == "transparent") s.background = 0;
        else for (const std::string& part : words(v)) if (parseColor(part, c)) { s.background = c; break; }
    } else if (name == "font-weight") {
        s.bold = v == "bold" || v == "bolder" || atoi(v.c_str()) >= 600;
    } else if (name == "font-variant" || name == "font-variant-caps") {
        // Pas de vraies petites capitales : majuscules.
        if (v.find("small-caps") != std::string::npos) s.transform = Transform::Upper;
    } else if (name == "font-style") {
        s.italic = v == "italic" || v == "oblique";
    } else if (name == "text-align") {
        s.align = v == "center" ? Align::Center : v == "right" || v == "end" ? Align::Right : Align::Left;
    } else if (name == "text-decoration") {
        if (v.find("none") != std::string::npos) s.underline = s.strike = false;
        if (v.find("underline") != std::string::npos) s.underline = true;
        if (v.find("line-through") != std::string::npos) s.strike = true;
    } else if (name == "text-transform") {
        s.transform = v == "uppercase" ? Transform::Upper : v == "lowercase" ? Transform::Lower : Transform::None;
    } else if (name == "white-space") {
        s.pre = v == "pre" || v == "pre-wrap";
    } else if (name == "list-style" || name == "list-style-type") {
        s.noBullet = v.find("none") != std::string::npos;
    } else if (name == "line-height") {
        Len l = length(v, s.size, base);
        char* end = nullptr;
        float n = strtof(v.c_str(), &end);
        float k = 0;
        if (end != v.c_str() && !*end) k = n;
        else if (l.unit == Len::Pct) k = l.v / 100;
        else if (l.unit == Len::Px && s.size > 0) k = l.v / s.size;
        if (k > 0) s.lineHeight = std::max(1.1f, std::min(1.8f, k));
    } else if (name == "font-size" || name == "font") {
        std::string value = v;
        if (name == "font") {  // raccourci : on n'en retient que la taille et la graisse
            value.clear();
            for (const std::string& w : words(v)) {
                if (w == "bold" || atoi(w.c_str()) >= 600) s.bold = true;
                if (value.empty() && (w.find("px") != std::string::npos || w.find("em") != std::string::npos ||
                                      w.find('%') != std::string::npos))
                    value = w.substr(0, w.find('/'));
            }
            if (value.empty()) return;
        }
        float px = -1;
        if (value == "small" || value == "smaller") px = parent.size * 0.85f;
        else if (value == "x-small" || value == "xx-small") px = parent.size * 0.75f;
        else if (value == "large" || value == "larger") px = parent.size * 1.2f;
        else if (value == "x-large") px = parent.size * 1.45f;
        else if (value == "xx-large") px = parent.size * 1.8f;
        else if (value == "medium") px = base;
        else {
            Len l = length(value, parent.size, base);
            if (l.set()) px = l.resolve(parent.size);
        }
        // Jamais illisible, jamais plus haut qu'un quart d'écran.
        if (px >= 0) s.size = std::min(40.0f, std::max(base * 0.75f, px));
    } else if (name == "margin") sides(s.margin, v, s.size, base);
    else if (name == "padding") sides(s.padding, v, s.size, base);
    else if (name.compare(0, 7, "margin-") == 0 || name.compare(0, 8, "padding-") == 0) {
        bool isMargin = name[0] == 'm';
        Len (&box)[4] = isMargin ? s.margin : s.padding;
        std::string side = name.substr(isMargin ? 7 : 8);
        if (side == "inline" || side == "block") {
            std::vector<std::string> w = words(v);
            if (w.empty()) return;
            Len a = length(w[0], s.size, base), b = length(w.back(), s.size, base);
            box[side == "inline" ? kSideLeft : kSideTop] = a;
            box[side == "inline" ? kSideRight : kSideBottom] = b;
        } else if (sideIndex(side) >= 0) box[sideIndex(side)] = length(v, s.size, base);
    } else if (name.compare(0, 6, "border") == 0) borderProperty(s, name, v, base);
    else if (name == "width") s.width = length(v, s.size, base);
    else if (name == "max-width") s.maxWidth = length(v, s.size, base);
    else if (name == "min-width") s.minWidth = length(v, s.size, base);
    else if (name == "box-sizing") s.borderBox = v == "border-box";
    else if (name == "float") s.floating = v == "left" ? -1 : v == "right" ? 1 : 0;
    else if (name == "clear") s.clear = v != "none";
    else if (name == "overflow") s.contain = v != "visible";
    else if (name == "flex-direction") {
        s.column = v.compare(0, 6, "column") == 0;
        s.reverse = v.find("-reverse") != std::string::npos;
    } else if (name == "flex-wrap") s.wrap = v.compare(0, 4, "wrap") == 0;
    else if (name == "flex-flow") {
        for (const std::string& w : words(v))
            apply(s, w.compare(0, 3, "row") == 0 || w.compare(0, 6, "column") == 0 ? "flex-direction" : "flex-wrap",
                  w, parent, base, natural);
    } else if (name == "flex-grow") s.grow = std::max(0.0f, strtof(v.c_str(), nullptr));
    else if (name == "flex-basis") s.basis = length(v, s.size, base);
    else if (name == "flex") {
        std::vector<std::string> w = words(v);
        if (v == "none") { s.grow = 0; s.basis.unit = Len::Auto; }
        else if (v == "auto") { s.grow = 1; s.basis.unit = Len::Auto; }
        else if (!w.empty()) {
            char* end = nullptr;
            float g = strtof(w[0].c_str(), &end);
            if (*end) { s.grow = 1; s.basis = length(w[0], s.size, base); return; }
            s.grow = std::max(0.0f, g);
            s.basis = Len{0, Len::Pct};
            if (w.size() > 1 && (w.back().find_first_not_of("0123456789.") != std::string::npos || w.size() == 3))
                s.basis = length(w.back(), s.size, base);
        }
    } else if (name == "justify-content") {
        s.justify = v == "center" ? Justify::Center : v == "flex-end" || v == "end" || v == "right" ? Justify::End
                  : v == "space-between" ? Justify::Between
                  : v == "space-around" || v == "space-evenly" ? Justify::Around : Justify::Start;
    } else if (name == "align-items") {
        s.items = v == "center" ? ItemsAlign::Center : v == "flex-end" || v == "end" ? ItemsAlign::End
                : v == "flex-start" || v == "start" || v == "baseline" ? ItemsAlign::Start : ItemsAlign::Stretch;
    } else if (name == "gap" || name == "grid-gap" || name == "row-gap" || name == "column-gap") {
        std::vector<std::string> w = words(v);
        if (w.empty()) return;
        Len a = length(w[0], s.size, base), b = length(w.back(), s.size, base);
        if (name != "column-gap" && a.unit == Len::Px) s.rowGap = std::max(0.0f, std::min(a.v, 24.0f));
        if (name != "row-gap" && b.unit == Len::Px) s.colGap = std::max(0.0f, std::min(b.v, 24.0f));
    } else if (name == "grid-template-columns") gridTemplate(s, v, base);
    else if (name == "grid-column" || name == "grid-column-end") {
        size_t p = v.find("span");
        if (p != std::string::npos) {
            size_t d = v.find_first_of("0123456789", p);
            if (d != std::string::npos) s.span = std::max(1, std::min(24, atoi(v.c_str() + d)));
        } else if (v.find("-1") != std::string::npos) s.span = -1;
    }
}

void defaults(const Node& n, Style& s, float base) {
    const std::string& t = n.tag;
    auto is = [&](std::initializer_list<const char*> l) {
        for (const char* x : l) if (t == x) return true;
        return false;
    };
    float em = s.size;
    auto px = [](float v) { return Len{v, Len::Px}; };
    auto vertical = [&](float v) { s.margin[kSideTop] = s.margin[kSideBottom] = px(v); };
    if (is({"head", "script", "style", "title", "meta", "link", "template", "option",
            "datalist", "dialog", "canvas", "map", "base"})) s.display = Display::None;
    else if (is({"html", "body", "div", "form", "header", "footer", "nav", "main", "section", "article",
                 "aside", "figure", "figcaption", "address", "fieldset", "legend", "noscript", "details",
                 "summary", "caption", "thead", "tbody", "tfoot", "#document"})) s.display = Display::Block;
    else if (is({"p", "dl"})) { s.display = Display::Block; vertical(em * 0.6f); }
    else if (t.size() == 2 && t[0] == 'h' && t[1] >= '1' && t[1] <= '6') {
        static const float k[6] = {1.6f, 1.4f, 1.2f, 1.08f, 1.0f, 0.92f};
        s.display = Display::Block;
        s.bold = true;
        s.size = em * k[t[1] - '1'];
        vertical(em * 0.5f);
    } else if (is({"ul", "ol", "menu"})) {
        s.display = Display::Block; s.padding[kSideLeft] = px(base); vertical(em * 0.4f);
    } else if (t == "li") s.display = Display::ListItem;
    else if (t == "dt") { s.display = Display::Block; s.bold = true; }
    else if (t == "dd") { s.display = Display::Block; s.margin[kSideLeft] = px(base); }
    else if (t == "blockquote") { s.display = Display::Block; s.margin[kSideLeft] = px(base); vertical(em * 0.5f); }
    else if (t == "pre") { s.display = Display::Block; s.pre = s.mono = true; vertical(em * 0.5f); for (Len& l : s.padding) l = px(3); }
    else if (t == "hr") { s.display = Display::Block; vertical(em * 0.5f); }
    else if (t == "center") { s.display = Display::Block; s.align = Align::Center; }
    else if (t == "table") s.display = Display::Table;
    else if (t == "tr") s.display = Display::Row;
    else if (t == "td") s.display = Display::Cell;
    else if (t == "th") { s.display = Display::Cell; s.bold = true; }
    else if (is({"b", "strong"})) s.bold = true;
    else if (is({"i", "em", "cite", "var", "dfn"})) s.italic = true;
    else if (is({"u", "ins"})) s.underline = true;
    else if (is({"s", "del", "strike"})) s.strike = true;
    else if (is({"code", "kbd", "samp", "tt"})) s.mono = true;
    else if (is({"small", "sub", "sup"})) s.size = std::max(base * 0.75f, em * 0.82f);
    else if (t == "big") s.size = em * 1.2f;
    else if (t == "mark") s.background = 0xfff59dff;
    else if (t == "a" && n.attr("href")) { s.underline = true; s.color = 0; }
}
}

// color-mix(in oklab, A 30%, B) : mélange dans l'espace RVB, assez proche à l'écran.
static bool colorMix(const std::string& v, Color& out) {
    std::vector<std::string> parts;
    int depth = 0;
    std::string cur;
    for (size_t i = v.find('(') + 1; i < v.size(); i++) {
        char c = v[i];
        if (c == '(') depth++;
        if (c == ')' && depth-- == 0) break;
        if (c == ',' && depth == 0) { parts.push_back(text::trim(cur)); cur.clear(); }
        else cur += c;
    }
    parts.push_back(text::trim(cur));
    if (parts.size() != 3) return false;
    Color color[2];
    float share[2] = {-1, -1};
    for (int k = 0; k < 2; k++) {
        std::string p = parts[k + 1];
        size_t percent = p.rfind('%');
        if (percent != std::string::npos && percent == p.size() - 1) {
            size_t from = p.find_last_of(" )", percent);
            if (from == std::string::npos) return false;
            share[k] = strtof(p.c_str() + from + 1, nullptr) / 100;
            p = text::trim(p.substr(0, from + 1));
        }
        if (p == "transparent") color[k] = 0;
        else if (!parseColor(p, color[k])) return false;
    }
    if (share[0] < 0) share[0] = share[1] < 0 ? 0.5f : 1 - share[1];
    if (share[1] < 0) share[1] = 1 - share[0];
    float a0 = (color[0] & 255) * share[0], a1 = (color[1] & 255) * share[1], alpha = a0 + a1;
    out = 0;
    if (alpha <= 0) return true;
    for (int shift = 24; shift >= 8; shift -= 8)
        out |= Color(std::min(255.0f, (((color[0] >> shift) & 255) * a0 + ((color[1] >> shift) & 255) * a1) / alpha)) << shift;
    out |= Color(std::min(255.0f, alpha));
    return true;
}

bool parseColor(const std::string& v, Color& out) {
    if (v.empty()) return false;
    if (text::startsWith(v, "color-mix(")) return colorMix(v, out);
    if (v[0] == '#') {
        std::string h = v.substr(1);
        if (h.size() == 3 || h.size() == 4) { std::string e; for (char c : h) { e += c; e += c; } h = e; }
        if (h.size() != 6 && h.size() != 8) return false;
        char* end;
        unsigned long x = strtoul(h.c_str(), &end, 16);
        if (*end) return false;
        out = h.size() == 6 ? (Color(x) << 8) | 0xff : Color(x);
        return true;
    }
    if (text::startsWith(v, "hsl")) {
        size_t p = v.find('(');
        if (p == std::string::npos) return false;
        const char* s = v.c_str() + p + 1;
        float x[4] = {0, 0, 0, 1};
        for (int i = 0; i < 4; i++) {
            while (*s == ' ' || *s == ',' || *s == '/') s++;
            char* end;
            float n = strtof(s, &end);
            if (end == s) { if (i < 3) return false; break; }
            s = end;
            while (isalpha((unsigned char)*s)) s++;  // « deg »
            if (*s == '%') { s++; if (i == 3) n /= 100; }
            x[i] = n;
        }
        float h = std::fmod(x[0], 360.0f), sat = std::max(0.0f, std::min(x[1] / 100, 1.0f)),
              l = std::max(0.0f, std::min(x[2] / 100, 1.0f));
        if (!std::isfinite(h)) return false;
        if (h < 0) h += 360;
        float a = sat * std::min(l, 1 - l);
        auto channel = [&](float n) {
            float k = std::fmod(n + h / 30, 12.0f);
            return Color(255 * (l - a * std::max(-1.0f, std::min({k - 3, 9 - k, 1.0f}))) + 0.5f);
        };
        out = (channel(0) << 24) | (channel(8) << 16) | (channel(4) << 8) |
              Color(255 * std::max(0.0f, std::min(x[3], 1.0f)));
        return true;
    }
    if (text::startsWith(v, "rgb")) {
        float c[4] = {0, 0, 0, 1};
        size_t p = v.find('(');
        if (p == std::string::npos) return false;
        const char* s = v.c_str() + p + 1;
        for (int i = 0; i < 4; i++) {
            while (*s == ' ' || *s == ',' || *s == '/') s++;
            char* end;
            float x = strtof(s, &end);
            if (end == s) { if (i < 3) return false; break; }
            c[i] = x;
            s = end;
        }
        auto b = [](float x) { return Color(std::min(255.0f, std::max(0.0f, x))); };
        out = (b(c[0]) << 24) | (b(c[1]) << 16) | (b(c[2]) << 8) | b(c[3] <= 1 ? c[3] * 255 : c[3]);
        return true;
    }
    static const std::pair<const char*, Color> names[] = {
        {"black", 0x000000ff}, {"white", 0xffffffff}, {"red", 0xff0000ff}, {"green", 0x008000ff},
        {"blue", 0x0000ffff}, {"yellow", 0xffff00ff}, {"gray", 0x808080ff}, {"grey", 0x808080ff},
        {"silver", 0xc0c0c0ff}, {"maroon", 0x800000ff}, {"navy", 0x000080ff}, {"olive", 0x808000ff},
        {"lime", 0x00ff00ff}, {"teal", 0x008080ff}, {"aqua", 0x00ffffff}, {"purple", 0x800080ff},
        {"fuchsia", 0xff00ffff}, {"orange", 0xffa500ff}, {"darkgray", 0xa9a9a9ff},
        {"lightgray", 0xd3d3d3ff}, {"whitesmoke", 0xf5f5f5ff}, {"darkred", 0x8b0000ff},
        {"darkblue", 0x00008bff}, {"darkgreen", 0x006400ff}, {"crimson", 0xdc143cff},
    };
    for (const auto& n : names) if (v == n.first) { out = n.second; return true; }
    return false;
}


void StyleSheet::add(const std::string& src, int viewportWidth) {
    std::string css;
    css.reserve(src.size());
    for (size_t i = 0; i < src.size();) {
        if (src.compare(i, 2, "/*") == 0) {
            size_t e = src.find("*/", i + 2);
            i = e == std::string::npos ? src.size() : e + 2;
        } else if (src.compare(i, 4, "<!--") == 0) i += 4;
        else if (src.compare(i, 3, "-->") == 0) i += 3;
        else css += src[i++];
    }
    size_t i = 0;
    block(css, i, viewportWidth, 0);
}

void StyleSheet::block(const std::string& css, size_t& i, int vw, int depth) {
    size_t n = css.size();
    // Saute un bloc { ... } dont l'accolade ouvrante est en i.
    auto skip = [&]() {
        int d = 0;
        for (; i < n; i++) {
            if (css[i] == '{') d++;
            else if (css[i] == '}' && --d == 0) { i++; return; }
        }
    };
    while (i < n && rules_.size() < kMaxRules) {
        size_t open = css.find_first_of("{;}", i);
        if (open == std::string::npos) { i = n; return; }
        if (css[open] == '}') { i = open + 1; if (depth) return; continue; }
        std::string head = text::trim(css.substr(i, open - i));
        if (css[open] == ';') { i = open + 1; continue; }
        i = open;
        if (!head.empty() && head[0] == '@') {
            bool group = text::startsWith(head, "@layer") ||
                         (text::startsWith(head, "@supports") && head.find(" not ") == std::string::npos) ||
                         (text::startsWith(head, "@media") && mediaApplies(head.substr(6), vw)) ||
                         // Le conteneur est au plus aussi large que l'écran : on le traite comme lui.
                         (text::startsWith(head, "@container") && head.find('(') != std::string::npos &&
                          mediaApplies(head.substr(head.find('(')), vw));
            if (group && depth < 6) {
                i = open + 1;
                block(css, i, vw, depth + 1);
            } else skip();
            continue;
        }
        size_t close = css.find('}', open);
        if (close == std::string::npos) close = n;
        auto decls = parseDecls(css.substr(open + 1, close - open - 1));
        i = close < n ? close + 1 : n;
        if (decls.empty()) continue;
        for (const std::string& sel : split(head, ',')) {
            Rule r;
            if (!parseSelector(sel, r) || rules_.size() >= kMaxRules) continue;
            r.decls = decls;
            const Compound& last = r.chain.back();
            std::string key = !last.id.empty() ? "#" + last.id
                            : !last.classes.empty() ? "." + last.classes[0]
                            : !last.tag.empty() ? last.tag : "*";
            index_[key].push_back(rules_.size());
            rules_.push_back(std::move(r));
        }
    }
}

bool StyleSheet::matches(const Rule& r, const Node& node) const {
    if (!matchCompound(r.chain.back(), node)) return false;
    const Node* p = node.parent;
    for (int k = int(r.chain.size()) - 2; k >= 0; k--) {
        bool direct = r.chain[k + 1].child;
        while (p && !matchCompound(r.chain[k], *p)) {
            if (direct) return false;
            p = p->parent;
        }
        if (!p) return false;
        p = p->parent;
    }
    return true;
}

Style StyleSheet::compute(const Node& node, const Style& parent, float base, bool authorStyles) const {
    Style s;
    s.color = parent.color;
    s.size = parent.size;
    s.lineHeight = parent.lineHeight;
    s.align = parent.align;
    s.transform = parent.transform;
    s.bold = parent.bold;
    s.italic = parent.italic;
    s.underline = parent.underline;
    s.strike = parent.strike;
    s.mono = parent.mono;
    s.pre = parent.pre;
    s.noBullet = parent.noBullet;
    s.vars = parent.vars;
    defaults(node, s, base);
    const Display natural = s.display;

    Color c;
    if (authorStyles) {
        if (const std::string* a = node.attr("bgcolor")) if (parseColor(text::lower(*a), c)) s.background = c;
        if (node.tag == "font") if (const std::string* a = node.attr("color")) if (parseColor(text::lower(*a), c)) s.color = c;
        if (node.tag == "table" || node.tag == "td") {
            if (const std::string* a = node.attr("width")) s.width = length(*a, s.size, base);
        }
    }
    if (const std::string* a = node.attr("align")) {
        std::string v = text::lower(*a);
        if (node.tag != "img") apply(s, "text-align", v, parent, base, natural);
    }

    Decls decls;
    declarations(node, decls);

    // 1) les variables de l'élément, 2) la taille de police, 3) le reste.
    std::shared_ptr<Vars> own;
    for (const auto& d : decls) {
        if (d.first[0] != '-') continue;
        if (!own) { own = std::make_shared<Vars>(); own->parent = parent.vars; }
        if (own->own.size() < 600) own->own[d.first] = d.second;
    }
    if (own) s.vars = own;

    bool offscreen = false, absolute = false, zeroBox = false, clipped = false, faded = false, flat = false;
    for (int pass = 0; pass < 2; pass++) {
        for (const auto& d : decls) {
            const std::string& k = d.first;
            if (k[0] == '-' || (k.compare(0, 4, "font") == 0) != (pass == 0)) continue;
            const bool indirect = d.second.find("var(") != std::string::npos;
            const std::string v = indirect ? text::trim(substitute(d.second, s.vars.get(), 0)) : d.second;
            if (v.empty()) continue;
            if (k == "position") absolute = v == "absolute" || v == "fixed";
            else if (k == "left") offscreen = atoi(v.c_str()) <= -999;
            else if (k == "opacity") faded = strtof(v.c_str(), nullptr) == 0;
            else if (k == "height" || k == "max-height") {
                if (k == "height") s.height = length(v, s.size, base);
                zeroBox |= v == "0" || v == "0px" || v == "1px";
                if (k == "max-height") flat = v == "0" || v == "0px";
                continue;
            }
            if (k == "width") zeroBox |= v == "0" || v == "0px" || v == "1px";
            if (k == "overflow") clipped = v == "hidden";
            if (authorStyles || k == "display" || k == "visibility") apply(s, k, v, parent, base, natural);
        }
    }
    s.absolute = absolute;
    // Textes réservés aux lecteurs d'écran, menus repliés ou transparents : cachés.
    if (absolute && (offscreen || faded || (zeroBox && clipped))) s.display = Display::None;
    if (flat && clipped) s.display = Display::None;
    // Les fenêtres « popover » ne s'ouvrent que par script.
    if (node.attr("hidden") || node.attr("popover")) s.display = Display::None;
    // Un élément flottant ou centré se comporte comme un bloc.
    if (s.floating && s.display == Display::Inline) s.display = Display::Block;
    // Liste déroulante maison (roulette) doublée d'un <select> caché : on ne sait pas la
    // faire défiler sur place, on montre le menu d'origine à sa place.
    if (isPicker(node)) s.display = Display::None;
    if (node.tag == "select" || node.tag == "label") {
        const Node* label = node.tag == "select" && node.parent && node.parent->tag == "label" ? node.parent : &node;
        if (label->parent && hasSelect(*label))
            for (const auto& k : label->parent->children)
                if (isPicker(*k)) s.display = Display::InlineBlock;
    }
    return s;
}

std::string StyleSheet::resolve(const std::string& value, const Vars* vars) const {
    return value.find("var(") == std::string::npos ? value : substitute(value, vars, 0);
}

void StyleSheet::declarations(const Node& node, Decls& decls) const {
    std::vector<std::pair<int, uint32_t>> hits;
    auto consider = [&](const std::string& key) {
        auto it = index_.find(key);
        if (it == index_.end()) return;
        for (uint32_t id : it->second)
            if (matches(rules_[id], node)) hits.emplace_back(rules_[id].weight, id);
    };
    consider("*");
    consider(node.tag);
    if (const std::string* id = node.attr("id")) consider("#" + *id);
    if (const std::string* cl = node.attr("class")) {
        size_t i = 0;
        while (i < cl->size()) {
            size_t a = cl->find_first_not_of(" \t\r\n", i);
            if (a == std::string::npos) break;
            size_t b = cl->find_first_of(" \t\r\n", a);
            if (b == std::string::npos) b = cl->size();
            consider("." + cl->substr(a, b - a));
            i = b;
        }
    }
    std::sort(hits.begin(), hits.end());

    for (const auto& h : hits)
        decls.insert(decls.end(), rules_[h.second].decls.begin(), rules_[h.second].decls.end());
    if (const std::string* st = node.attr("style")) {
        Decls in = parseDecls(*st);
        decls.insert(decls.end(), in.begin(), in.end());
    }
    std::stable_partition(decls.begin(), decls.end(),
                          [](const std::pair<std::string, std::string>& d) { return d.first[0] != '!'; });
    for (auto& d : decls) if (d.first[0] == '!') d.first.erase(0, 1);

}
