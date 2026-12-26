// Dessins SVG : les couleurs et épaisseurs viennent du CSS de la page, les formes sont
// tracées par nanosvg et les textes écrits par-dessus avec la police de la console.
#pragma once
#include "css.hpp"
#include "image.hpp"
#include <unordered_map>

struct SvgSize { float w = 0, h = 0; };
// Place que prend le dessin dans une ligne large de avail pixels.
SvgSize svgSize(const Node& svg, const Style& style, float avail);

struct SvgSource {
    std::string shapes;              // formes à plat, en pixels
    std::vector<ImageLabel> labels;  // textes à écrire par-dessus
};
// root : la page, pour les références <use href="#...">.
SvgSource svgSource(const Node& svg, const Node& root, const StyleSheet& css, const Style& style, float w, float h,
                    bool authorStyles);
// Forme du dessin située au point (x, y), pour les cartes et graphiques cliquables.
const Node* svgPick(const Node& svg, const Node& root, const StyleSheet& css, const Style& style, float w, float h,
                    bool authorStyles, float x, float y);
std::shared_ptr<Image> svgRender(SvgSource src, int w, int h);
