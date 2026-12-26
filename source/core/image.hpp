#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Texte d'un dessin SVG, écrit par-dessus l'image avec la police de la console.
struct ImageLabel {
    float x = 0, y = 0, size = 0;  // en pixels de l'image ; y : ligne de base
    uint32_t color = 0;
    bool bold = false;
    uint8_t anchor = 0;  // 0 début, 1 milieu, 2 fin
    std::string text;
};

struct Image {
    int w = 0, h = 0;               // taille décodée (après réduction)
    int naturalW = 0, naturalH = 0; // taille d'origine
    std::vector<uint8_t> rgba;      // libéré une fois envoyé au GPU
    std::shared_ptr<void> texture;  // géré par le Canvas
    std::vector<ImageLabel> labels;
};

// PNG, JPEG ou GIF (première image). Réduit à maxW x maxH. nullptr si illisible.
std::shared_ptr<Image> decodeImage(const std::string& data, int maxW, int maxH);
