#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct Node {
    std::string tag;   // vide pour un nœud texte
    std::string text;  // contenu d'un nœud texte
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<std::unique_ptr<Node>> children;
    Node* parent = nullptr;

    bool isText() const { return tag.empty(); }
    const std::string* attr(const char* name) const {
        for (const auto& a : attrs) if (a.first == name) return &a.second;
        return nullptr;
    }
    std::string get(const char* name) const {
        const std::string* a = attr(name);
        return a ? *a : std::string();
    }
    // Texte de tous les descendants.
    std::string textContent() const {
        if (isText()) return text;
        std::string s;
        for (const auto& c : children) s += c->textContent();
        return s;
    }
};

// Analyseur HTML tolérant. La racine a le tag "#document".
std::unique_ptr<Node> parseHtml(const std::string& html);
