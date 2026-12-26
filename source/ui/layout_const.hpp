// Géométrie de l'écran tactile (320 x 240).
#pragma once

namespace ui {
const float kBarH = 32;
const float kForwardX = 30, kUrlX = 60, kModeX = 232, kMenuX = 286;
// La page continue d'un écran à l'autre : en haut le début, en bas la suite, à la même
// échelle. Elle est large comme l'écran tactile et centrée sur celui du haut.
const float kPageW = 320;
const float kTopX = 40;        // marge de part et d'autre en haut : (400 - 320) / 2
const float kTopH = 240;
const float kBottomH = 192;    // page visible en bas, entre la barre et la ligne d'état
const float kStatusY = 224;
const float kActionsY = 214;   // barre Copier / Chercher
const float kOverview = 0.5f;  // échelle de la vue d'ensemble en mode zoom
const float kZoomBarY = 208;
}
