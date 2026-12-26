// Sous-ensemble de CSS : assez pour masquer, colorer et dimensionner le texte.
#pragma once
#include "dom.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>

using Color = uint32_t;  // 0xRRGGBBAA ; alpha nul = aucune

enum class Display : uint8_t { Inline, Block, ListItem, InlineBlock, Table, Row, Cell, None };
enum class Align : uint8_t { Left, Center, Right };

// Longueur dont le pourcentage n'est résolu qu'à la mise en page.
struct Len {
    enum Unit : uint8_t { Unset, Px, Pct, Auto };
    float v = 0;
    Unit unit = Unset;
    bool set() const { return unit == Px || unit == Pct; }
    float resolve(float base) const { return unit == Pct ? base * v / 100 : unit == Px ? v : 0; }
};

// Variables CSS (--nom), chaînées pour ne pas recopier celles des ancêtres.
struct Vars {
    std::unordered_map<std::string, std::string> own;
    std::shared_ptr<const Vars> parent;
};

enum class Layout : uint8_t { Flow, Flex, Grid };
enum class Justify : uint8_t { Start, Center, End, Between, Around };
enum class ItemsAlign : uint8_t { Stretch, Start, Center, End };
enum class Transform : uint8_t { None, Upper, Lower };
enum { kSideTop, kSideRight, kSideBottom, kSideLeft };

struct Style {
    // Hérité
    Color color = 0;       // 0 : couleur du thème
    float size = 14;       // taille de police en pixels écran
    float lineHeight = 1.25f;
    Align align = Align::Left;
    Transform transform = Transform::None;
    bool bold = false, italic = false, underline = false, strike = false, mono = false;
    bool pre = false, noBullet = false;
    std::shared_ptr<const Vars> vars;
    // Propre à l'élément
    Display display = Display::Inline;
    Color background = 0;
    Len margin[4], padding[4];
    float border[4] = {0, 0, 0, 0};
    Color borderColor[4] = {0, 0, 0, 0};
    Len width, maxWidth, minWidth, height;
    bool absolute = false;    // hors du flux (position absolue)
    bool borderBox = false;
    bool contain = false;     // contient ses flottants (overflow, flow-root)
    int8_t floating = 0;      // -1 gauche, 1 droite
    bool clear = false;
    // Flex et grille
    Layout layout = Layout::Flow;
    bool column = false, wrap = false, reverse = false;
    Justify justify = Justify::Start;
    ItemsAlign items = ItemsAlign::Stretch;
    float rowGap = 0, colGap = 0, grow = 0;
    Len basis;
    int columns = 0;          // grille : nombre de colonnes fixe
    float columnMin = 0;      // grille : largeur minimale (auto-fill)
    int8_t span = 1;          // colonnes occupées dans une grille ; -1 : toutes
};

// [nom], [nom=valeur] et variantes ; op : 0 (présence), '=', '~', '|', '^', '$' ou '*'.
struct AttrTest { std::string name, value; char op = 0; };
struct Compound { std::string tag, id; std::vector<std::string> classes; std::vector<AttrTest> attrs; bool child = false; };
struct Rule {
    std::vector<Compound> chain;  // le dernier élément cible le nœud
    std::vector<std::pair<std::string, std::string>> decls;
    int weight = 0;
};

bool parseColor(const std::string& v, Color& out);

class StyleSheet {
public:
    void add(const std::string& css, int viewportWidth);
    Style compute(const Node& node, const Style& parent, float baseSize, bool authorStyles) const;
    size_t ruleCount() const { return rules_.size(); }
    // Déclarations qui s'appliquent à l'élément, de la plus faible à la plus forte.
    using Decls = std::vector<std::pair<std::string, std::string>>;
    void declarations(const Node& node, Decls& out) const;
    // Remplace les var(--nom).
    std::string resolve(const std::string& value, const Vars* vars) const;

private:
    void block(const std::string& css, size_t& i, int viewportWidth, int depth);
    bool matches(const Rule& r, const Node& node) const;
    std::vector<Rule> rules_;
    // Règles indexées par la clé la plus sélective de leur dernière partie.
    std::unordered_map<std::string, std::vector<uint32_t>> index_;
};

bool parseColor(const std::string& value, Color& out);
