// Frontière entre l'application et la machine (3DS ou simulateur PC).
#pragma once
#include "../core/document.hpp"
#include <string>

enum Screen { kTop, kBottom };

struct Canvas {
    virtual ~Canvas() = default;
    virtual void begin(Screen s, Color clear) = 0;
    virtual void rect(float x, float y, float w, float h, Color c) = 0;
    virtual void triangle(float x1, float y1, float x2, float y2, float x3, float y3, Color c) = 0;
    // y désigne le haut d'une ligne de hauteur size * 1.25.
    virtual void text(const std::string& s, float x, float y, float size, Color c, bool bold, bool mono) = 0;
    virtual void image(Image& img, float x, float y, float w, float h) = 0;
};

enum Button : uint32_t {
    kA = 1 << 0, kB = 1 << 1, kX = 1 << 2, kY = 1 << 3, kL = 1 << 4, kR = 1 << 5,
    kZL = 1 << 6, kZR = 1 << 7, kStart = 1 << 8, kSelect = 1 << 9,
    kUp = 1 << 10, kDown = 1 << 11, kLeft = 1 << 12, kRight = 1 << 13,
};

struct Input {
    uint32_t down = 0, held = 0;
    float padX = 0, padY = 0;  // stick circulaire, -1..1, haut positif
    bool touching = false;
    float tx = 0, ty = 0;
};

struct Platform : FontMetrics {
    // Langue proposée au premier lancement (0 français, 1 anglais).
    virtual int systemLanguage() { return 0; }
    // Clavier logiciel. paste non vide : un bouton « Coller » l'ajoute à la saisie.
    virtual bool keyboard(const std::string& hint, const std::string& initial, bool password,
                          const std::string& paste, std::string& out) = 0;
};
