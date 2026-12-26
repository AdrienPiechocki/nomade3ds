// Dessin des deux écrans.
#include "../core/lang.hpp"
#include "app.hpp"
#include "layout_const.hpp"
#include "../core/text.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace ui;

namespace {
struct Theme { Color page, text, link, bar, field, barText, dim, accent, control, border; };
const Theme kLight = {0xffffffff, 0x1f2328ff, 0x1a56dbff, 0x2b2f36ff, 0x454b55ff, 0xf5f6f7ff,
                      0x9aa0a6ff, 0x4c8dffff, 0xf1f3f4ff, 0x9aa0a6ff};
const Theme kDarkTheme = {0x16181cff, 0xe4e6ebff, 0x8ab4f8ff, 0x23262cff, 0x3a3f48ff, 0xf5f6f7ff,
                          0x80868bff, 0x4c8dffff, 0x2b2f36ff, 0x5f6368ff};
const Color kSelection = 0x4c8dff70;
const float kRow = 34, kHeader = 30;
}

std::string App::fit(const std::string& s, float width, float size) const {
    if (pf_.width(s, size, false, false) <= width) return s;
    std::string out;
    float used = pf_.width("…", size, false, false);
    size_t i = 0;
    while (i < s.size()) {
        size_t j = i;
        text::nextCodepoint(s, j);
        std::string ch = s.substr(i, j - i);
        used += pf_.width(ch, size, false, false);
        if (used > width) break;
        out += ch;
        i = j;
    }
    return out + "…";
}

// Dessine la page : la caméra (camX, camY) est au point écran (ox, oy).
void App::drawPage(Canvas& c, float camX, float camY, float scale, float ox, float oy,
                   float height, bool highlight) {
    const Theme& th = store_.settings.dark ? kDarkTheme : kLight;
    Document* d = doc();
    if (!d) {
        c.text(tab().loader ? tr("Chargement…", "Loading…") : "", ox + 12, oy + 12, 14, th.dim, false, false);
        return;
    }
    bool author = !store_.settings.dark;
    float top = camY, bottom = camY + height / scale;
    int selMin = std::min(selA_, selB_), selMax = std::max(selA_, selB_);
    for (size_t i = 0; i < d->items.size(); i++) {
        const Item& it = d->items[i];
        if (it.y > bottom || it.y + it.h < top) continue;
        float x = std::floor((it.x - camX) * scale + ox), y = std::floor((it.y - camY) * scale + oy);
        float w = it.w * scale, h = it.h * scale;
        switch (it.type) {
        case ItemType::Rect:
            if (author || it.color == 0x9aa0a6ff) c.rect(x, y, w, std::max(h, 1.0f), it.color);
            else if (it.overlay && std::min(it.w, it.h) > 6) c.rect(x, y, w, h, th.field);  // bulle opaque
            // Thème sombre : les traits fins (bordures) restent visibles, sans leur couleur.
            else if (it.w > 0 && it.h > 0 && std::min(it.w, it.h) <= 6) c.rect(x, y, w, h, th.border);
            break;
        case ItemType::Text: {
            float size = it.size * scale;
            Color col = author && it.color ? it.color : it.link >= 0 ? th.link : th.text;
            if (author && it.ref) c.rect(x, y, w, h, Color(it.ref));
            if (highlight && selA_ >= 0 && int(i) >= selMin && int(i) <= selMax) {
                float sx = x;
                if (int(i) > selMin && d->items[i - 1].type == ItemType::Text && d->items[i - 1].y == it.y &&
                    d->items[i - 1].x < it.x)
                    sx = std::floor((d->items[i - 1].x + d->items[i - 1].w - camX) * scale + ox);
                c.rect(sx, y, x + w - sx, h, kSelection);
            }
            c.text(it.text, x, y, size, col, it.bold, it.mono);
            // Le trait couvre aussi l'espace entre deux mots d'un même passage.
            float lx = x;
            if (i > 0) {
                const Item& p = d->items[i - 1];
                if (p.type == ItemType::Text && p.link == it.link && p.underline == it.underline &&
                    p.strike == it.strike && p.y == it.y && p.x < it.x)
                    lx = std::floor((p.x + p.w - camX) * scale + ox);
            }
            if (it.underline) c.rect(lx, y + size * 1.12f, x + w - lx, 1, col);
            if (it.strike) c.rect(lx, y + size * 0.65f, x + w - lx, 1, col);
            break;
        }
        case ItemType::Image: {
            Image* img = it.drawing ? it.drawing.get() : d->images[it.ref].image.get();
            if (img) c.image(*img, x, y, w, h);
            if (img && img->w > 0) {  // textes d'un dessin SVG
                float k = w / img->w;
                for (const ImageLabel& l : img->labels) {
                    float size = l.size * k, lx = x + l.x * k;
                    if (l.anchor) lx -= pf_.width(l.text, size, l.bold, false) * l.anchor / 2;  // milieu ou fin
                    c.text(l.text, lx, y + l.y * k - size * 0.98f, size, l.color, l.bold, false);
                }
            }
            if (it.link >= 0) c.rect(x, y + h - 1, w, 1, th.link);
            break;
        }
        case ItemType::Control: {
            const Control& ctl = d->controls[it.ref];
            float size = it.size * scale;
            bool button = ctl.type == ControlType::Submit || ctl.type == ControlType::Button;
            bool toggle = ctl.type == ControlType::Checkbox || ctl.type == ControlType::Radio;
            float m = toggle ? 2 * scale : 0;
            c.rect(x + m, y + m, w - 2 * m, h - 2 * m, th.border);
            c.rect(x + m + 1, y + m + 1, w - 2 * m - 2, h - 2 * m - 2, button ? th.control : th.page);
            if (toggle) {
                if (ctl.checked) c.rect(x + m + 3, y + m + 3, w - 2 * m - 6, h - 2 * m - 6, th.accent);
                break;
            }
            std::string label;
            Color col = th.text;
            if (button) label = ctl.label;
            else if (ctl.type == ControlType::Select) {
                if (!ctl.options.empty()) label = ctl.options[ctl.selected].second;
                c.triangle(x + w - 12 * scale, y + h * 0.4f, x + w - 4 * scale, y + h * 0.4f,
                           x + w - 8 * scale, y + h * 0.7f, th.dim);
            } else {
                label = ctl.type == ControlType::Password ? std::string(ctl.value.size(), '*') : ctl.value;
                if (label.empty()) { label = ctl.label; col = th.dim; }
                std::replace(label.begin(), label.end(), '\n', ' ');
            }
            float avail = w - (ctl.type == ControlType::Select ? 18 : 8) * scale;
            c.text(fit(label, avail, size), x + (button ? 7 : 4) * scale, y + 2 * scale, size, col, false, false);
            break;
        }
        }
    }
    if (highlight && press_.doc.get() == d)
        c.rect(std::floor((press_.x - camX) * scale + ox) - 2, std::floor((press_.y - camY) * scale + oy) - 2,
               press_.w * scale + 4, press_.h * scale + 4, (th.accent & 0xffffff00) | 0x70);
}

void App::drawToolbar(Canvas& c) {
    const Theme& th = store_.settings.dark ? kDarkTheme : kLight;
    const Tab& t = tab();
    c.rect(0, 0, 320, kBarH, th.bar);
    Color back = t.pos > 0 ? th.barText : th.field;
    Color fwd = t.pos + 1 < int(t.history.size()) ? th.barText : th.field;
    c.triangle(9, 16, 20, 8, 20, 24, back);
    c.triangle(kForwardX + 21, 16, kForwardX + 10, 8, kForwardX + 10, 24, fwd);

    // Barre d'adresse
    float fw = kModeX - kUrlX - 4;
    c.rect(kUrlX, 4, fw, 24, th.field);
    std::string u = t.pos >= 0 ? t.history[t.pos].url : "";
    if (u == "about:home") u.clear();
    if (text::startsWith(u, "https://")) u = u.substr(8);
    else if (text::startsWith(u, "http://")) u = "! " + u.substr(7);  // connexion non chiffrée
    c.text(u.empty() ? tr("Adresse ou recherche", "Address or search") : fit(u, fw - 32, 11), kUrlX + 5, 9, 11,
           u.empty() ? th.dim : th.barText, false, false);
    float ix = kUrlX + fw - 14;
    if (t.loader) {  // croix : arrêter
        c.triangle(ix - 6, 10, ix - 4, 10, ix + 6, 22, th.barText);
        c.triangle(ix - 6, 10, ix + 6, 22, ix + 4, 22, th.barText);
        c.triangle(ix + 6, 10, ix + 4, 10, ix - 6, 22, th.barText);
        c.triangle(ix + 6, 10, ix - 4, 22, ix - 6, 22, th.barText);
        float p = 1 - 1 / (1 + t.loader->bytes() / 60000.0f);
        c.rect(kUrlX, 26, fw * std::max(0.08f, p), 2, th.accent);
    } else {  // recharger
        for (int k = 0; k < 9; k++) {
            float a = 0.9f + k * 0.55f;
            c.rect(ix + std::cos(a) * 6 - 1, 16 + std::sin(a) * 6 - 1, 3, 3, th.barText);
        }
        c.triangle(ix + 2, 9, ix + 9, 10, ix + 5, 16, th.barText);
    }

    // Mode courant
    c.rect(kModeX, 4, kMenuX - kModeX - 2, 24, th.accent);
    const char* label = mode_ == Mode::Scroll ? "Scroll" : mode_ == Mode::Select ? tr("Texte", "Text") : "Zoom";
    float lw = pf_.width(label, 12, true, false);
    c.text(label, kModeX + (kMenuX - kModeX - 2 - lw) / 2, 8, 12, 0xffffffff, true, false);

    for (int k = 0; k < 3; k++) c.rect(kMenuX + 8, 9 + k * 6, 18, 2, th.barText);
}

void App::draw(Canvas& c) {
    const Theme& th = store_.settings.dark ? kDarkTheme : kLight;
    Document* d = doc();
    Tab& t = tab();
    Color page = th.page;
    if (d && d->background && !store_.settings.dark) page = d->background | 0xff;

    // Écran du haut : la page seule.
    c.begin(kTop, page);
    drawPage(c, t.x, t.y, t.zoom, kTopX, 0, kTopH, true);
    if (d && d->height > viewH()) {
        float h = std::max(12.0f, 240 * viewH() / d->height);
        float y = (240 - h) * std::max(0.0f, t.y) / (d->height - viewH());
        c.rect(397, y, 3, h, 0x80808090);
    }

    c.begin(kBottom, page);
    if (panel_ != Panel::None) { drawPanel(c); return; }

    char buf[64];
    if (mode_ == Mode::Zoom) {
        float ox = kPageW / 2 - 160 / kOverview;
        float top = overviewY_;
        if (!touching_) {
            float maxTop = d ? std::max(0.0f, d->height - (kZoomBarY - kBarH) / kOverview) : 0;
            top = std::max(0.0f, std::min(t.y + viewH() / 2 - (kZoomBarY - kBarH) / kOverview / 2, maxTop));
            overviewY_ = top;
        }
        drawPage(c, ox, top, kOverview, 0, kBarH, kZoomBarY - kBarH, false);
        // Cadre de la zone affichée en haut.
        float x = (t.x - ox) * kOverview, y = (t.y - top) * kOverview + kBarH;
        float w = viewW() * kOverview, h = viewH() * kOverview;
        float x1 = std::max(0.0f, x), x2 = std::min(318.0f, x + w);
        float y1 = std::max(kBarH, y), y2 = std::min(kZoomBarY - 2, y + h);
        c.rect(x1, y1, x2 - x1, y2 - y1, 0x4c8dff20);
        c.rect(x1, y1, x2 - x1, 2, th.accent);
        c.rect(x1, y2, x2 - x1 + 2, 2, th.accent);
        c.rect(x1, y1, 2, y2 - y1, th.accent);
        c.rect(x2, y1, 2, y2 - y1, th.accent);
        c.rect(0, kZoomBarY, 320, 240 - kZoomBarY, th.bar);
        c.rect(4, kZoomBarY + 3, 52, 26, th.field);
        c.rect(22, kZoomBarY + 15, 16, 2, th.barText);
        c.rect(134, kZoomBarY + 3, 52, 26, th.field);
        c.rect(152, kZoomBarY + 15, 16, 2, th.barText);
        c.rect(159, kZoomBarY + 8, 2, 16, th.barText);
        snprintf(buf, sizeof buf, "%d %%", int(t.zoom * 100 + 0.5f));
        c.text(buf, 95 - pf_.width(buf, 13, true, false) / 2, kZoomBarY + 8, 13, th.barText, true, false);
        c.rect(254, kZoomBarY + 3, 62, 26, th.field);
        c.text("100 %", 285 - pf_.width("100 %", 12, false, false) / 2, kZoomBarY + 9, 12, th.barText, false, false);
    } else {
        drawPage(c, t.x, t.y + kTopH / t.zoom, t.zoom, 0, kBarH, kBottomH, true);
        c.rect(0, kStatusY, 320, 240 - kStatusY, th.bar);
        std::string status = mode_ == Mode::Scroll ? tr("Glisser : défiler · Toucher : ouvrir", "Drag: scroll · Tap: open")
                                                   : tr("Glisser sur le texte pour le sélectionner", "Drag over text to select it");
        if (t.loader) {
            snprintf(buf, sizeof buf, tr("Chargement… %u Ko", "Loading… %u KB"), unsigned(t.loader->bytes() / 1024));
            status = buf;
        }
        c.text(status, 6, kStatusY + 1, 10.5f, th.dim, false, false);
        if (mode_ == Mode::Select && selA_ >= 0 && !(touching_ && startY_ < kActionsY)) {
            c.rect(0, kActionsY, 320, 240 - kActionsY, th.bar);
            const char* labels[3] = {tr("Copier", "Copy"), tr("Chercher", "Search"), tr("Annuler", "Cancel")};
            for (int i = 0; i < 3; i++) {
                float x = i * 110;
                c.rect(x + 3, kActionsY + 3, i < 2 ? 104 : 94, 20, th.field);
                float w = pf_.width(labels[i], 12, false, false);
                c.text(labels[i], x + (i < 2 ? 55 : 50) - w / 2, kActionsY + 5, 12, th.barText, false, false);
            }
        }
    }
    drawToolbar(c);
    if (toastFrames_ > 0) {
        float w = pf_.width(toast_, 12, false, false) + 20;
        c.rect((320 - w) / 2, 180, w, 24, 0x000000d0);
        c.text(toast_, (320 - w) / 2 + 10, 184, 12, 0xffffffff, false, false);
    }
}

void App::drawPanel(Canvas& c) {
    const Theme& th = store_.settings.dark ? kDarkTheme : kLight;
    std::vector<Row> list = rows();
    c.rect(0, 0, 320, 240, th.page);
    for (size_t i = 0; i < list.size(); i++) {
        const Row& r = list[i];
        float y = kHeader + i * kRow - panelScroll_;
        if (y > 240 || y + kRow < kHeader) continue;
        if (int(i) == panelSel_) c.rect(0, y, 320, kRow, kSelection);
        c.rect(0, y + kRow - 1, 320, 1, th.control);
        float detailW = r.detail.empty() ? 0 : pf_.width(r.detail, 11, false, false) + 8;
        float right = r.remove ? 36 : 6;
        Color col = r.enabled ? th.text : th.dim;
        c.text(fit(r.label, 320 - 12 - right - detailW, 14), 10, y + 8, 14, col, false, false);
        if (!r.detail.empty()) c.text(r.detail, 320 - right - detailW, y + 10, 11, th.dim, false, false);
        if (r.remove) {
            c.rect(288, y + 5, 26, 24, th.control);
            c.text("×", 301 - pf_.width("×", 16, true, false) / 2, y + 7, 16, th.text, true, false);
        }
    }
    const char* title = panel_ == Panel::Menu ? "Menu" : panel_ == Panel::Tabs ? tr("Onglets", "Tabs")
                      : panel_ == Panel::Bookmarks ? tr("Favoris", "Bookmarks")
                      : panel_ == Panel::Settings ? tr("Paramètres", "Settings")
                      : panel_ == Panel::History ? tr("Historique", "History") : tr("Choisir", "Choose");
    c.rect(0, 0, 320, kHeader, th.bar);
    c.triangle(10, 15, 19, 8, 19, 22, th.barText);
    c.text(title, 34, 6, 15, th.barText, true, false);
}
