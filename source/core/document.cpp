#include "lang.hpp"
#include "document.hpp"
#include "text.hpp"
#include "url.hpp"
#include <cstdlib>

namespace {
const size_t kMaxImages = 32;
const size_t kMaxControls = 200;

std::string collapse(const std::string& s) {
    std::string o;
    bool space = false;
    for (char c : s) {
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f') space = !o.empty();
        else { if (space) o += ' '; space = false; o += c; }
    }
    return o;
}

// Du texte ou une image à montrer ? Les dessins SVG ne sont pas affichés.
bool hasContent(const Node& n) {
    if (n.isText()) return n.text.find_first_not_of(" \t\r\n\f") != std::string::npos;
    if (n.tag == "svg" || n.tag == "style" || n.tag == "script") return false;
    if (n.tag == "img" || n.tag == "input") return true;
    for (const auto& c : n.children)
        if (hasContent(*c)) return true;
    return false;
}

struct Collector {
    Document& d;
    std::map<std::string, int> imageByUrl;
    std::string base;

    void walk(const Node& n, int form) {
        if (n.isText()) return;
        const std::string& t = n.tag;
        // Lien fait d'un seul dessin (logo, icône) : son libellé le remplace.
        if (t == "a" && n.attr("aria-label") && !hasContent(n)) {
            Node& link = const_cast<Node&>(n);  // la page nous appartient
            std::unique_ptr<Node> label(new Node);
            label->text = n.get("aria-label");
            label->parent = &link;
            link.children.push_back(std::move(label));
        }
        if (t == "title" && d.title.empty()) d.title = collapse(n.textContent());
        else if (t == "base" && n.attr("href")) base = url::resolve(base, n.get("href"));
        else if (t == "form") {
            Form f;
            f.action = url::resolve(base, n.get("action"));
            f.post = text::lower(n.get("method")) == "post";
            form = d.forms.size();
            d.forms.push_back(f);
        } else if (t == "img") image(n);
        else if ((t == "input" || t == "button" || t == "select" || t == "textarea") &&
                 d.controls.size() < kMaxControls) control(n, form);
        for (const auto& c : n.children) walk(*c, form);
    }

    void image(const Node& n) {
        // Les chargements différés par JS gardent la vraie adresse dans data-src.
        std::string src = n.get("data-src");
        if (src.empty()) src = n.get("src");
        if (src.empty() || text::startsWith(src, "data:")) return;
        std::string u = url::resolve(base, src);
        if (!url::isLoadable(u)) return;
        // Les pixels de suivi ne sont pas téléchargés.
        if (n.get("width") == "1" && n.get("height") == "1") return;
        auto it = imageByUrl.find(u);
        if (it == imageByUrl.end()) {
            if (d.images.size() >= kMaxImages) return;
            it = imageByUrl.emplace(u, int(d.images.size())).first;
            d.images.push_back({u, nullptr});
        }
        d.imageIndex[&n] = it->second;
    }

    void control(const Node& n, int form) {
        Control c;
        c.node = &n;
        c.form = form;
        c.name = n.get("name");
        c.value = n.get("value");
        std::string type = text::lower(n.get("type"));
        if (n.tag == "select") {
            c.type = ControlType::Select;
            options(n, c);
        } else if (n.tag == "textarea") {
            c.type = ControlType::TextArea;
            c.value = n.textContent();
        } else if (n.tag == "button") {
            c.type = type.empty() || type == "submit" ? ControlType::Submit : ControlType::Button;
            c.label = collapse(n.textContent());
            if (c.label.empty()) c.label = n.get("aria-label");
            if (c.label.empty()) c.label = "OK";
        } else if (type == "checkbox" || type == "radio") {
            c.type = type == "radio" ? ControlType::Radio : ControlType::Checkbox;
            c.checked = n.attr("checked") != nullptr;
            if (!n.attr("value")) c.value = "on";
        } else if (type == "submit" || type == "image") {
            c.type = ControlType::Submit;
            c.label = !c.value.empty() ? c.value : !n.get("alt").empty() ? n.get("alt") : "OK";
        } else if (type == "button" || type == "reset" || type == "file") {
            c.type = ControlType::Button;
            c.label = type == "file" ? tr("Fichier", "File") : c.value;
        } else if (type == "hidden") c.type = ControlType::Hidden;
        else if (type == "password") c.type = ControlType::Password;
        else {
            c.type = ControlType::Text;
            c.label = n.get("placeholder");
        }
        d.controlIndex[&n] = d.controls.size();
        d.controls.push_back(std::move(c));
    }

    void options(const Node& n, Control& c) {
        for (const auto& k : n.children) {
            if (k->tag == "option") {
                std::string label = collapse(k->textContent());
                const std::string* v = k->attr("value");
                if (k->attr("selected")) c.selected = c.options.size();
                c.options.emplace_back(v ? *v : label, label);
            } else if (k->tag == "optgroup") options(*k, c);
        }
    }
};
}

void Document::collect() {
    Collector c{*this, {}, url};
    // Les images déjà connues gardent leur rang : le chargement les désigne ainsi.
    for (size_t i = 0; i < images.size(); i++) c.imageByUrl.emplace(images[i].url, int(i));
    if (dom) c.walk(*dom, -1);
}

void Document::refresh() {
    std::vector<Control> old;
    old.swap(controls);
    controlIndex.clear();
    imageIndex.clear();
    forms.clear();
    styleCache.clear();
    collect();
    for (const Control& o : old) {
        auto it = controlIndex.find(o.node);
        if (it == controlIndex.end()) continue;
        Control& k = controls[it->second];
        if (k.type != o.type) continue;
        if (k.type != ControlType::Submit && k.type != ControlType::Button) k.value = o.value;
        k.checked = o.checked;
        if (o.selected < int(k.options.size())) k.selected = o.selected;
    }
}
