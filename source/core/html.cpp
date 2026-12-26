#include "dom.hpp"
#include "text.hpp"
#include <cctype>
#include <cstring>

namespace {
const int kMaxDepth = 120;      // borne la récursion du style et de la mise en page
const int kMaxNodes = 40000;    // borne la mémoire sur 3DS

bool in(const std::string& t, std::initializer_list<const char*> list) {
    for (const char* s : list) if (t == s) return true;
    return false;
}
bool isVoid(const std::string& t) {
    return in(t, {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta",
                  "source", "track", "wbr", "param"});
}
bool closesP(const std::string& t) {
    return in(t, {"address", "article", "aside", "blockquote", "div", "dl", "fieldset", "footer",
                  "form", "h1", "h2", "h3", "h4", "h5", "h6", "header", "hr", "main", "nav", "ol",
                  "p", "pre", "section", "table", "ul"});
}
bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }

class Parser {
public:
    Parser(const std::string& s, bool scripts, bool fragment) : s_(s), scripts_(scripts), fragment_(fragment) {}

    std::unique_ptr<Node> run() {
        std::unique_ptr<Node> root(new Node);
        root->tag = "#document";
        cur_ = root.get();
        size_t i = 0, n = s_.size();
        while (i < n && count_ < kMaxNodes) {
            if (s_[i] != '<') {
                size_t j = s_.find('<', i);
                if (j == std::string::npos) j = n;
                addText(s_.substr(i, j - i));
                i = j;
            } else if (s_.compare(i, 4, "<!--") == 0) {
                size_t j = s_.find("-->", i + 4);
                i = j == std::string::npos ? n : j + 3;
            } else if (i + 1 < n && (s_[i + 1] == '!' || s_[i + 1] == '?')) {
                size_t j = s_.find('>', i);
                i = j == std::string::npos ? n : j + 1;
            } else if (i + 1 < n && s_[i + 1] == '/') {
                size_t j = s_.find('>', i);
                if (j == std::string::npos) break;
                size_t k = i + 2;
                while (k < j && !isSpace(s_[k])) k++;
                close(text::lower(s_.substr(i + 2, k - i - 2)));
                i = j + 1;
            } else if (i + 1 < n && isalpha((unsigned char)s_[i + 1])) {
                i = openTag(i + 1);
            } else {
                addText("<");
                i++;
            }
        }
        if (!fragment_) addImplied(*root);
        return root;
    }

private:
    // Comme un navigateur : <html> et <body> existent même s'ils sont omis,
    // sinon les règles « body », « html » et « :root » ne s'appliquent pas.
    static std::unique_ptr<Node> wrap(Node& parent, const char* tag) {
        std::unique_ptr<Node> el(new Node);
        el->tag = tag;
        el->children = std::move(parent.children);
        parent.children.clear();
        for (auto& c : el->children) c->parent = el.get();
        el->parent = &parent;
        return el;
    }
    static void addImplied(Node& root) {
        Node* html = nullptr;
        for (auto& c : root.children) if (c->tag == "html") html = c.get();
        if (!html) {
            root.children.push_back(wrap(root, "html"));
            html = root.children.back().get();
        }
        for (auto& c : html->children) if (c->tag == "body") return;
        html->children.push_back(wrap(*html, "body"));
    }

    size_t openTag(size_t i) {
        size_t n = s_.size(), j = i;
        while (j < n && !isSpace(s_[j]) && s_[j] != '>' && s_[j] != '/') j++;
        std::unique_ptr<Node> el(new Node);
        el->tag = text::lower(s_.substr(i, j - i));
        bool selfClose = false;
        while (j < n && s_[j] != '>') {
            if (isSpace(s_[j])) { j++; continue; }
            if (s_[j] == '/') { selfClose = true; j++; continue; }
            selfClose = false;
            size_t k = j + 1;
            while (k < n && !isSpace(s_[k]) && s_[k] != '=' && s_[k] != '>' && s_[k] != '/') k++;
            std::string name = text::lower(s_.substr(j, k - j)), value;
            j = k;
            while (j < n && isSpace(s_[j])) j++;
            if (j < n && s_[j] == '=') {
                j++;
                while (j < n && isSpace(s_[j])) j++;
                if (j < n && (s_[j] == '"' || s_[j] == '\'')) {
                    size_t e = s_.find(s_[j], j + 1);
                    if (e == std::string::npos) e = n;
                    value = s_.substr(j + 1, e - j - 1);
                    j = e < n ? e + 1 : n;
                } else {
                    size_t e = j;
                    while (e < n && !isSpace(s_[e]) && s_[e] != '>') e++;
                    value = s_.substr(j, e - j);
                    j = e;
                }
            }
            if (el->attrs.size() < 24) el->attrs.emplace_back(name, text::decodeEntities(value));
        }
        if (j < n) j++;
        std::string tag = el->tag;
        implicitClose(tag);
        Node* raw = append(std::move(el));
        // Les scripts remplissent les dessins SVG : on les garde quand ils tournent.
        if (in(tag, {"script", "style", "textarea", "title", "iframe", "template"}) || (tag == "svg" && !scripts_) ||
            (scripts_ && tag == "noscript")) {
            if (selfClose) return j;
            std::string end = "</" + tag;
            size_t e = j;
            for (;; e++) {
                e = s_.find("</", e);
                if (e == std::string::npos) { e = n; break; }
                if (text::lower(s_.substr(e, end.size())) == end) break;
            }
            // Le contenu des scripts, SVG et gabarits ne sert à rien ici.
            if (tag == "style" || tag == "textarea" || tag == "title" || (scripts_ && tag == "script")) {
                std::unique_ptr<Node> t(new Node);
                t->text = s_.substr(j, e - j);
                if (tag != "style" && tag != "script") t->text = text::decodeEntities(t->text);
                t->parent = raw;
                raw->children.push_back(std::move(t));
                count_++;
            }
            size_t close = e < n ? s_.find('>', e) : std::string::npos;
            return close == std::string::npos ? n : close + 1;
        }
        if (!isVoid(tag) && !selfClose && depth_ < kMaxDepth) { cur_ = raw; depth_++; }
        return j;
    }

    Node* append(std::unique_ptr<Node> node) {
        node->parent = cur_;
        Node* raw = node.get();
        cur_->children.push_back(std::move(node));
        count_++;
        return raw;
    }

    void addText(const std::string& t) {
        if (!cur_->children.empty() && cur_->children.back()->isText()) {
            cur_->children.back()->text += text::decodeEntities(t);
            return;
        }
        std::unique_ptr<Node> node(new Node);
        node->text = text::decodeEntities(t);
        append(std::move(node));
    }

    void popTo(Node* target) {
        for (Node* p = cur_; p != target; p = p->parent) depth_--;
        cur_ = target;
    }

    // Ferme le plus proche ancêtre de la liste, sans franchir les bornes données.
    void closeNearest(std::initializer_list<const char*> tags, std::initializer_list<const char*> stop) {
        for (Node* p = cur_; p && p->parent; p = p->parent) {
            if (in(p->tag, tags)) { popTo(p->parent); return; }
            if (in(p->tag, stop)) return;
        }
    }

    void implicitClose(const std::string& t) {
        if (closesP(t)) closeNearest({"p"}, {"div", "td", "li", "body", "button"});
        if (t == "li") closeNearest({"li"}, {"ul", "ol", "table"});
        else if (t == "dt" || t == "dd") closeNearest({"dt", "dd"}, {"dl"});
        else if (t == "tr") closeNearest({"tr"}, {"table"});
        else if (t == "td" || t == "th") closeNearest({"td", "th"}, {"tr", "table"});
        else if (t == "option") closeNearest({"option"}, {"select"});
        else if (t == "a") closeNearest({"a"}, {"div", "td", "li", "table", "body"});
    }

    void close(const std::string& t) {
        for (Node* p = cur_; p && p->parent; p = p->parent) {
            if (p->tag == t) { popTo(p->parent); return; }
            // Une fermeture égarée ne doit pas sortir d'un tableau.
            if (p->tag == "table" && t != "table") return;
        }
        if (t == "p") { std::unique_ptr<Node> el(new Node); el->tag = "p"; append(std::move(el)); }
        else if (t == "br") { std::unique_ptr<Node> el(new Node); el->tag = "br"; append(std::move(el)); }
    }

    const std::string& s_;
    bool scripts_, fragment_;
    Node* cur_ = nullptr;
    int depth_ = 0;
    int count_ = 0;
};
}

std::unique_ptr<Node> parseHtml(const std::string& html, bool scripts) { return Parser(html, scripts, false).run(); }
std::unique_ptr<Node> parseFragment(const std::string& html) { return Parser(html, true, true).run(); }
