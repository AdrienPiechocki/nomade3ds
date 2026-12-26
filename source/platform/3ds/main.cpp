// Couche 3DS : rendu citro2d, clavier système, réseau et boucle principale.
#include "../../core/log.hpp"
#include "../../core/lang.hpp"
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <algorithm>
#include <cmath>
#include <malloc.h>
#include <set>
#include <sys/stat.h>
#include "../../core/http.hpp"
#include "../../core/text.hpp"
#include "../../ui/app.hpp"

// La mise en page est récursive : la pile par défaut (32 Ko) ne suffit pas.
extern "C" {
u32 __stacksize__ = 512 * 1024;
}

namespace {
const char* kDataDir = "sdmc:/3ds/nomade3ds";

u32 rgba(Color c) { return C2D_Color32(c >> 24, (c >> 16) & 255, (c >> 8) & 255, c & 255); }

// Rapports mesurés au démarrage entre les métriques de la police et citro2d.
float gWidthFactor = 1, gLineAtScale1 = 30;

float glyphWidth(u32 cp) {
    charWidthInfo_s* w = fontGetCharWidthInfo(nullptr, fontGlyphIndexFromCodePoint(nullptr, cp));
    return w->charWidth * gWidthFactor;
}
float scaleFor(float size) { return size * 1.25f / gLineAtScale1; }

// Texte réduit aux caractères de la police de la console : les autres sont remplacés par
// un équivalent au lieu d'un « ? », et notés une fois dans le journal.
std::string printable(const std::string& raw) {
    const std::string s = text::displayable(raw);
    const int missing = fontGetInfo(nullptr)->alterCharIndex;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        size_t start = i;
        uint32_t c = text::nextCodepoint(s, i);
        if (c < 0x80 || fontGlyphIndexFromCodePoint(nullptr, c) != missing) {
            out.append(s, start, i - start);
            continue;
        }
        const char* other = text::substitute(c);
        out += other;
        static std::set<uint32_t> seen;
        if (seen.size() < 64 && seen.insert(c).second) {
            char line[64];
            std::snprintf(line, sizeof line, "police : caractere absent U+%04lX%s", (unsigned long)c,
                          *other ? "" : " (ignore)");
            logLine(line);
        }
    }
    return out;
}

void calibrate() {
    fontEnsureMapped();
    C2D_TextBuf buf = C2D_TextBufNew(64);
    C2D_Text t;
    C2D_TextParse(&t, buf, "MMMMMMMMMM");
    float w = 0, h = 0;
    C2D_TextGetDimensions(&t, 1, 1, &w, &h);
    gWidthFactor = 1;
    float raw = glyphWidth('M') * 10;
    if (raw > 0 && w > 0) gWidthFactor = w / raw;
    if (h > 0) gLineAtScale1 = h;
    C2D_TextBufDelete(buf);
}

struct Ctr : Platform {
    float width(const std::string& raw, float size, bool bold, bool mono) const override {
        const std::string s = printable(raw);
        if (mono) {
            size_t n = 0;
            for (size_t i = 0; i < s.size(); n++) text::nextCodepoint(s, i);
            return n * glyphWidth('0') * scaleFor(size);
        }
        float w = 0;
        for (size_t i = 0; i < s.size();) w += glyphWidth(text::nextCodepoint(s, i));
        return w * scaleFor(size) + (bold ? 0.6f : 0);
    }

    bool keyboard(const std::string& hint, const std::string& initial, bool password,
                  const std::string& paste, std::string& out) override {
        std::string value = initial;
        for (;;) {
            SwkbdState kb;
            bool canPaste = !paste.empty();
            swkbdInit(&kb, SWKBD_TYPE_NORMAL, canPaste ? 3 : 2, 500);
            swkbdSetHintText(&kb, hint.c_str());
            swkbdSetInitialText(&kb, value.c_str());
            swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, tr("Annuler", "Cancel"), false);
            if (canPaste) swkbdSetButton(&kb, SWKBD_BUTTON_MIDDLE, tr("Coller", "Paste"), true);
            swkbdSetButton(&kb, SWKBD_BUTTON_RIGHT, "OK", true);
            if (password) swkbdSetPasswordMode(&kb, SWKBD_PASSWORD_HIDE_DELAY);
            static char buf[2048];
            SwkbdButton b = swkbdInputText(&kb, buf, sizeof buf);
            if (b == SWKBD_BUTTON_MIDDLE && canPaste) { value = std::string(buf) + paste; continue; }
            if (b != SWKBD_BUTTON_RIGHT && b != SWKBD_BUTTON_CONFIRM) return false;
            out = buf;
            return true;
        }
    }
};

struct Texture {
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
};
// Libération différée : le GPU peut encore lire la texture de l'image précédente.
std::vector<Texture*> gDead;
void freeDeadTextures() {
    for (Texture* t : gDead) { C3D_TexDelete(&t->tex); delete t; }
    gDead.clear();
}

int nextPow2(int v) {
    int p = 8;
    while (p < v) p *= 2;
    return p;
}

void upload(Image& img) {
    if (img.rgba.empty()) return;
    Texture* t = new Texture;
    int tw = nextPow2(img.w), th = nextPow2(img.h);
    if (tw <= 1024 && th <= 1024 && C3D_TexInit(&t->tex, tw, th, GPU_RGBA8)) {
        u32* dst = static_cast<u32*>(t->tex.data);
        std::fill(dst, dst + tw * th, 0);
        // Les textures sont rangées par tuiles de 8x8 en ordre de Morton.
        for (int y = 0; y < img.h; y++)
            for (int x = 0; x < img.w; x++) {
                const u8* p = &img.rgba[(size_t(y) * img.w + x) * 4];
                u32 m = (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
                        ((x & 4) << 2) | ((y & 4) << 3);
                dst[((y >> 3) * (tw >> 3) + (x >> 3)) * 64 + m] =
                    (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3];
            }
        C3D_TexFlush(&t->tex);
        C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
        t->sub = {u16(img.w), u16(img.h), 0.0f, 1.0f, img.w / float(tw), 1.0f - img.h / float(th)};
        img.texture = std::shared_ptr<void>(t, [](void* p) { gDead.push_back(static_cast<Texture*>(p)); });
    } else {
        logLine("texture impossible " + std::to_string(img.w) + "x" + std::to_string(img.h) + ", memoire lineaire libre " +
                std::to_string(linearSpaceFree() / 1024) + " Ko");
        delete t;
    }
    std::vector<uint8_t>().swap(img.rgba);
}

struct CtrCanvas : Canvas {
    C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget* bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    C2D_TextBuf buf = C2D_TextBufNew(8192);
    float width = 400;

    void begin(Screen s, Color clear) override {
        C3D_RenderTarget* t = s == kTop ? top : bottom;
        width = s == kTop ? 400 : 320;
        C2D_TargetClear(t, rgba(clear | 0xff));
        C2D_SceneBegin(t);
    }
    void rect(float x, float y, float w, float h, Color c) override {
        if (w <= 0 || h <= 0 || x >= width || y >= 240 || x + w <= 0 || y + h <= 0) return;
        C2D_DrawRectSolid(x, y, 0.5f, w, h, rgba(c));
    }
    void triangle(float x1, float y1, float x2, float y2, float x3, float y3, Color c) override {
        u32 k = rgba(c);
        C2D_DrawTriangle(x1, y1, k, x2, y2, k, x3, y3, k, 0.5f);
    }
    void parsed(const char* s, float x, float y, float scale, u32 color) {
        C2D_Text t;
        C2D_TextParse(&t, buf, s);
        C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, scale, scale, color);
    }
    void text(const std::string& raw, float x, float y, float size, Color c, bool bold, bool mono) override {
        const std::string s = printable(raw);
        if (s.empty() || y >= 240 || y + size * 1.3f <= 0 || x >= width) return;
        float scale = scaleFor(size);
        u32 color = rgba(c);
        if (mono) {
            char one[8];
            float step = glyphWidth('0') * scale;
            for (size_t i = 0; i < s.size() && x < width; x += step) {
                size_t j = i;
                text::nextCodepoint(s, j);
                size_t n = std::min(j - i, sizeof one - 1);
                s.copy(one, n, i);
                one[n] = 0;
                size_t k = 0;  // lettre centrée dans sa case
                float used = glyphWidth(text::nextCodepoint(one, k)) * scale;
                parsed(one, x + std::max(0.0f, (step - used) / 2), y, scale, color);
                i = j;
            }
            return;
        }
        parsed(s.c_str(), x, y, scale, color);
        if (bold) parsed(s.c_str(), x + 0.6f, y, scale, color);
    }
    void image(Image& img, float x, float y, float w, float h) override {
        if (x >= width || y >= 240 || x + w <= 0 || y + h <= 0) return;
        if (!img.texture) upload(img);
        Texture* t = static_cast<Texture*>(img.texture.get());
        if (!t) { rect(x, y, w, h, 0x80808060); return; }
        C2D_Image ci{&t->tex, &t->sub};
        C2D_DrawImageAt(ci, x, y, 0.5f, nullptr, w / t->sub.width, h / t->sub.height);
    }
};

Input readInput() {
    hidScanInput();
    u32 down = hidKeysDown(), held = hidKeysHeld();
    static const std::pair<u32, Button> map[] = {
        {KEY_A, kA}, {KEY_B, kB}, {KEY_X, kX}, {KEY_Y, kY}, {KEY_L, kL}, {KEY_R, kR},
        {KEY_ZL, kZL}, {KEY_ZR, kZR}, {KEY_START, kStart}, {KEY_SELECT, kSelect},
        {KEY_DUP, kUp}, {KEY_DDOWN, kDown}, {KEY_DLEFT, kLeft}, {KEY_DRIGHT, kRight}};
    Input in;
    for (const auto& m : map) {
        if (down & m.first) in.down |= m.second;
        if (held & m.first) in.held |= m.second;
    }
    circlePosition pad;
    hidCircleRead(&pad);
    in.padX = std::max(-1.0f, std::min(1.0f, pad.dx / 150.0f));
    in.padY = std::max(-1.0f, std::min(1.0f, pad.dy / 150.0f));
    if (held & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        in.touching = true;
        in.tx = t.px;
        in.ty = t.py;
    }
    return in;
}
}

// Partage des 64 Mo de l'ancienne console : par défaut libctru en réserve la moitié à la
// mémoire « linéaire » (textures), qui ne nous en demande pas tant. Le reste va aux pages.
extern "C" u32 __ctru_linear_heap_size;
u32 __ctru_linear_heap_size = 14 * 1024 * 1024;

int main() {
    osSetSpeedupEnable(true);  // New 3DS : 804 MHz
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4);
    C2D_Init(16384);
    C2D_Prepare();
    romfsInit();
    mkdir("sdmc:/3ds", 0777);
    mkdir(kDataDir, 0777);
    logOpen(std::string(kDataDir) + "/log.txt");
    logLine("Nomade3DS ; memoire libre " + std::to_string(osGetMemRegionFree(MEMREGION_APPLICATION) / 1024) +
            " Ko, lineaire " + std::to_string(linearSpaceFree() / 1024) + " Ko");

    const size_t kSocSize = 0x100000;
    u32* soc = static_cast<u32*>(memalign(0x1000, kSocSize));
    bool network = soc && R_SUCCEEDED(socInit(soc, kSocSize));
    sslcInit(0);  // source d'aléa de mbedTLS
    http::init("romfs:/cacert.pem", std::string(kDataDir) + "/cookies.txt");
    calibrate();

    {
        Ctr platform;
        CtrCanvas canvas;
        App app(platform, kDataDir);
        while (aptMainLoop()) {
            if (!app.update(readInput())) break;
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            freeDeadTextures();
            C2D_TextBufClear(canvas.buf);
            app.draw(canvas);
            C3D_FrameEnd(0);
        }
        C2D_TextBufDelete(canvas.buf);
    }
    // Pas de C3D_FrameSync ici : après une fermeture par le menu HOME, l'écran ne nous
    // appartient plus et l'attente du rafraîchissement ne finirait jamais.
    // C3D_Fini attend lui-même la fin du travail du GPU.
    freeDeadTextures();

    http::shutdown();
    sslcExit();
    if (network) socExit();
    free(soc);
    romfsExit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
