#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Image {
    int w = 0, h = 0;               // taille décodée (après réduction)
    int naturalW = 0, naturalH = 0; // taille d'origine
    std::vector<uint8_t> rgba;      // libéré une fois envoyé au GPU
    std::shared_ptr<void> texture;  // géré par le Canvas
};

// PNG, JPEG ou GIF (première image). Réduit à maxW x maxH. nullptr si illisible.
std::shared_ptr<Image> decodeImage(const std::string& data, int maxW, int maxH);
