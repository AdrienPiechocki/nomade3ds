#include "image.hpp"
#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <gif_lib.h>
#include <png.h>
#include <jpeglib.h>

namespace {
// Borne la mémoire temporaire : 2 mégapixels, soit 8 Mo en RGBA.
const int kMaxSourcePixels = 2 * 1024 * 1024;

bool tooBig(unsigned w, unsigned h) {
    return w == 0 || h == 0 || w > 8192 || h > 8192 || w * h > unsigned(kMaxSourcePixels);
}

bool decodePng(const std::string& d, Image& img) {
    png_image p;
    memset(&p, 0, sizeof p);
    p.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&p, d.data(), d.size())) return false;
    if (tooBig(p.width, p.height)) { png_image_free(&p); return false; }
    p.format = PNG_FORMAT_RGBA;
    img.w = p.width;
    img.h = p.height;
    img.rgba.resize(PNG_IMAGE_SIZE(p));
    return png_image_finish_read(&p, nullptr, img.rgba.data(), 0, nullptr) != 0;
}

struct JpegError { jpeg_error_mgr mgr; jmp_buf jump; };
void jpegFail(j_common_ptr c) { longjmp(reinterpret_cast<JpegError*>(c->err)->jump, 1); }
void jpegSilent(j_common_ptr) {}

bool decodeJpeg(const std::string& d, Image& img, int maxW) {
    jpeg_decompress_struct c;
    JpegError err;
    c.err = jpeg_std_error(&err.mgr);
    err.mgr.error_exit = jpegFail;
    err.mgr.output_message = jpegSilent;
    std::vector<uint8_t> row;
    if (setjmp(err.jump)) { jpeg_destroy_decompress(&c); return false; }
    jpeg_create_decompress(&c);
    jpeg_mem_src(&c, reinterpret_cast<unsigned char*>(const_cast<char*>(d.data())), d.size());
    jpeg_read_header(&c, TRUE);
    img.naturalW = c.image_width;
    img.naturalH = c.image_height;
    // Le JPEG se décode directement en réduit (1/2, 1/4, 1/8).
    c.scale_denom = 1;
    while (c.scale_denom < 8 && int(c.image_width / (c.scale_denom * 2)) >= maxW) c.scale_denom *= 2;
    c.out_color_space = JCS_RGB;
    jpeg_start_decompress(&c);
    if (tooBig(c.output_width, c.output_height)) { jpeg_destroy_decompress(&c); return false; }
    img.w = c.output_width;
    img.h = c.output_height;
    img.rgba.resize(size_t(img.w) * img.h * 4);
    row.resize(size_t(img.w) * 3);
    while (c.output_scanline < c.output_height) {
        uint8_t* out = img.rgba.data() + size_t(c.output_scanline) * img.w * 4;
        JSAMPROW r = row.data();
        jpeg_read_scanlines(&c, &r, 1);
        for (int x = 0; x < img.w; x++) {
            out[x * 4] = row[x * 3];
            out[x * 4 + 1] = row[x * 3 + 1];
            out[x * 4 + 2] = row[x * 3 + 2];
            out[x * 4 + 3] = 255;
        }
    }
    jpeg_finish_decompress(&c);
    jpeg_destroy_decompress(&c);
    return true;
}

struct MemReader { const std::string* d; size_t pos; };
int gifRead(GifFileType* g, GifByteType* out, int n) {
    MemReader* m = static_cast<MemReader*>(g->UserData);
    int left = int(std::min<size_t>(n, m->d->size() - m->pos));
    memcpy(out, m->d->data() + m->pos, left);
    m->pos += left;
    return left;
}

// Lit uniquement la première image : les animations ne sont pas jouées.
bool decodeGif(const std::string& d, Image& img) {
    MemReader mem{&d, 0};
    int err = 0;
    GifFileType* g = DGifOpen(&mem, gifRead, &err);
    if (!g) return false;
    bool ok = false;
    int transparent = -1;
    GifRecordType type;
    while (!ok && DGifGetRecordType(g, &type) == GIF_OK && type != TERMINATE_RECORD_TYPE) {
        if (type == EXTENSION_RECORD_TYPE) {
            int code;
            GifByteType* ext;
            if (DGifGetExtension(g, &code, &ext) != GIF_OK) break;
            while (ext) {
                if (code == GRAPHICS_EXT_FUNC_CODE && ext[0] >= 4 && (ext[1] & 1)) transparent = ext[4];
                if (DGifGetExtensionNext(g, &ext) != GIF_OK) break;
            }
        } else if (type == IMAGE_DESC_RECORD_TYPE) {
            if (DGifGetImageDesc(g) != GIF_OK) break;
            int w = g->Image.Width, h = g->Image.Height;
            ColorMapObject* map = g->Image.ColorMap ? g->Image.ColorMap : g->SColorMap;
            if (!map || tooBig(w, h)) break;
            img.w = w;
            img.h = h;
            img.rgba.assign(size_t(w) * h * 4, 0);
            std::vector<GifPixelType> line(w);
            static const int start[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
            int passes = g->Image.Interlace ? 4 : 1;
            ok = true;
            for (int p = 0; p < passes && ok; p++) {
                for (int y = g->Image.Interlace ? start[p] : 0; y < h; y += g->Image.Interlace ? step[p] : 1) {
                    if (DGifGetLine(g, line.data(), w) != GIF_OK) { ok = false; break; }
                    uint8_t* out = img.rgba.data() + size_t(y) * w * 4;
                    for (int x = 0; x < w; x++, out += 4) {
                        int i = line[x];
                        if (i == transparent || i >= map->ColorCount) continue;
                        out[0] = map->Colors[i].Red;
                        out[1] = map->Colors[i].Green;
                        out[2] = map->Colors[i].Blue;
                        out[3] = 255;
                    }
                }
            }
        }
    }
    DGifCloseFile(g, &err);
    return ok;
}

void shrink(Image& img, int maxW, int maxH) {
    if (img.w <= maxW && img.h <= maxH) return;
    float k = std::min(float(maxW) / img.w, float(maxH) / img.h);
    int nw = std::max(1, int(img.w * k)), nh = std::max(1, int(img.h * k));
    std::vector<uint8_t> out(size_t(nw) * nh * 4);
    for (int y = 0; y < nh; y++) {
        int y0 = y * img.h / nh, y1 = std::max(y0 + 1, (y + 1) * img.h / nh);
        for (int x = 0; x < nw; x++) {
            int x0 = x * img.w / nw, x1 = std::max(x0 + 1, (x + 1) * img.w / nw);
            unsigned sum[4] = {0, 0, 0, 0}, n = 0;
            for (int sy = y0; sy < y1; sy++)
                for (int sx = x0; sx < x1; sx++, n++)
                    for (int c = 0; c < 4; c++) sum[c] += img.rgba[(size_t(sy) * img.w + sx) * 4 + c];
            for (int c = 0; c < 4; c++) out[(size_t(y) * nw + x) * 4 + c] = sum[c] / n;
        }
    }
    img.rgba.swap(out);
    img.w = nw;
    img.h = nh;
}
}

std::shared_ptr<Image> decodeImage(const std::string& d, int maxW, int maxH) {
    auto img = std::make_shared<Image>();
    bool ok = false;
    if (d.size() > 8 && memcmp(d.data(), "\x89PNG", 4) == 0) ok = decodePng(d, *img);
    else if (d.size() > 3 && memcmp(d.data(), "\xff\xd8\xff", 3) == 0) ok = decodeJpeg(d, *img, maxW);
    else if (d.size() > 6 && memcmp(d.data(), "GIF8", 4) == 0) ok = decodeGif(d, *img);
    if (!ok) return nullptr;
    if (!img->naturalW) { img->naturalW = img->w; img->naturalH = img->h; }
    shrink(*img, maxW, maxH);
    return img;
}
