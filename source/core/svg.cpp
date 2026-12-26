#include "svg.hpp"
#include "text.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#pragma GCC diagnostic pop

namespace {
const size_t kMaxSource = 384 * 1024;
const size_t kMaxLabels = 160;
const int kMaxDepth = 24;

// | a c e |
// | b d f |
struct Matrix {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Matrix times(const Matrix& m) const {
        return {a * m.a + c * m.b, b * m.a + d * m.b, a * m.c + c * m.d, b * m.c + d * m.d,
                a * m.e + c * m.f + e, b * m.e + d * m.f + f};
    }
    float scale() const { return std::sqrt(std::fabs(a * d - b * c)); }
};

std::vector<float> numbers(const std::string& s) {
    std::vector<float> v;
    const char* p = s.c_str();
    while (*p && v.size() < 16) {
        char* end;
        float x = strtof(p, &end);
        if (end == p) p++;
        else { v.push_back(std::isfinite(x) ? x : 0); p = end; }
    }
    return v;
}

Matrix transform(const std::string& s) {
    Matrix m;
    size_t i = 0;
    while (i < s.size()) {
        size_t open = s.find('(', i), close = s.find(')', i);
        if (open == std::string::npos || close == std::string::npos || close < open) break;
        std::string name = text::trim(s.substr(i, open - i));
        if (!name.empty() && name[0] == ',') name = text::trim(name.substr(1));
        std::vector<float> v = numbers(s.substr(open + 1, close - open - 1));
        Matrix t;
        if (name == "translate" && !v.empty()) { t.e = v[0]; t.f = v.size() > 1 ? v[1] : 0; }
        else if (name == "scale" && !v.empty()) { t.a = v[0]; t.d = v.size() > 1 ? v[1] : v[0]; }
        else if (name == "rotate" && !v.empty()) {
            float r = v[0] * 3.14159265f / 180, co = std::cos(r), si = std::sin(r);
            t = {co, si, -si, co, 0, 0};
            if (v.size() > 2) t = Matrix{1, 0, 0, 1, v[1], v[2]}.times(t).times(Matrix{1, 0, 0, 1, -v[1], -v[2]});
        } else if (name == "matrix" && v.size() > 5) t = {v[0], v[1], v[2], v[3], v[4], v[5]};
        m = m.times(t);
        i = close + 1;
    }
    return m;
}

// Ce qui s'hérite d'un élément à ses enfants.
struct Paint {
    std::string fill = "#000000", stroke = "none", dash, cap, join, rule, anchor;
    Color color = 0x000000ff;
    float width = 1, fillOpacity = 1, strokeOpacity = 1, opacity = 1, fontSize = 16;
    bool bold = false, hidden = false, fixedWidth = false;
    std::shared_ptr<const Vars> vars;
};

struct ViewBox { float x = 0, y = 0, w = 0, h = 0; };

ViewBox viewBox(const Node& n) {
    ViewBox box;
    std::vector<float> v = numbers(n.get("viewbox"));
    if (v.size() == 4 && v[2] > 0 && v[3] > 0) box = {v[0], v[1], v[2], v[3]};
    return box;
}

const Node* findId(const Node& n, const std::string& id) {
    if (!n.isText() && n.attr("id") && text::lower(n.get("id")) == text::lower(id)) return &n;
    for (const auto& c : n.children)
        if (const Node* f = findId(*c, id)) return f;
    return nullptr;
}

std::string hexColor(Color c) {
    char buf[12];
    snprintf(buf, sizeof buf, "#%06x", unsigned(c >> 8));
    return buf;
}

std::string urlId(const std::string& v) {
    size_t a = v.find('#'), b = v.find(')', a);
    if (a == std::string::npos || b == std::string::npos) return "";
    std::string id = v.substr(a + 1, b - a - 1);
    while (!id.empty() && (id.back() == '"' || id.back() == '\'' || id.back() == ' ')) id.pop_back();
    return id;
}

struct Drawer {
    const Node& root;
    const StyleSheet& css;
    bool authorStyles;
    float vw = 0, vh = 0;  // repère du dessin, pour les pourcentages
    SvgSource out;
    std::string defs;
    std::vector<std::string> gradients;
    int depth = 0;
    std::vector<const Node*>* picked = nullptr;  // formes numérotées, pour le toucher

    float length(const Node& n, const char* name, float base, float fallback = 0) const {
        std::string v = n.get(name);
        if (v.empty()) return fallback;
        float x = strtof(v.c_str(), nullptr);
        if (!std::isfinite(x)) return fallback;
        return v.find('%') != std::string::npos ? x * base / 100 : x;
    }

    // Couleur ou dégradé ; faux : valeur non comprise, on garde celle héritée.
    bool paint(const std::string& v, const Paint& p, std::string& result, float& opacity) {
        if (v == "none") { result = "none"; return true; }
        // Invisible mais touchable : sert de zone tactile dans les graphiques.
        if (v == "transparent") { result = "#000000"; opacity = 0; return true; }
        if (text::lower(v) == "currentcolor") { result = hexColor(p.color); opacity *= (p.color & 255) / 255.0f; return true; }
        if (text::startsWith(v, "url(")) {
            const Node* target = findId(root, urlId(v));
            if (!target) return false;
            if (target->tag == "pattern") return pattern(*target, p, result, opacity);
            return gradient(*target, p, result);
        }
        Color c;
        if (!parseColor(text::lower(v), c)) return false;
        result = hexColor(c);
        opacity *= (c & 255) / 255.0f;
        return true;
    }

    // nanosvg ignore les motifs : on prend leur couleur moyenne.
    bool pattern(const Node& n, const Paint& inherited, std::string& result, float& opacity) {
        std::vector<Color> colors;
        for (const auto& k : n.children) {
            if (k->isText() || depth > 3) continue;
            depth++;
            Paint p = inherited;
            p.fill = "none";
            style(*k, p);
            depth--;
            const std::string& c = p.fill != "none" ? p.fill : p.stroke;
            Color value;
            if (c != "none" && parseColor(c, value)) colors.push_back(value);
        }
        if (colors.empty()) return false;
        Color c = colors[0];
        if (colors.size() > 1) {
            auto mix = [&](int shift) { return Color((((colors[0] >> shift) & 255) * 3 + ((colors[1] >> shift) & 255) * 2) / 5) << shift; };
            c = mix(24) | mix(16) | mix(8) | 0xff;
        } else opacity *= 0.35f;  // hachures
        result = hexColor(c);
        return true;
    }

    bool gradient(const Node& n, const Paint& p, std::string& result) {
        bool linear = n.tag == "lineargradient";
        if (!linear && n.tag != "radialgradient") return false;
        std::string id = n.get("id");
        result = "url(#" + id + ")";  // même casse que la définition
        if (std::find(gradients.begin(), gradients.end(), id) != gradients.end()) return true;
        gradients.push_back(id);
        const char* tag = linear ? "linearGradient" : "radialGradient";
        std::string g = std::string("<") + tag + " id=\"" + text::escapeHtml(id) + '"';
        for (const auto& a : n.attrs) {
            const char* name = a.first == "gradientunits" ? "gradientUnits" : a.first == "gradienttransform" ? "gradientTransform" : nullptr;
            if (!name && (a.first == "x1" || a.first == "x2" || a.first == "y1" || a.first == "y2" || a.first == "cx" ||
                          a.first == "cy" || a.first == "r" || a.first == "fx" || a.first == "fy")) name = a.first.c_str();
            if (name) g += std::string(" ") + name + "=\"" + text::escapeHtml(a.second) + '"';
        }
        g += '>';
        for (const auto& k : n.children) {
            if (k->tag != "stop") continue;
            std::string color = "#000000", opacity = "1", offset = k->get("offset");
            Color stop = 0x000000ff;
            float alpha = 1;
            StyleSheet::Decls decls;
            if (authorStyles) css.declarations(*k, decls);
            for (const char* name : {"stop-color", "stop-opacity"}) {
                std::string v = k->get(name);
                for (const auto& d : decls)
                    if (d.first == name) v = d.second;
                v = text::trim(css.resolve(v, p.vars.get()));
                if (v.empty()) continue;
                if (!strcmp(name, "stop-opacity")) alpha *= strtof(v.c_str(), nullptr);
                else if (text::lower(v) == "currentcolor") stop = p.color;
                else parseColor(text::lower(v), stop);
            }
            alpha *= (stop & 255) / 255.0f;
            char buf[128];
            snprintf(buf, sizeof buf, "<stop offset=\"%.20s\" stop-color=\"%s\" stop-opacity=\"%.3f\"/>",
                     offset.empty() ? "0" : text::escapeHtml(offset).c_str(), hexColor(stop).c_str(), alpha);
            g += buf;
        }
        defs += g + "</" + tag + '>';
        return true;
    }

    // Applique les propriétés de l'élément à celles héritées. Faux : élément masqué.
    bool style(const Node& n, Paint& p) {
        StyleSheet::Decls decls;
        if (authorStyles) css.declarations(n, decls);
        std::shared_ptr<Vars> own;
        for (const auto& d : decls)
            if (d.first[0] == '-' && d.first.size() > 1 && d.first[1] == '-') {
                if (!own) { own = std::make_shared<Vars>(); own->parent = p.vars; }
                own->own[d.first] = d.second;
            }
        if (own) p.vars = own;
        static const char* const names[] = {
            "color", "fill", "stroke", "stroke-width", "fill-opacity", "stroke-opacity", "opacity", "display",
            "visibility", "stroke-dasharray", "stroke-linecap", "stroke-linejoin", "fill-rule", "font-size",
            "font", "font-weight", "text-anchor", "vector-effect"};
        for (const char* name : names) {
            const std::string* attr = n.attr(name);
            std::string v = attr ? *attr : "";
            for (const auto& d : decls)
                if (d.first == name) v = d.second;  // le CSS l'emporte sur l'attribut
            if (v.empty()) continue;
            v = text::trim(css.resolve(v, p.vars.get()));
            if (v.empty() || v == "inherit") continue;
            std::string k = name;
            float number = strtof(v.c_str(), nullptr);
            if (!std::isfinite(number)) number = 0;
            if (k == "color") parseColor(text::lower(v), p.color);
            else if (k == "fill") { float a = 1; if (paint(v, p, p.fill, a)) p.fillOpacity = a; }
            else if (k == "stroke") { float a = 1; if (paint(v, p, p.stroke, a)) p.strokeOpacity = a; }
            else if (k == "stroke-width") p.width = number;
            else if (k == "fill-opacity") p.fillOpacity *= number;
            else if (k == "stroke-opacity") p.strokeOpacity *= number;
            else if (k == "opacity") p.opacity *= v.find('%') != std::string::npos ? number / 100 : number;
            else if (k == "display") { if (v == "none") return false; }
            else if (k == "visibility") p.hidden = v == "hidden" || v == "collapse";
            else if (k == "stroke-dasharray") p.dash = v == "none" || n.attr("pathlength") ? "" : v;
            else if (k == "stroke-linecap") p.cap = v;
            else if (k == "stroke-linejoin") p.join = v;
            else if (k == "fill-rule") p.rule = v;
            else if (k == "font-size") { if (number > 0) p.fontSize = number; }
            else if (k == "font") {  // raccourci : « 600 12px police »
                size_t at = v.find("px");
                if (at != std::string::npos) {
                    size_t from = v.find_last_of(" /", at);
                    float size = strtof(v.c_str() + (from == std::string::npos ? 0 : from + 1), nullptr);
                    if (size > 0) p.fontSize = size;
                    if (number >= 100) p.bold = number >= 600;
                }
            } else if (k == "font-weight") p.bold = number >= 600 || v.find("bold") == 0;
            else if (k == "text-anchor") p.anchor = v;
            else if (k == "vector-effect") p.fixedWidth = v == "non-scaling-stroke";
        }
        return true;
    }

    // Seul découpage pris en compte : celui qui ne laisse rien voir (animation au départ).
    bool clipped(const Node& n) {
        const std::string* v = n.attr("clip-path");
        if (!v) return false;
        const Node* clip = findId(root, urlId(*v));
        if (!clip) return false;
        for (const auto& k : clip->children)
            if (!k->isText() && !(k->tag == "rect" && (length(*k, "width", vw) <= 0 || length(*k, "height", vh) <= 0))) return false;
        return true;
    }

    void shape(const Node& n, const Paint& p, const Matrix& m) {
        const std::string& t = n.tag;
        if (p.hidden || p.opacity <= 0.01f || (p.fill == "none" && p.stroke == "none")) return;
        char buf[256];
        std::string s = "<" + t;
        auto number = [&](const char* name, float value) {
            snprintf(buf, sizeof buf, " %s=\"%.3f\"", name, value);
            s += buf;
        };
        if (t == "path") {
            const std::string d = n.get("d");
            if (d.empty()) return;
            s += " d=\"" + text::escapeHtml(d) + '"';
        } else if (t == "rect") {
            float w = length(n, "width", vw), h = length(n, "height", vh);
            if (w <= 0 || h <= 0) return;
            number("x", length(n, "x", vw));
            number("y", length(n, "y", vh));
            number("width", w);
            number("height", h);
            if (n.attr("rx")) number("rx", length(n, "rx", vw));
            if (n.attr("ry")) number("ry", length(n, "ry", vh));
        } else if (t == "circle" || t == "ellipse") {
            number("cx", length(n, "cx", vw));
            number("cy", length(n, "cy", vh));
            if (t == "circle") {
                float r = length(n, "r", vw);
                if (r <= 0) return;
                number("r", r);
            } else {
                number("rx", length(n, "rx", vw));
                number("ry", length(n, "ry", vh));
            }
        } else if (t == "line") {
            number("x1", length(n, "x1", vw));
            number("y1", length(n, "y1", vh));
            number("x2", length(n, "x2", vw));
            number("y2", length(n, "y2", vh));
        } else {
            s += " points=\"" + text::escapeHtml(n.get("points")) + '"';
        }
        snprintf(buf, sizeof buf, " transform=\"matrix(%.5f %.5f %.5f %.5f %.3f %.3f)\"", m.a, m.b, m.c, m.d, m.e, m.f);
        s += buf;
        s += " fill=\"" + p.fill + '"';
        number("fill-opacity", p.fillOpacity * p.opacity);
        if (p.stroke != "none" && p.width > 0) {
            s += " stroke=\"" + p.stroke + '"';
            number("stroke-width", p.fixedWidth && m.scale() > 0 ? p.width / m.scale() : p.width);
            number("stroke-opacity", p.strokeOpacity * p.opacity);
            if (!p.dash.empty()) s += " stroke-dasharray=\"" + text::escapeHtml(p.dash) + '"';
            if (!p.cap.empty()) s += " stroke-linecap=\"" + text::escapeHtml(p.cap) + '"';
            if (!p.join.empty()) s += " stroke-linejoin=\"" + text::escapeHtml(p.join) + '"';
        }
        if (!p.rule.empty()) s += " fill-rule=\"" + text::escapeHtml(p.rule) + '"';
        if (picked) s += " id=\"" + std::to_string(picked->size()) + '"';
        s += "/>";
        if (out.shapes.size() + s.size() <= kMaxSource) {
            out.shapes += s;
            if (picked) picked->push_back(&n);
        }
    }

    static std::string collapse(const std::string& s) {
        std::string o;
        bool space = false;
        for (char c : s) {
            if (c == ' ' || c == '\n' || c == '\t' || c == '\r') space = !o.empty();
            else { if (space) o += ' '; space = false; o += c; }
        }
        return o;
    }

    // Un texte et ses <tspan> : un libellé par morceau placé, le reste à la suite.
    void textElement(const Node& n, const Paint& p, const Matrix& m) {
        float x = length(n, "x", vw) + length(n, "dx", vw), y = length(n, "y", vh) + length(n, "dy", vh);
        std::string run;
        auto add = [&](const std::string& words, float px, float py, const Paint& q) {
            std::string s = collapse(words);
            float alpha = q.fillOpacity * q.opacity;
            Color c;
            if (s.empty() || q.hidden || alpha < 0.3f || q.fill == "none" || out.labels.size() >= kMaxLabels) return;
            if (!parseColor(q.fill, c)) c = q.color;
            ImageLabel l;
            l.x = m.a * px + m.c * py + m.e;
            l.y = m.b * px + m.d * py + m.f;
            l.size = q.fontSize * m.scale();
            l.color = (c & 0xffffff00) | Color(255 * std::min(1.0f, alpha));
            l.bold = q.bold;
            l.anchor = q.anchor == "middle" ? 1 : q.anchor == "end" ? 2 : 0;
            l.text = s;
            if (l.size >= 5) out.labels.push_back(l);
        };
        for (const auto& k : n.children) {
            if (k->isText()) { run += k->text; continue; }
            if (k->tag != "tspan") continue;
            Paint q = p;
            if (!style(*k, q)) continue;
            if (k->attr("x") || k->attr("y") || k->attr("dy")) {
                add(run, x, y, p);
                run.clear();
                x = length(*k, "x", vw, x) + length(*k, "dx", vw);
                y = length(*k, "y", vh, y) + length(*k, "dy", vh);
                add(k->textContent(), x, y, q);
            } else run += k->textContent();
        }
        add(run, x, y, p);
    }

    void element(const Node& n, Paint p, Matrix m) {
        if (n.isText() || depth > kMaxDepth || out.shapes.size() >= kMaxSource) return;
        const std::string& t = n.tag;
        bool group = t == "g" || t == "a" || t == "svg" || t == "switch";
        bool drawable = t == "path" || t == "rect" || t == "circle" || t == "ellipse" || t == "line" ||
                        t == "polyline" || t == "polygon";
        if (!group && !drawable && t != "text" && t != "use") return;  // defs, masques, motifs...
        if (!style(n, p) || clipped(n)) return;
        if (const std::string* tr = n.attr("transform")) m = m.times(transform(*tr));
        depth++;
        if (drawable) shape(n, p, m);
        else if (t == "text") textElement(n, p, m);
        else if (t == "use") use(n, p, m);
        else
            for (const auto& c : n.children) element(*c, p, m);
        depth--;
    }

    void use(const Node& n, const Paint& p, Matrix m) {
        std::string href = n.attr("href") ? n.get("href") : n.get("xlink:href");
        if (href.size() < 2 || href[0] != '#' || depth > 6) return;
        const Node* target = findId(root, href.substr(1));
        if (!target) return;
        m = m.times({1, 0, 0, 1, length(n, "x", vw), length(n, "y", vh)});
        if (target->tag == "symbol" || target->tag == "svg") {
            ViewBox box = viewBox(*target);
            if (box.w > 0) {
                float w = length(n, "width", vw, box.w), h = length(n, "height", vh, box.h);
                float k = std::min(w / box.w, h / box.h);
                m = m.times({k, 0, 0, k, (w - box.w * k) / 2 - box.x * k, (h - box.h * k) / 2 - box.y * k});
            }
            Paint q = p;
            if (!style(*target, q)) return;
            for (const auto& c : target->children) element(*c, q, m);
        } else element(*target, p, m);
    }
};
}

SvgSize svgSize(const Node& svg, const Style& s, float avail) {
    ViewBox box = viewBox(svg);
    auto attr = [&](const char* name) {
        std::string v = svg.get(name);
        if (v.find('%') != std::string::npos) return 0.0f;
        float x = strtof(v.c_str(), nullptr);
        return std::isfinite(x) && x > 0 ? x : 0.0f;
    };
    float ratio = box.w > 0 ? box.h / box.w : 0;
    float w = s.width.set() ? s.width.resolve(avail) : attr("width");
    float h = s.height.unit == Len::Px ? s.height.v : attr("height");
    if (w <= 0 && h > 0 && ratio > 0) w = h / ratio;
    if (w <= 0) {
        // Sans taille : une petite icône suit le texte, un grand dessin prend la largeur.
        if (box.w > 0) w = box.w <= 48 ? std::min(box.w, s.size * 1.2f) : avail;
        else w = 0;
        if (s.maxWidth.set()) w = std::min(w, s.maxWidth.resolve(avail));
    }
    if (h <= 0) h = ratio > 0 ? w * ratio : w;
    if (s.maxWidth.set() && s.maxWidth.unit == Len::Px && w > s.maxWidth.v) { h *= s.maxWidth.v / w; w = s.maxWidth.v; }
    if (w > avail && w > 0) { h *= avail / w; w = avail; }
    if (!std::isfinite(w) || !std::isfinite(h) || w < 0 || h < 0) return {};
    return {std::floor(w), std::floor(std::min(h, 600.0f))};
}

static SvgSource source(const Node& svg, const Node& root, const StyleSheet& css, const Style& s, float w, float h,
                        bool authorStyles, std::vector<const Node*>* picked) {
    Drawer d{root, css, authorStyles, 0, 0, {}, {}, {}, 0, picked};
    ViewBox box = viewBox(svg);
    if (box.w <= 0) box = {0, 0, w, h};
    d.vw = box.w;
    d.vh = box.h;
    Matrix m;
    float sx = w / box.w, sy = h / box.h;
    std::string keep = text::lower(svg.get("preserveaspectratio"));
    if (keep != "none") sx = sy = keep.find("slice") != std::string::npos ? std::max(sx, sy) : std::min(sx, sy);
    m.a = sx;
    m.d = sy;
    m.e = (w - box.w * sx) / 2 - box.x * sx;
    m.f = (h - box.h * sy) / 2 - box.y * sy;
    Paint p;
    p.color = s.color ? s.color : 0x808080ff;
    p.vars = s.vars;
    p.fontSize = s.size;
    p.bold = s.bold;
    if (!d.style(svg, p)) return {};
    for (const auto& c : svg.children) d.element(*c, p, m);
    char head[128];
    snprintf(head, sizeof head, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\">", int(w), int(h));
    d.out.shapes = head + (d.defs.empty() ? "" : "<defs>" + d.defs + "</defs>") + d.out.shapes + "</svg>";
    return std::move(d.out);
}

SvgSource svgSource(const Node& svg, const Node& root, const StyleSheet& css, const Style& s, float w, float h,
                    bool authorStyles) {
    return source(svg, root, css, s, w, h, authorStyles, nullptr);
}

// Nombre de tours d'un contour autour du point (courbes découpées en segments).
static int winding(const NSVGpath& path, float x, float y) {
    int turns = 0;
    auto edge = [&](float ax, float ay, float bx, float by) {
        if ((ay <= y) != (by <= y) && ax + (y - ay) / (by - ay) * (bx - ax) > x) turns += by > ay ? 1 : -1;
    };
    for (int i = 0; i + 3 < path.npts; i += 3) {
        const float* p = &path.pts[i * 2];
        float px = p[0], py = p[1];
        for (int k = 1; k <= 8; k++) {
            float t = k / 8.0f, u = 1 - t;
            float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, e = t * t * t;
            float qx = a * p[0] + b * p[2] + c * p[4] + e * p[6], qy = a * p[1] + b * p[3] + c * p[5] + e * p[7];
            edge(px, py, qx, qy);
            px = qx;
            py = qy;
        }
    }
    if (path.npts > 1) edge(path.pts[(path.npts - 1) * 2], path.pts[(path.npts - 1) * 2 + 1], path.pts[0], path.pts[1]);
    return turns;
}

const Node* svgPick(const Node& svg, const Node& root, const StyleSheet& css, const Style& style, float w, float h,
                    bool authorStyles, float x, float y) {
    std::vector<const Node*> nodes;
    SvgSource src = source(svg, root, css, style, w, h, authorStyles, &nodes);
    if (src.shapes.empty()) return nullptr;
    NSVGimage* parsed = nsvgParse(&src.shapes[0], "px", 96);
    if (!parsed) return nullptr;
    const Node* found = nullptr;
    // Le doigt n'est pas précis : sans forme sous le point, on regarde juste autour.
    const float around[9][2] = {{0, 0}, {-3, 0}, {3, 0}, {0, -3}, {0, 3}, {-3, -3}, {3, 3}, {-3, 3}, {3, -3}};
    for (int k = 0; k < 9 && !found; k++) {
        float px = x + around[k][0], py = y + around[k][1];
        for (NSVGshape* sh = parsed->shapes; sh; sh = sh->next) {  // la dernière est au-dessus
            if (px < sh->bounds[0] || px > sh->bounds[2] || py < sh->bounds[1] || py > sh->bounds[3] || !sh->id[0]) continue;
            int turns = 0;
            for (NSVGpath* p = sh->paths; p; p = p->next) turns += winding(*p, px, py);
            size_t index = strtoul(sh->id, nullptr, 10);
            if (turns && index < nodes.size()) found = nodes[index];
        }
    }
    nsvgDelete(parsed);
    return found;
}

std::shared_ptr<Image> svgRender(SvgSource src, int w, int h) {
    if (w < 1 || h < 1 || w > 512 || h > 1024) return nullptr;
    NSVGimage* parsed = nsvgParse(&src.shapes[0], "px", 96);  // modifie le texte
    if (!parsed) return nullptr;
    NSVGrasterizer* rast = nsvgCreateRasterizer();
    auto img = std::make_shared<Image>();
    if (rast) {
        img->w = img->naturalW = w;
        img->h = img->naturalH = h;
        img->rgba.assign(size_t(w) * h * 4, 0);
        nsvgRasterize(rast, parsed, 0, 0, 1, img->rgba.data(), w, h, w * 4);
        img->labels = std::move(src.labels);
        nsvgDeleteRasterizer(rast);
    }
    nsvgDelete(parsed);
    return rast ? img : nullptr;
}
