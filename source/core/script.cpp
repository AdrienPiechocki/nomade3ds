#include "log.hpp"
#include "script.hpp"
#include "script_dom.hpp"
#include "text.hpp"
#include "url.hpp"
#include "quickjs.h"
#include <cmath>
#include <algorithm>
#include <cstring>
#ifdef __3DS__
#include <3ds.h>
#else
#include <chrono>
#endif

namespace {
// Limites pour l'ancienne 3DS : processeur lent et peu de mémoire.
const size_t kMemory = 20 * 1024 * 1024;
const size_t kStack = 128 * 1024;  // le fil principal du .cia en a 256 Ko
// Calibré pour l'ancienne console, des dizaines de fois plus lente qu'un PC : un script
// coupé en plein travail laisse des graphiques vides et des menus sans effet.
uint64_t kLoadMs = 120000, kEventMs = 20000, kTickMs = 8000;
const size_t kMaxNodes = 60000;
const size_t kMaxFragment = 256 * 1024;
const int kMaxDepth = 120;

uint64_t nowMs() {
#ifdef __3DS__
    return osGetTime();
#else
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

// --- Sélecteurs CSS de querySelector ---------------------------------------
struct Simple {
    std::string tag, id;
    std::vector<std::string> classes;
    struct Attr { std::string name, value; char op; };
    std::vector<Attr> attrs;
    char combinator = 0;  // relation avec le précédent : ' ' ou '>'
};
using Chain = std::vector<Simple>;

bool nameChar(char c) { return isalnum((unsigned char)c) || c == '-' || c == '_' || (unsigned char)c >= 128; }

bool parseSelector(const std::string& s, std::vector<Chain>& out) {
    size_t i = 0, n = s.size();
    Chain chain;
    Simple cur;
    bool has = false;
    char pending = 0;
    auto name = [&] {
        std::string r;
        while (i < n && (nameChar(s[i]) || (s[i] == '\\' && i + 1 < n))) {
            if (s[i] == '\\') i++;
            r += s[i++];
        }
        return r;
    };
    auto push = [&] {
        if (!has) return;
        cur.combinator = chain.empty() ? 0 : pending ? pending : ' ';
        chain.push_back(cur);
        cur = Simple();
        has = false;
        pending = 0;
    };
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == '\n' || c == '\t') { push(); i++; }
        else if (c == '>') { push(); pending = '>'; i++; }
        else if (c == ',') {
            push();
            if (chain.empty()) return false;
            out.push_back(chain);
            chain.clear();
            i++;
        } else if (c == '#') { i++; cur.id = name(); has = true; }
        else if (c == '.') { i++; cur.classes.push_back(name()); has = true; }
        else if (c == '*') { i++; has = true; }
        else if (c == '[') {
            size_t e = s.find(']', i);
            if (e == std::string::npos) return false;
            std::string body = s.substr(i + 1, e - i - 1);
            size_t eq = body.find('=');
            Simple::Attr a{body, "", 0};
            if (eq != std::string::npos) {
                a.op = '=';
                size_t k = eq;
                if (k && strchr("^$*~", body[k - 1])) a.op = body[--k];
                a.name = body.substr(0, k);
                a.value = text::trim(body.substr(eq + 1));
                if (a.value.size() > 1 && (a.value[0] == '"' || a.value[0] == '\''))
                    a.value = a.value.substr(1, a.value.size() - 2);
            }
            a.name = text::lower(text::trim(a.name));
            cur.attrs.push_back(a);
            has = true;
            i = e + 1;
        } else if (nameChar(c)) { cur.tag = text::lower(name()); has = true; }
        else return false;  // pseudo-classes et autres combinateurs : non pris en charge
    }
    push();
    if (chain.empty()) return false;
    out.push_back(chain);
    return true;
}

bool hasClass(const Node& n, const std::string& c) {
    const std::string* a = n.attr("class");
    if (!a) return false;
    size_t i = 0;
    while ((i = a->find(c, i)) != std::string::npos) {
        bool start = i == 0 || isspace((unsigned char)(*a)[i - 1]);
        bool end = i + c.size() == a->size() || isspace((unsigned char)(*a)[i + c.size()]);
        if (start && end) return true;
        i += c.size();
    }
    return false;
}

bool matchSimple(const Simple& s, const Node& n) {
    if (n.isText() || n.tag[0] == '#') return false;
    if (!s.tag.empty() && n.tag != s.tag) return false;
    if (!s.id.empty() && n.get("id") != s.id) return false;
    for (const auto& c : s.classes) if (!hasClass(n, c)) return false;
    for (const auto& a : s.attrs) {
        const std::string* v = n.attr(a.name.c_str());
        if (!v) return false;
        if (a.op == '=' && *v != a.value) return false;
        if (a.op == '^' && v->compare(0, a.value.size(), a.value) != 0) return false;
        if (a.op == '$' && (v->size() < a.value.size() || v->compare(v->size() - a.value.size(), a.value.size(), a.value))) return false;
        if (a.op == '*' && v->find(a.value) == std::string::npos) return false;
        if (a.op == '~' && (" " + *v + " ").find(" " + a.value + " ") == std::string::npos) return false;
    }
    return true;
}

bool matchChain(const Chain& c, int k, const Node& n) {
    if (!matchSimple(c[k], n)) return false;
    if (k == 0) return true;
    for (const Node* p = n.parent; p; p = p->parent) {
        if (matchChain(c, k - 1, *p)) return true;
        if (c[k].combinator == '>') break;
    }
    return false;
}

int depthOf(const Node* n) {
    int d = 0;
    for (; n; n = n->parent) d++;
    return d;
}
int heightOf(const Node& n) {
    int h = 0;
    for (const auto& c : n.children) h = std::max(h, heightOf(*c));
    return h + 1;
}
size_t countOf(const Node& n) {
    size_t s = 1;
    for (const auto& c : n.children) s += countOf(*c);
    return s;
}

void serialize(const Node& n, std::string& out) {
    if (out.size() > kMaxFragment) return;
    if (n.isText()) {
        const Node* p = n.parent;
        out += p && (p->tag == "script" || p->tag == "style") ? n.text : text::escapeHtml(n.text);
        return;
    }
    out += '<' + n.tag;
    for (const auto& a : n.attrs) out += ' ' + a.first + "=\"" + text::escapeHtml(a.second) + '"';
    out += '>';
    for (const char* v : {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"})
        if (n.tag == v) return;
    for (const auto& c : n.children) serialize(*c, out);
    out += "</" + n.tag + '>';
}
}

struct Script::Impl {
    Document& d;
    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;
    std::vector<Node*> nodes;
    std::unordered_map<const Node*, int> ids;
    size_t created = 0;
    uint64_t deadline = 0, nextTick = 0;
    const std::atomic<bool>* cancel = nullptr;
    Fetcher fetcher;
    bool expired = false, dirty = false;
    std::vector<const Node*> drawings;  // dessins SVG seuls touchés
    std::vector<Script::TextChange> texts;
    float scroll = 0, wanted = -1;

    // Remplace un mot par un autre sans remettre la page en forme. Faux : cas général.
    bool retext(Node* element, const std::string& v) {
        if (!element || element->children.size() != 1 || !element->children[0]->isText() || control(element)) return false;
        // Les textes d'un dessin font partie de son tracé.
        for (const Node* p = element; p; p = p->parent)
            if (p->tag == "svg") return false;
        // Les libellés des menus et des boutons sont recopiés : il faut les relire.
        if (element->tag == "option" || (element->parent && control(element->parent))) return false;
        std::string& old = element->children[0]->text;
        if (old == v) return true;
        auto word = [](const std::string& s) { return !s.empty() && s.find_first_of(" \t\r\n") == std::string::npos; };
        if (!word(old) || !word(v) || texts.size() >= 64) return false;
        texts.push_back({element, old, v});
        old = v;
        return true;
    }
    int errors = 0;
    std::string error, navigation, message;
    Node* current = nullptr;  // script en cours, pour document.write
    Node* written = nullptr;  // dernier nœud écrit après lui

    explicit Impl(Document& doc) : d(doc) {}

    int id(Node* n) {
        if (!n) return -1;
        auto it = ids.find(n);
        if (it != ids.end()) return it->second;
        nodes.push_back(n);
        return ids[n] = nodes.size() - 1;
    }

    Control* control(const Node* n) {
        auto it = d.controlIndex.find(n);
        return it == d.controlIndex.end() ? nullptr : &d.controls[it->second];
    }

    // Retire le nœud de son propriétaire actuel (parent ou réserve).
    std::unique_ptr<Node> take(Node* n) {
        auto& list = n->parent ? n->parent->children : d.detached;
        for (size_t i = 0; i < list.size(); i++)
            if (list[i].get() == n) {
                std::unique_ptr<Node> u = std::move(list[i]);
                list.erase(list.begin() + i);
                u->parent = nullptr;
                return u;
            }
        return nullptr;
    }

    // Le contenu de « container » a changé. Dans un dessin, seul ce dessin est à refaire.
    void changed(const Node* container) {
        for (const Node* p = container; p; p = p->parent)
            if (p->tag == "svg") {
                for (const Node* n : drawings)
                    if (n == p) return;
                drawings.push_back(p);
                return;
            }
        dirty = true;
    }

    // Les nœuds retirés sont gardés : JavaScript peut encore les tenir.
    void detach(Node* n) {
        if (!n->parent) return;
        const Node* parent = n->parent;
        std::unique_ptr<Node> u = take(n);
        if (u) d.detached.push_back(std::move(u));
        changed(parent);
    }

    bool insert(Node* parent, Node* child, Node* before) {
        if (parent->isText() || child == d.dom.get()) return false;
        for (Node* p = parent; p; p = p->parent)
            if (p == child) return false;
        if (depthOf(parent) + heightOf(*child) > kMaxDepth) return false;
        if (before == child) return true;
        const Node* from = child->parent;
        std::unique_ptr<Node> u = take(child);
        if (!u) return false;
        if (from) changed(from);
        size_t at = parent->children.size();
        for (size_t i = 0; before && i < parent->children.size(); i++)
            if (parent->children[i].get() == before) at = i;
        u->parent = parent;
        parent->children.insert(parent->children.begin() + at, std::move(u));
        changed(parent);
        return true;
    }

    Node* make(const std::string& tag, const std::string& content) {
        if (created >= kMaxNodes) return nullptr;
        created++;
        std::unique_ptr<Node> n(new Node);
        n->tag = tag;
        n->text = content;
        Node* raw = n.get();
        d.detached.push_back(std::move(n));
        return raw;
    }

    void fragment(Node* parent, Node* before, const std::string& html, Node** last = nullptr) {
        if (html.size() > kMaxFragment) return;
        std::unique_ptr<Node> root = parseFragment(html);
        size_t count = countOf(*root);
        if (created + count > kMaxNodes) return;
        created += count;
        while (!root->children.empty()) {
            Node* c = root->children.front().get();
            std::unique_ptr<Node> u = std::move(root->children.front());
            root->children.erase(root->children.begin());
            u->parent = nullptr;
            d.detached.push_back(std::move(u));
            if (insert(parent, c, before) && last) *last = c;
        }
        changed(parent);
    }

    void clear(Node* n) {
        while (!n->children.empty()) detach(n->children.back().get());
    }

    void query(Node* root, const std::vector<Chain>& chains, bool all, std::vector<Node*>& out) {
        for (const auto& c : root->children) {
            if (c->isText()) continue;
            for (const Chain& chain : chains)
                if (matchChain(chain, chain.size() - 1, *c)) {
                    out.push_back(c.get());
                    break;
                }
            if (!all && !out.empty()) return;
            query(c.get(), chains, all, out);
            if (!all && !out.empty()) return;
        }
    }

    // --- Exécution --------------------------------------------------------
    static int interrupt(JSRuntime*, void* opaque) {
        Impl* s = static_cast<Impl*>(opaque);
        if (!s->expired && ((s->cancel && *s->cancel) || nowMs() > s->deadline)) {
            s->expired = true;
            logLine("script INTERROMPU (temps depasse)");
        }
        return s->expired;
    }

    void start(uint64_t budget) {
        // Le moteur passe du fil de chargement à celui de l'interface.
        JS_UpdateStackTop(rt);
        deadline = nowMs() + budget;
        expired = false;
    }

    void report() {
        JSValue e = JS_GetException(ctx);
        errors++;
        const char* s = JS_ToCString(ctx, e);
        if (s) {
            error = s;
            logLine("erreur script : " + error);
            JS_FreeCString(ctx, s);
        }
        JS_FreeValue(ctx, e);
    }

    void jobs() {
        JSContext* c;
        for (int i = 0; i < 1000 && !expired; i++) {
            int r = JS_ExecutePendingJob(rt, &c);
            if (r <= 0) {
                if (r < 0) report();
                break;
            }
        }
    }

    void run(const std::string& code, const char* name) {
        JSValue v = JS_Eval(ctx, code.c_str(), code.size(), name, JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(v)) report();
        JS_FreeValue(ctx, v);
        jobs();
    }

    // Appelle une fonction interne du prélude ; renvoie son résultat en entier.
    int call(const char* fn, int argc, JSValue* argv, int fallback) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue f = JS_GetPropertyStr(ctx, global, fn);
        JSValue r = JS_Call(ctx, f, global, argc, argv);
        int32_t out = fallback;
        if (JS_IsException(r)) report();
        else JS_ToInt32(ctx, &out, r);
        JS_FreeValue(ctx, r);
        JS_FreeValue(ctx, f);
        JS_FreeValue(ctx, global);
        for (int i = 0; i < argc; i++) JS_FreeValue(ctx, argv[i]);
        jobs();
        return out;
    }

    // --- Primitives du DOM --------------------------------------------------
    enum Op {
        kRoot, kTag, kText, kSetText, kParent, kChildren, kGet, kSet, kDel, kCreate, kCreateText, kClone,
        kInsert, kRemove, kHtml, kSetHtml, kInsertHtml, kQuery, kById, kValue, kSetValue, kChecked,
        kSetChecked, kWrite, kNavigate, kMessage, kResolve, kUrl, kTitle, kSetTitle, kJoin, kFetch, kCssVar, kScroll, kScrollTo, kRect, kCount
    };

    // Valeur d'une variable CSS vue par l'élément (thème de la page), pour getComputedStyle.
    std::string cssVar(const Node* n, const std::string& name, int depth) {
        for (; n && depth < 8; n = n->parent) {
            if (n->isText()) continue;
            StyleSheet::Decls decls;
            d.css.declarations(*n, decls);
            for (auto it = decls.rbegin(); it != decls.rend(); ++it) {
                if (it->first != name) continue;
                std::string v = text::trim(it->second);
                for (int i = 0; i < 8; i++) {  // var(--autre, secours)
                    size_t at = v.find("var(");
                    if (at == std::string::npos) break;
                    size_t end = at + 4, comma = 0;
                    for (int open = 0; end < v.size(); end++) {
                        if (v[end] == '(') open++;
                        else if (v[end] == ')' && open-- == 0) break;
                        else if (v[end] == ',' && !open && !comma) comma = end;
                    }
                    if (end >= v.size()) break;
                    std::string other = text::trim(v.substr(at + 4, (comma ? comma : end) - at - 4));
                    std::string value = cssVar(n, other, depth + 1);
                    if (value.empty() && comma) value = text::trim(v.substr(comma + 1, end - comma - 1));
                    v = v.substr(0, at) + value + v.substr(end + 1);
                    if (v.size() > 600) return "";
                }
                return v;
            }
        }
        return "";
    }

    static JSValue native(JSContext* c, JSValueConst, int argc, JSValueConst* argv, int op) {
        Impl& s = *static_cast<Impl*>(JS_GetContextOpaque(c));
        auto str = [&](int i) {
            std::string out;
            size_t len = 0;
            const char* p = i < argc ? JS_ToCStringLen(c, &len, argv[i]) : nullptr;
            if (p) {
                out.assign(p, len);
                JS_FreeCString(c, p);
            }
            return out;
        };
        auto num = [&](int i) {
            int32_t v = -1;
            if (i < argc && JS_ToInt32(c, &v, argv[i])) v = -1;
            return v;
        };
        auto node = [&](int i) -> Node* {
            int k = num(i);
            return k >= 0 && k < int(s.nodes.size()) ? s.nodes[k] : nullptr;
        };
        auto string = [&](const std::string& v) { return JS_NewStringLen(c, v.data(), v.size()); };
        auto integer = [&](int v) { return JS_NewInt32(c, v); };
        auto list = [&](const std::vector<Node*>& v) {
            JSValue a = JS_NewArray(c);
            for (size_t i = 0; i < v.size(); i++) JS_SetPropertyUint32(c, a, i, integer(s.id(v[i])));
            return a;
        };
        Node* n = nullptr;
        switch (op) {
        case kRoot: return integer(s.id(s.d.dom.get()));
        case kCreate: return integer(s.id(s.make(text::lower(str(0)), "")));
        case kCreateText: return integer(s.id(s.make("", str(0))));
        case kWrite:
            if (s.current && s.current->parent) {
                Node* parent = s.current->parent;
                Node* after = s.written ? s.written : s.current;
                Node* before = nullptr;
                for (size_t i = 0; i + 1 < parent->children.size(); i++)
                    if (parent->children[i].get() == after) before = parent->children[i + 1].get();
                s.fragment(parent, before, str(0), &s.written);
            }
            return JS_UNDEFINED;
        case kNavigate: {
            std::string u = url::resolve(s.d.url, str(0));
            if (url::isLoadable(u)) s.navigation = u;
            return JS_UNDEFINED;
        }
        case kMessage: s.message = str(0).substr(0, 300); return JS_UNDEFINED;
        case kResolve: return string(url::resolve(s.d.url, str(0)));
        case kUrl: return string(s.d.url);
        case kJoin: return string(url::resolve(str(0), str(1)));
        case kCssVar: {
            int32_t id = 0;
            if (argc < 2 || JS_ToInt32(c, &id, argv[0]) < 0) return string("");
            return string(s.cssVar(id >= 0 && id < int(s.nodes.size()) ? s.nodes[id] : nullptr, str(1), 0));
        }
        case kScroll: return JS_NewFloat64(c, s.scroll);
        case kScrollTo: {
            double y = 0;
            if (argc && JS_ToFloat64(c, &y, argv[0]) == 0 && y == y)
                s.wanted = float(std::max(0.0, std::min(y, 1e6)));
            return JS_UNDEFINED;
        }
        case kRect: {  // « haut,hauteur » dans la page
            int32_t id = 0;
            if (argc < 1 || JS_ToInt32(c, &id, argv[0]) < 0 || id < 0 || id >= int(s.nodes.size())) return string("");
            auto box = s.d.boxes.find(s.nodes[id]);
            if (box == s.d.boxes.end()) return string("");
            const Document::Box& b = box->second;
            return string(std::to_string(b.top) + "," + std::to_string(b.bottom - b.top) + "," +
                          std::to_string(b.left) + "," + std::to_string(b.right - b.left));
        }
        case kFetch: {
            Fetched f;
            uint64_t before = nowMs();
            bool ok = s.fetcher && s.fetcher(url::resolve(s.d.url, str(0)), f);
            s.deadline += nowMs() - before;  // l'attente du réseau n'est pas du calcul
            if (!ok) return JS_NULL;
            JSValue a = JS_NewArray(c);
            JS_SetPropertyUint32(c, a, 0, integer(f.status));
            JS_SetPropertyUint32(c, a, 1, string(f.url));
            JS_SetPropertyUint32(c, a, 2, string(f.type));
            JS_SetPropertyUint32(c, a, 3, string(f.body));
            return a;
        }
        case kTitle: return string(s.d.title);
        case kSetTitle: s.d.title = str(0).substr(0, 300); return JS_UNDEFINED;
        case kById: {
            std::string wanted = str(0);
            std::vector<Node*> todo{s.d.dom.get()};
            while (!todo.empty()) {
                Node* x = todo.back();
                todo.pop_back();
                if (!x->isText() && x->get("id") == wanted) return integer(s.id(x));
                for (size_t i = x->children.size(); i--;) todo.push_back(x->children[i].get());
            }
            return integer(-1);
        }
        default: n = node(0);
        }
        if (!n) return JS_ThrowTypeError(c, "element absent");
        switch (op) {
        case kTag: return string(n->tag);
        case kText: return string(n->textContent());
        case kSetText:
            if (s.retext(n->isText() ? n->parent : n, str(1))) return JS_UNDEFINED;
            if (n->isText()) {
                n->text = str(1);
                s.changed(n->parent);
            } else {
                std::string v = str(1);
                s.clear(n);
                if (!v.empty())
                    if (Node* t = s.make("", v)) s.insert(n, t, nullptr);
                if (Control* k = s.control(n)) {
                    if (k->type == ControlType::TextArea) k->value = v;
                    else if (n->tag == "button") k->label = v;
                }
                s.changed(n);
            }
            return JS_UNDEFINED;
        case kParent: return integer(s.id(n->parent));
        case kChildren: {
            std::vector<Node*> v;
            for (const auto& k : n->children) v.push_back(k.get());
            return list(v);
        }
        case kGet: {
            const std::string* a = n->attr(text::lower(str(1)).c_str());
            return a ? string(*a) : JS_NULL;
        }
        case kSet:
        case kDel: {
            std::string key = text::lower(str(1)), v = str(2);
            auto& attrs = n->attrs;
            size_t i = 0;
            while (i < attrs.size() && attrs[i].first != key) i++;
            if (op == kDel) {
                if (i == attrs.size()) return JS_UNDEFINED;
                attrs.erase(attrs.begin() + i);
            } else if (i < attrs.size()) {
                if (attrs[i].second == v) return JS_UNDEFINED;
                attrs[i].second = v;
            } else if (attrs.size() < 48) attrs.emplace_back(key, v);
            if (Control* k = s.control(n)) {
                if (key == "value") k->value = v;
                if (key == "checked") k->checked = op == kSet;
            }
            // La taille du dessin lui-même peut changer, sauf pour ses seules descriptions.
            s.changed(n->tag == "svg" && key.compare(0, 5, "aria-") == 0 ? n : n->parent);
            return JS_UNDEFINED;
        }
        case kClone: {
            bool deep = argc > 1 && JS_ToBool(c, argv[1]);
            Node* copy = s.make(n->tag, n->text);
            if (!copy) return integer(-1);
            copy->attrs = n->attrs;
            if (deep) {
                std::string inner;
                for (const auto& k : n->children) serialize(*k, inner);
                s.fragment(copy, nullptr, inner);
            }
            return integer(s.id(copy));
        }
        case kInsert: {
            Node* child = node(1);
            return JS_NewBool(c, child && s.insert(n, child, node(2)));
        }
        case kRemove: s.detach(n); return JS_UNDEFINED;
        case kHtml: {
            std::string out;
            for (const auto& k : n->children) serialize(*k, out);
            return string(out);
        }
        case kSetHtml:
            s.clear(n);
            s.fragment(n, nullptr, str(1));
            s.changed(n);
            return JS_UNDEFINED;
        case kInsertHtml: s.fragment(n, node(1), str(2)); return JS_UNDEFINED;
        case kQuery: {
            std::vector<Chain> chains;
            std::vector<Node*> out;
            if (parseSelector(str(1), chains)) s.query(n, chains, argc > 2 && JS_ToBool(c, argv[2]), out);
            return list(out);
        }
        case kValue: {
            Control* k = s.control(n);
            if (!k) return string(n->tag == "textarea" ? n->textContent() : n->get("value"));
            if (k->type == ControlType::Select)
                return string(k->options.empty() ? "" : k->options[k->selected].first);
            return string(k->value);
        }
        case kSetValue: {
            std::string v = str(1);
            if (Control* k = s.control(n)) {
                if (k->type == ControlType::Select) {
                    for (size_t i = 0; i < k->options.size(); i++)
                        if (k->options[i].first == v) k->selected = i;
                } else k->value = v;
                s.dirty = true;
            } else {
                JSValue args[3] = {JS_DupValue(c, argv[0]), JS_NewString(c, "value"), JS_DupValue(c, argv[1])};
                native(c, JS_UNDEFINED, 3, args, kSet);
                for (JSValue& a : args) JS_FreeValue(c, a);
            }
            return JS_UNDEFINED;
        }
        case kChecked: {
            Control* k = s.control(n);
            return JS_NewBool(c, k ? k->checked : n->attr("checked") != nullptr);
        }
        case kSetChecked:
            if (Control* k = s.control(n)) {
                k->checked = argc > 1 && JS_ToBool(c, argv[1]);
                s.dirty = true;
            }
            return JS_UNDEFINED;
        }
        return JS_UNDEFINED;
    }
};

void scriptTimeLimits(int load, int event, int tick) {
    kLoadMs = load;
    kEventMs = event;
    kTickMs = tick;
}

Script::Script(Document& d) : p_(new Impl(d)) {
    Impl& s = *p_;
    s.rt = JS_NewRuntime();
    if (!s.rt) return;
    JS_SetMemoryLimit(s.rt, kMemory);
    JS_SetMaxStackSize(s.rt, kStack);
    JS_SetInterruptHandler(s.rt, Impl::interrupt, &s);
    s.ctx = JS_NewContext(s.rt);
    if (!s.ctx) return;
    JS_SetContextOpaque(s.ctx, &s);
    s.start(kLoadMs);
    static const char* names[Impl::kCount] = {
        "root", "tag", "text", "setText", "parent", "children", "get", "set", "del", "create", "createText",
        "clone", "insert", "remove", "html", "setHtml", "insertHtml", "query", "byId", "value", "setValue",
        "checked", "setChecked", "write", "navigate", "message", "resolve", "url", "title", "setTitle", "join", "fetch", "cssVar", "scroll", "scrollTo", "rect"};
    JSValue global = JS_GetGlobalObject(s.ctx);
    JSValue dom = JS_NewObject(s.ctx);
    for (int i = 0; i < Impl::kCount; i++)
        JS_SetPropertyStr(s.ctx, dom, names[i], JS_NewCFunctionMagic(s.ctx, Impl::native, names[i], 3, JS_CFUNC_generic_magic, i));
    JS_SetPropertyStr(s.ctx, global, "__dom", dom);
    JS_FreeValue(s.ctx, global);
    s.run(kScriptPrelude, "prelude");
}

Script::~Script() {
    if (p_->ctx) {
        JS_UpdateStackTop(p_->rt);
        JS_FreeContext(p_->ctx);
    }
    if (p_->rt) JS_FreeRuntime(p_->rt);
}

void Script::load(const std::vector<std::pair<Node*, std::string>>& code, const std::atomic<bool>* cancel,
                  const Fetcher& fetcher) {
    Impl& s = *p_;
    if (!s.ctx) return;
    s.cancel = cancel;
    s.fetcher = fetcher;
    s.start(kLoadMs);
    for (const auto& c : code) {
        if (s.expired) break;
        s.current = c.first;
        s.written = nullptr;
        s.run(c.second, "script");
    }
    s.current = nullptr;
    if (!s.expired) s.call("__ready", 0, nullptr, 0);
    JS_RunGC(s.rt);  // rend ce qui n'a servi qu'au chargement
    s.wanted = -1;       // la page s'ouvre toujours en haut
    s.texts.clear();
    s.cancel = nullptr;  // n'existe plus une fois la page chargée
    s.fetcher = nullptr;
}

bool Script::event(const Node* n, const char* type) {
    Impl& s = *p_;
    if (!s.ctx || !n) return true;
    s.start(kEventMs);
    JSValue args[2] = {JS_NewInt32(s.ctx, s.id(const_cast<Node*>(n))), JS_NewString(s.ctx, type)};
    return s.call("__dispatch", 2, args, 1) != 0;
}

int Script::clickable(const Node* n) {
    Impl& s = *p_;
    if (!s.ctx || !n) return 0;
    s.start(kTickMs);
    JSValue args[1] = {JS_NewInt32(s.ctx, s.id(const_cast<Node*>(n)))};
    return s.call("__clickable", 1, args, 0);
}

bool Script::draggable(const Node* n) {
    Impl& s = *p_;
    if (!s.ctx || !n) return false;
    s.start(kTickMs);
    JSValue args[1] = {JS_NewInt32(s.ctx, s.id(const_cast<Node*>(n)))};
    return s.call("__draggable", 1, args, 0) != 0;
}

void Script::pointer(const Node* n, const char* type, float x, float y) {
    Impl& s = *p_;
    if (!s.ctx || !n) return;
    s.start(kEventMs);
    JSValue args[4] = {JS_NewInt32(s.ctx, s.id(const_cast<Node*>(n))), JS_NewString(s.ctx, type),
                       JS_NewFloat64(s.ctx, x), JS_NewFloat64(s.ctx, y)};
    s.call("__pointer", 4, args, 0);
}

bool Script::tap(const Node* n, float x, float y) {
    Impl& s = *p_;
    if (!s.ctx || !n) return true;
    s.start(kEventMs);
    JSValue args[3] = {JS_NewInt32(s.ctx, s.id(const_cast<Node*>(n))), JS_NewFloat64(s.ctx, x), JS_NewFloat64(s.ctx, y)};
    return s.call("__tap", 3, args, 1) != 0;
}

void Script::eval(const std::string& code) {
    Impl& s = *p_;
    if (!s.ctx) return;
    s.start(kEventMs);
    s.run(code, "lien");
}

void Script::tick() {
    Impl& s = *p_;
    if (!s.ctx || nowMs() < s.nextTick) return;
    s.start(kTickMs);
    int wait = s.call("__tick", 0, nullptr, -1);
    s.nextTick = nowMs() + (wait < 0 ? 200 : std::max(wait, 30));
}

std::vector<Script::TextChange> Script::takeTextChanges() {
    std::vector<TextChange> v;
    v.swap(p_->texts);
    return v;
}

void Script::setScroll(float y) { p_->scroll = y; }

float Script::takeScroll() {
    float y = p_->wanted;
    p_->wanted = -1;
    return y >= 0 && std::fabs(y - p_->scroll) > 1 ? y : -1;
}

std::vector<const Node*> Script::takeDirtyDrawings() {
    std::vector<const Node*> d;
    d.swap(p_->drawings);
    return d;
}
bool Script::takeDirty() {
    bool d = p_->dirty;
    p_->dirty = false;
    return d;
}
std::string Script::takeNavigation() {
    std::string s;
    s.swap(p_->navigation);
    return s;
}
std::string Script::takeMessage() {
    std::string s;
    s.swap(p_->message);
    return s;
}
int Script::errors() const { return p_->errors; }
std::string Script::lastError() const { return p_->error; }
