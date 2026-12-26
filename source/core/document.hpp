// Une page chargée et sa mise en page.
#pragma once
#include "css.hpp"
#include "image.hpp"
#include <map>
#include <unordered_map>

// Mesure du texte, fournie par la plateforme.
struct FontMetrics {
    virtual ~FontMetrics() = default;
    virtual float width(const std::string& s, float size, bool bold, bool mono) const = 0;
};

enum class ItemType : uint8_t { Text, Rect, Image, Control };

struct Item {
    ItemType type = ItemType::Rect;
    float x = 0, y = 0, w = 0, h = 0;
    float size = 0;
    Color color = 0;  // 0 : couleur du thème
    bool bold = false, italic = false, underline = false, strike = false, mono = false;
    bool spaceBefore = false;
    bool overlay = false;  // bulle posée par-dessus la page
    int link = -1;    // index dans Document::links
    int ref = -1;     // contrôle ou image
    std::string text;
    const Node* node = nullptr;  // élément d'origine, pour les événements JavaScript
    std::shared_ptr<Image> drawing;  // dessin SVG (Image), à la place de ref
};

enum class ControlType : uint8_t { Text, Password, Checkbox, Radio, Submit, Button, Hidden, Select, TextArea };

struct Control {
    ControlType type = ControlType::Text;
    std::string name, value, label;
    std::vector<std::pair<std::string, std::string>> options;  // (valeur, libellé)
    int selected = 0;
    bool checked = false;
    int form = -1;
    const Node* node = nullptr;
};

struct Form { std::string action; bool post = false; };

struct ImageRef { std::string url; std::shared_ptr<Image> image; };

struct LayoutOptions {
    float width = 400;
    float baseSize = 14;
    bool authorStyles = true;
    bool showImages = true;
};

class Script;

struct Document {
    std::string url, title;
    std::unique_ptr<Node> dom;
    StyleSheet css;
    std::vector<std::string> links;
    std::vector<Control> controls;
    std::vector<Form> forms;
    std::vector<ImageRef> images;
    // Résultat de la mise en page
    std::vector<Item> items;
    std::map<std::string, float> anchors;
    // Haut et bas de chaque élément mis en forme, pour les scripts.
    struct Box { float top = 0, bottom = 0, left = 0, right = 0; };
    std::unordered_map<const Node*, Box> boxes;
    float height = 0, contentWidth = 400;
    Color background = 0;

    // Extrait formulaires, contrôles, images et titre. À appeler une fois.
    void collect();
    void layout(const LayoutOptions& opt, const FontMetrics& fm);
    // Retrace un dessin dont seul l'intérieur a changé. false : il faut remettre en page.
    bool redraw(const Node& svg);
    // Élément visé au point (x, y) de l'item : la forme précise dans un dessin SVG.
    const Node* pick(const Item& item, float x, float y) const;

    std::unordered_map<const Node*, int> controlIndex, imageIndex;
    // Dessins SVG déjà tracés, repris tant que leur contenu ne change pas.
    std::unordered_map<const Node*, std::pair<size_t, std::shared_ptr<Image>>> drawings;
    size_t drawingBytes = 0;  // mémoire vidéo qu'ils occupent
    // Styles calculés, réutilisés quand on remet en page (arrivée des images).
    std::unordered_map<const Node*, Style> styleCache;
    float styleBase = 0;
    bool styleAuthor = false;

    // Après une modification par JavaScript : relit contrôles et images.
    // Les champs gardent ce qui a été saisi.
    void refresh();
    // Nœuds retirés de la page mais encore tenus par les scripts.
    std::vector<std::unique_ptr<Node>> detached;
    LayoutOptions laidOut_;  // réglages de la dernière mise en page
    const FontMetrics* metrics_ = nullptr;
    std::shared_ptr<Script> script;  // en dernier : détruit avant la page
};
