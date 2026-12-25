// Simulateur PC : exécute la vraie application et capture les deux écrans.
// Commandes sur l'entrée standard : load, wait N, tap X Y, drag X1 Y1 X2 Y2,
// hold X1 Y1 X2 Y2, key NOM, type TEXTE, open URL, shot FICHIER.png
#include "../source/core/http.hpp"
#include "../source/core/text.hpp"
#include "../source/ui/app.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <iostream>
#include <map>
#include <png.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace {
struct Glyph { int w, h, left, top; float advance; std::vector<uint8_t> a; };

class Fonts {
public:
    Fonts() {
        FT_Init_FreeType(&lib_);
        const char* files[3] = {"DejaVuSans.ttf", "DejaVuSans-Bold.ttf", "DejaVuSansMono.ttf"};
        for (int i = 0; i < 3; i++)
            if (FT_New_Face(lib_, (std::string("/usr/share/fonts/truetype/dejavu/") + files[i]).c_str(), 0, &face_[i]))
                exit(2);
    }
    ~Fonts() { FT_Done_FreeType(lib_); }
    const Glyph& glyph(uint32_t cp, float size, int f) {
        Lock l(m_);
        auto key = std::make_tuple(cp, int(size * 8), f);
        auto it = cache_.find(key);
        if (it != cache_.end()) return it->second;
        FT_Set_Char_Size(face_[f], 0, FT_F26Dot6(size * 0.94f * 64), 72, 72);
        FT_Load_Char(face_[f], cp, FT_LOAD_RENDER | FT_LOAD_NO_HINTING);
        FT_GlyphSlot s = face_[f]->glyph;
        Glyph g{int(s->bitmap.width), int(s->bitmap.rows), s->bitmap_left, s->bitmap_top,
                s->linearHoriAdvance / 65536.0f, {}};
        for (int y = 0; y < g.h; y++)
            g.a.insert(g.a.end(), s->bitmap.buffer + y * s->bitmap.pitch, s->bitmap.buffer + y * s->bitmap.pitch + g.w);
        return cache_.emplace(key, std::move(g)).first->second;
    }
private:
    FT_Library lib_;
    FT_Face face_[3];
    std::map<std::tuple<uint32_t, int, int>, Glyph> cache_;
    Mutex m_;
};

struct HostPlatform : Platform {
    mutable Fonts fonts;
    std::deque<std::string> typed;
    float width(const std::string& s, float size, bool bold, bool mono) const override {
        float w = 0;
        for (size_t i = 0; i < s.size();) w += fonts.glyph(text::nextCodepoint(s, i), size, mono ? 2 : bold).advance;
        return w;
    }
    bool keyboard(const std::string&, const std::string&, bool, const std::string& paste, std::string& out) override {
        if (typed.empty()) return false;
        out = typed.front() == "$paste" ? paste : typed.front();
        typed.pop_front();
        return true;
    }
};

struct HostCanvas : Canvas {
    HostPlatform& pf;
    std::vector<uint8_t> px[2] = {std::vector<uint8_t>(400 * 240 * 3), std::vector<uint8_t>(320 * 240 * 3)};
    int cur = 0;
    explicit HostCanvas(HostPlatform& p) : pf(p) {}
    int sw() const { return cur ? 320 : 400; }
    void blend(int x, int y, Color c, int a) {
        if (x < 0 || y < 0 || x >= sw() || y >= 240 || a <= 0) return;
        uint8_t* p = &px[cur][(y * sw() + x) * 3];
        for (int k = 0; k < 3; k++) p[k] = (p[k] * (255 - a) + int((c >> (24 - 8 * k)) & 255) * a) / 255;
    }
    void begin(Screen s, Color clear) override {
        cur = s;
        for (int y = 0; y < 240; y++) for (int x = 0; x < sw(); x++) blend(x, y, clear | 0xff, 255);
    }
    void rect(float x, float y, float w, float h, Color c) override {
        if (w <= 0 || h <= 0) return;
        int x1 = std::max(0, int(std::floor(x + 0.5f))), x2 = std::min(sw(), int(std::floor(x + w + 0.5f)));
        int y1 = std::max(0, int(std::floor(y + 0.5f))), y2 = std::min(240, int(std::floor(y + h + 0.5f)));
        for (int j = y1; j < y2; j++) for (int i = x1; i < x2; i++) blend(i, j, c, c & 255);
    }
    void triangle(float x1, float y1, float x2, float y2, float x3, float y3, Color c) override {
        auto edge = [](float ax, float ay, float bx, float by, float px, float py) {
            return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
        };
        for (int y = int(std::min({y1, y2, y3})); y <= std::max({y1, y2, y3}); y++)
            for (int x = int(std::min({x1, x2, x3})); x <= std::max({x1, x2, x3}); x++) {
                float a = edge(x1, y1, x2, y2, x + .5f, y + .5f), b = edge(x2, y2, x3, y3, x + .5f, y + .5f),
                      d = edge(x3, y3, x1, y1, x + .5f, y + .5f);
                if ((a >= 0 && b >= 0 && d >= 0) || (a <= 0 && b <= 0 && d <= 0)) blend(x, y, c, c & 255);
            }
    }
    void text(const std::string& s, float x, float y, float size, Color c, bool bold, bool mono) override {
        if (y > 240 || y + size * 1.3f < 0) return;
        float pen = x;
        for (size_t i = 0; i < s.size();) {
            const Glyph& g = pf.fonts.glyph(text::nextCodepoint(s, i), size, mono ? 2 : bold);
            int gx = int(std::floor(pen + g.left + 0.5f)), gy = int(std::floor(y + size * 0.98f - g.top + 0.5f));
            for (int j = 0; j < g.h; j++) for (int k = 0; k < g.w; k++) blend(gx + k, gy + j, c, g.a[j * g.w + k]);
            pen += g.advance;
        }
    }
    void image(Image& img, float x, float y, float w, float h) override {
        if (img.rgba.empty()) return;
        for (int j = 0; j < int(h); j++) for (int i = 0; i < int(w); i++) {
            const uint8_t* p = &img.rgba[((j * img.h / int(h)) * img.w + i * img.w / int(w)) * 4];
            blend(int(x) + i, int(y) + j, (Color(p[0]) << 24) | (p[1] << 16) | (p[2] << 8), p[3]);
        }
    }
    // Les deux écrans empilés, comme sur la console, agrandis deux fois.
    void save(const std::string& path) {
        const int W = 800, H = 968;
        std::vector<uint8_t> out(W * H * 3, 40);
        for (int s = 0; s < 2; s++) {
            int w = s ? 320 : 400, ox = (400 - w), oy = s ? 488 : 0;
            for (int y = 0; y < 480; y++) for (int x = 0; x < w * 2; x++)
                for (int k = 0; k < 3; k++)
                    out[((y + oy) * W + x + ox) * 3 + k] = px[s][((y / 2) * w + x / 2) * 3 + k];
        }
        png_image p{};
        p.version = PNG_IMAGE_VERSION;
        p.width = W; p.height = H; p.format = PNG_FORMAT_RGB;
        png_image_write_to_file(&p, path.c_str(), 0, out.data(), 0, nullptr);
    }
};
}

int main(int argc, char** argv) {
    std::string dir = argc > 1 ? argv[1] : "simdata";
    mkdir(dir.c_str(), 0755);
    http::init("", dir + "/cookies.txt");
    {
        HostPlatform pf;
        HostCanvas canvas(pf);
        App app(pf, dir);
        bool running = true;
        auto step = [&](const Input& in) { if (running) running = app.update(in); };
        std::string line;
        while (running && std::getline(std::cin, line)) {
            std::istringstream ss(line);
            std::string cmd;
            ss >> cmd;
            Input idle;
            if (cmd == "load") {
                step(idle);
                for (int i = 0; app.loading() && i < 3000; i++) { usleep(10000); step(idle); }
            } else if (cmd == "wait") {
                int n; ss >> n;
                while (n--) step(idle);
            } else if (cmd == "tap") {
                Input in; ss >> in.tx >> in.ty; in.touching = true;
                step(in); step(in); step(idle);
            } else if (cmd == "drag" || cmd == "hold") {
                float x1, y1, x2, y2; ss >> x1 >> y1 >> x2 >> y2;
                Input in; in.touching = true;
                for (int i = 0; i <= 10; i++) {
                    in.tx = x1 + (x2 - x1) * i / 10; in.ty = y1 + (y2 - y1) * i / 10;
                    step(in);
                }
                for (int i = 0; i < 3; i++) step(in);
                if (cmd == "drag") step(idle);
            } else if (cmd == "key") {
                std::string k; ss >> k;
                static const std::map<std::string, uint32_t> keys = {
                    {"A", kA}, {"B", kB}, {"X", kX}, {"Y", kY}, {"L", kL}, {"R", kR}, {"ZL", kZL}, {"ZR", kZR},
                    {"SELECT", kSelect}, {"UP", kUp}, {"DOWN", kDown}, {"LEFT", kLeft}, {"RIGHT", kRight}};
                Input in; in.down = in.held = keys.at(k);
                step(in); step(idle);
            } else if (cmd == "type" || cmd == "open") {
                std::string rest; std::getline(ss >> std::ws, rest);
                if (cmd == "type") pf.typed.push_back(rest);
                else app.open(rest);
            } else if (cmd == "shot") {
                std::string f; ss >> f;
                app.draw(canvas);
                canvas.save(f);
            }
        }
    }
    http::shutdown();
}
