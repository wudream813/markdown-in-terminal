#include "font.h"

#include "platform.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "../vendor/stb_truetype.h"

namespace mdt {

FontRaster::~FontRaster() {
  delete static_cast<stbtt_fontinfo*>(info_);
  delete static_cast<stbtt_fontinfo*>(info_cjk_);
  ttf_.reset();
  ttf_cjk_.reset();
}

namespace {
const char* kMonoCandidates[] = {
  "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
  "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
  "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
  "/usr/share/fonts/truetype/freefont/FreeMono.ttf",
  "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
  "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
  "/usr/share/fonts/dejavu/DejaVuSansMono.ttf",
  "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
  "/System/Library/Fonts/Menlo.ttc",
  "/System/Library/Fonts/Monaco.ttf",
  "/Library/Fonts/Arial Unicode.ttf",
  "C:/Windows/Fonts/consola.ttf",
  "C:/Windows/Fonts/cour.ttf",
};
// Extra names worth trying, in priority order (matched case-insensitively
// against the file name found in the system font directories).
const char* kPreferredMono[] = {
  "consola", "cascadia", "lucon", "cour", "menlo", "monaco", "dejavu", "liberation",
  "ubuntumono", "ubuntumono", "notosansmono", "jetbrains", "sourcecodepro", "hack", "terminus",
};
const char* kCjkCandidates[] = {
  "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
  "/usr/share/fonts/opentype/noto/NotoSansCJKsc-Regular.otf",
  "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
  "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
  "/usr/share/fonts/truetype/arphic/uming.ttc",
  "/System/Library/Fonts/PingFang.ttc",
  "C:/Windows/Fonts/msyh.ttc",
  "C:/Windows/Fonts/simsun.ttc",
};
// The directories the font search looks at, in order.  Kept in one place so
// the error message can say where it looked instead of only that it failed
// (a container without fonts is the case that message is written for).
std::vector<std::string> font_search_dirs() {
  std::vector<std::string> dirs;
  std::string wf, uf;
  plat::system_font_dirs(wf, uf);
  const char* extra[] = {
    "/usr/share/fonts",
    "/usr/local/share/fonts",
    "/Library/Fonts",                       // macOS (user-installed)
    "/System/Library/Fonts",                // macOS (Menlo, Monaco, ...)
    "/System/Library/Fonts/Supplemental",   // macOS (older system fonts)
  };
  if (!wf.empty()) dirs.push_back(wf);
  if (!uf.empty()) dirs.push_back(uf);
  for (const char* e : extra) dirs.push_back(e);
  return dirs;
}

// Scans the platform font directories and returns candidate paths; on Windows
// this is how the reader finds consola.ttf / msyh.ttc without hard-coded drives.
std::vector<std::string> scan_font_dirs() {
  std::vector<std::string> out;
  std::vector<std::string> dirs = font_search_dirs();
  struct Entry { std::string path; int score; };
  std::vector<Entry> found;
  for (const std::string& dir : dirs) {
    DIR* d = opendir(dir.c_str());
    if (!d) continue;
    while (struct dirent* e = readdir(d)) {
      std::string name = e->d_name;
      std::string low = to_lower(name);
      if (low.size() < 4) continue;
      std::string ext = low.substr(low.size() - 4);
      if (ext != ".ttf" && ext != ".ttc" && ext != ".otf") continue;
      int score = 100;
      for (size_t i = 0; i < sizeof(kPreferredMono) / sizeof(kPreferredMono[0]); i++) {
        if (low.find(kPreferredMono[i]) != std::string::npos) { score = (int)i; break; }
      }
      if (score == 100) continue;
      found.push_back({dir + "/" + name, score});
    }
    closedir(d);
  }
  std::sort(found.begin(), found.end(), [](const Entry& a, const Entry& b) {
    if (a.score != b.score) return a.score < b.score;
    return a.path < b.path;
  });
  for (auto& f : found) out.push_back(f.path);
  return out;
}

std::vector<std::string> cjk_scan() {
  std::vector<std::string> out;
  std::string wf, uf;
  plat::system_font_dirs(wf, uf);
  std::vector<std::string> dirs;
  if (!wf.empty()) dirs.push_back(wf);
  if (!uf.empty()) dirs.push_back(uf);
  dirs.push_back("/usr/share/fonts/opentype/noto");
  dirs.push_back("/usr/share/fonts/truetype/noto");
  dirs.push_back("/System/Library/Fonts");               // PingFang, Hiragino (macOS)
  dirs.push_back("/System/Library/Fonts/Supplemental");  // Songti, STHeiti (macOS)
  const char* keys[] = {"msyh", "msjh", "simsun", "simhei", "notosanscjk", "notoserifcjk",
                        "sourcehansans", "pingfang", "wqy", "uming", "ukai", "hiragino"};
  for (const std::string& dir : dirs) {
    DIR* d = opendir(dir.c_str());
    if (!d) continue;
    while (struct dirent* e = readdir(d)) {
      std::string low = to_lower(e->d_name);
      if (low.size() < 4) continue;
      std::string ext = low.substr(low.size() - 4);
      if (ext != ".ttf" && ext != ".ttc" && ext != ".otf") continue;
      for (const char* k : keys) {
        if (low.find(k) != std::string::npos) { out.push_back(dir + "/" + e->d_name); break; }
      }
    }
    closedir(d);
  }
  return out;
}

// TrueType files are shared between the faces (body, headings) and between
// re-inits after a resize: the same file is read once.
std::shared_ptr<std::vector<uint8_t>> load_font_file(const std::string& path) {
  static std::map<std::string, std::weak_ptr<std::vector<uint8_t>>> cache;
  auto it = cache.find(path);
  if (it != cache.end())
    if (auto sp = it->second.lock()) return sp;
  // read straight into the buffer: a CJK collection is 20 MB, and a string
  // copied into a vector used to cost twice that for a moment
  FILE* f = plat::open_file(path, "rb");
  if (!f) return nullptr;
  auto sp = std::make_shared<std::vector<uint8_t>>();
  uint8_t chunk[1 << 16];
  size_t n;
  if (fseek(f, 0, SEEK_END) == 0) {
    long sz = ftell(f);
    if (sz > 0) sp->reserve((size_t)sz);
    fseek(f, 0, SEEK_SET);
  }
  while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) sp->insert(sp->end(), chunk, chunk + n);
  fclose(f);
  if (sp->size() < 12) return nullptr;
  cache[path] = sp;
  return sp;
}

}  // namespace

bool FontRaster::init(int cell_w, int cell_h, std::string* err) {
  cell_w_ = std::max(4, cell_w);
  cell_h_ = std::max(8, cell_h);
  std::vector<std::string> mono_paths;
  for (const char* p : kMonoCandidates) mono_paths.push_back(p);
  for (auto& p : scan_font_dirs()) mono_paths.push_back(p);
  for (const std::string& p : mono_paths) {
    if (!file_exists(p)) continue;
    auto buf = load_font_file(p);
    if (!buf) continue;
    auto* info = new stbtt_fontinfo();
    int off = stbtt_GetFontOffsetForIndex(buf->data(), 0);
    if (off < 0 || !stbtt_InitFont(info, buf->data(), off)) { delete info; continue; }
    ttf_ = buf;
    info_ = info;
    path_ = p;
    break;
  }
  if (!info_) {
    // Say where it looked and what to install: the usual cause is a container
    // or a minimal system with no fonts at all, and "no font found" alone
    // leaves the reader guessing which of the two it is.
    std::string where;
    for (const std::string& d : font_search_dirs())
      where += (where.empty() ? "" : ", ") + d;
    if (err)
      *err = "no usable monospace font found; looked in " + where +
             ".  Install one (Debian/Ubuntu: fonts-dejavu-core, Fedora: "
             "dejavu-sans-mono-fonts, Alpine: ttf-dejavu, Arch: ttf-dejavu) - "
             "the text reader works without a font, only --screenshot needs one.";
    return false;
  }
  std::vector<std::string> cjk_paths;
  for (const char* p : kCjkCandidates) cjk_paths.push_back(p);
  for (auto& p : cjk_scan()) cjk_paths.push_back(p);
  for (const std::string& p : cjk_paths) {
    if (!file_exists(p)) continue;
    auto buf = load_font_file(p);
    if (!buf) continue;
    auto* info = new stbtt_fontinfo();
    int off = stbtt_GetFontOffsetForIndex(buf->data(), 0);
    if (off < 0 || !stbtt_InitFont(info, buf->data(), off)) { delete info; continue; }
    ttf_cjk_ = buf;
    info_cjk_ = info;
    break;
  }
  // metric fitting: pick the scale so that ascent+descent fills the cell height
  auto* info = (stbtt_fontinfo*)info_;
  float scale = stbtt_ScaleForPixelHeight(info, (float)cell_h_ * 0.98f);
  int a = 0, d = 0, g = 0;
  stbtt_GetFontVMetrics(info, &a, &d, &g);
  asc_ = (int)std::lround(a * scale);
  desc_ = (int)std::lround(-d * scale);
  adv_ = (int)std::lround((stbtt_GetCodepointKernAdvance(info, 'm', 'm') + 0) * 0) + cell_w_;
  ok_ = true;
  return true;
}

const FontRaster::Glyph* FontRaster::glyph(uint32_t cp, bool bold) {
  auto* info = (stbtt_fontinfo*)info_;
  bool use_cjk = info_cjk_ && cp > 0x2E7F;
  if (use_cjk) {
    auto it = cjk_cache_.find(cp);
    if (it != cjk_cache_.end()) return it->second.w ? &it->second : nullptr;
    auto* ci = (stbtt_fontinfo*)info_cjk_;
    // CJK fonts usually declare a much larger ascent+descent than 1 em, so map
    // the em box to the cell height instead of using ScaleForPixelHeight.
    float scale = stbtt_ScaleForMappingEmToPixels(ci, (float)cell_h_ * 0.86f);
    int gi = stbtt_FindGlyphIndex(ci, (int)cp);
    if (!gi) { Glyph empty; cjk_cache_[cp] = empty; return nullptr; }
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(ci, gi, scale, scale, &x0, &y0, &x1, &y1);
    Glyph g;
    g.w = x1 - x0; g.h = y1 - y0; g.off_x = x0; g.off_y = y0;
    if (g.w > 0 && g.h > 0) {
      g.a.assign((size_t)g.w * g.h, 0);
      stbtt_MakeGlyphBitmap(ci, g.a.data(), g.w, g.h, g.w, scale, scale, gi);
    }
    if (getenv("MDT_DEBUG_FONT"))
      fprintf(stderr, "cjk U+%04X gi=%d box=%dx%d\n", cp, gi, g.w, g.h);
    cjk_cache_[cp] = g;
    return g.w ? &cjk_cache_[cp] : nullptr;
  }
  GlyphCacheKey key{cp, bold ? 1 : 0};
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second.w ? &it->second : nullptr;
  float scale = stbtt_ScaleForPixelHeight(info, (float)cell_h_ * 0.98f);
  int gi = stbtt_FindGlyphIndex(info, (int)cp);
  if (!gi && cp == ' ') {
    Glyph g;
    g.w = 0; g.h = 0;
    cache_[key] = g;
    return nullptr;
  }
  int x0, y0, x1, y1;
  stbtt_GetGlyphBitmapBox(info, gi, scale, scale, &x0, &y0, &x1, &y1);
  Glyph g;
  g.w = x1 - x0; g.h = y1 - y0; g.off_x = x0; g.off_y = y0;
  if (g.w > 0 && g.h > 0) {
    g.a.assign((size_t)g.w * g.h, 0);
    stbtt_MakeGlyphBitmap(info, g.a.data(), g.w, g.h, g.w, scale, scale, gi);
    if (bold) {  // cheap synthetic bold: horizontal smear
      std::vector<uint8_t> b = g.a;
      for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w - 1; x++) {
          int v = b[(size_t)y * g.w + x + 1];
          uint8_t& d = g.a[(size_t)y * g.w + x];
          d = (uint8_t)std::min(255, d + v / 2);
        }
    }
  }
  cache_[key] = g;
  return g.w ? &cache_[key] : nullptr;
}

void FontRaster::draw_cell(Image& img, int cx, int cy, uint32_t cp, RGB fg, RGB bg, uint8_t attr) {
  draw_cell_px(img, cx * cell_w_, cy * cell_h_, cp, fg, bg, attr, 0, img.h);
}

void FontRaster::draw_cell_px(Image& img, int px, int py, uint32_t cp, RGB fg, RGB bg,
                              uint8_t attr, int clip_y0, int clip_y1) {
  if (img.empty()) return;
  if (cp == 0) return;  // right half of a wide character: the glyph pass painted it
  int cwid = cp_width(cp);
  RGB use_bg = bg;
  RGB use_fg = fg;
  if (attr & A_REVERSE) std::swap(use_bg, use_fg);
  clip_y0 = std::max(0, clip_y0);
  clip_y1 = std::min(img.h, clip_y1);
  int box_w = cell_w_ * std::max(1, cwid);
  for (int y = 0; y < cell_h_; y++) {
    int yy = py + y;
    if (yy < clip_y0 || yy >= clip_y1) continue;
    for (int x = 0; x < box_w; x++) {
      int xx = px + x;
      if (xx < 0 || xx >= img.w) continue;
      uint8_t* p = &img.rgba[((size_t)yy * img.w + xx) * 4];
      p[0] = use_bg.r; p[1] = use_bg.g; p[2] = use_bg.b; p[3] = 255;
    }
  }
  if (cp == ' ') return;
  int baseline = asc_;
  const Glyph* g = glyph(cp, (attr & A_BOLD) != 0);
  if (!g) return;
  int gx = px + (cp_width(cp) == 2 ? (cell_w_ * 2 - g->w) / 2 : (cell_w_ - g->w) / 2);
  int gy = py + baseline + g->off_y;
  for (int y = 0; y < g->h; y++) {
    int yy = gy + y;
    if (yy < clip_y0 || yy >= clip_y1) continue;
    for (int x = 0; x < g->w; x++) {
      int xx = gx + x;
      if (xx < 0 || xx >= img.w) continue;
      uint8_t a = g->a[(size_t)y * g->w + x];
      if (!a) continue;
      if (attr & A_DIM) a = (uint8_t)(a / 2);
      uint8_t* p = &img.rgba[((size_t)yy * img.w + xx) * 4];
      p[0] = (uint8_t)((use_fg.r * a + p[0] * (255 - a)) / 255);
      p[1] = (uint8_t)((use_fg.g * a + p[1] * (255 - a)) / 255);
      p[2] = (uint8_t)((use_fg.b * a + p[2] * (255 - a)) / 255);
      p[3] = 255;
    }
  }
  if (attr & A_UNDER) {
    int yy = py + asc_ + 1;
    if (yy >= clip_y0 && yy < clip_y1) {
      for (int x = 0; x < cell_w_ * cp_width(cp); x++) {
        int xx = px + x;
        if (xx < 0 || xx >= img.w) continue;
        uint8_t* p = &img.rgba[((size_t)yy * img.w + xx) * 4];
        p[0] = use_fg.r; p[1] = use_fg.g; p[2] = use_fg.b; p[3] = 255;
      }
    }
  }
  if (attr & A_STRIKE) {
    int yy = py + asc_ - cell_h_ / 3;
    if (yy >= clip_y0 && yy < clip_y1) {
      for (int x = 0; x < cell_w_ * cp_width(cp); x++) {
        int xx = px + x;
        if (xx < 0 || xx >= img.w) continue;
        uint8_t* p = &img.rgba[((size_t)yy * img.w + xx) * 4];
        p[0] = use_fg.r; p[1] = use_fg.g; p[2] = use_fg.b; p[3] = 255;
      }
    }
  }
}

}  // namespace mdt

// ======================================================= proportional faces ==
namespace mdt {
namespace {

// Every font file below the search directories, by lower-case file name
// (fonts live in subdirectories on Linux: /usr/share/fonts/truetype/dejavu).
const std::map<std::string, std::string>& font_files() {
  static std::map<std::string, std::string> files;
  static bool done = false;
  if (done) return files;
  done = true;
  std::vector<std::string> dirs = font_search_dirs();
  std::function<void(const std::string&, int)> walk = [&](const std::string& dir, int depth) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> subs;
    while (struct dirent* e = readdir(d)) {
      std::string name = e->d_name;
      if (name.empty() || name[0] == '.') continue;
      std::string low = to_lower(name);
      std::string full = dir + "/" + name;
      if (low.size() > 4) {
        std::string ext = low.substr(low.size() - 4);
        if (ext == ".ttf" || ext == ".ttc" || ext == ".otf") {
          files.emplace(low, full);
          continue;
        }
      }
      if (depth < 4 && plat::is_directory(full)) subs.push_back(full);
    }
    closedir(d);
    for (const std::string& s : subs) walk(s, depth + 1);
  };
  for (const std::string& d : dirs) walk(d, 0);
  return files;
}

// Families in order of preference: the platforms' own first (Segoe UI on
// Windows, Helvetica / Arial on macOS), then the common free ones.  Each
// style lists the file names it goes by ("|"-separated); an empty style is
// synthesised from the regular face.  A ".ttc" regular with no other names
// is a collection whose members are told apart by their subfamily name.
struct Family { const char* reg; const char* bold; const char* ital; const char* bital; };
const Family kSansFamilies[] = {
  {"segoeui.ttf", "segoeuib.ttf", "segoeuii.ttf", "segoeuiz.ttf"},
  {"helvetica.ttc", "", "", ""},
  {"arial.ttf", "arialbd.ttf|arial bold.ttf|arial_bold.ttf",
   "ariali.ttf|arial italic.ttf|arial_italic.ttf",
   "arialbi.ttf|arial bold italic.ttf|arial_bold_italic.ttf"},
  {"dejavusans.ttf", "dejavusans-bold.ttf", "dejavusans-oblique.ttf", "dejavusans-boldoblique.ttf"},
  {"notosans-regular.ttf", "notosans-bold.ttf", "notosans-italic.ttf", "notosans-bolditalic.ttf"},
  {"liberationsans-regular.ttf", "liberationsans-bold.ttf", "liberationsans-italic.ttf",
   "liberationsans-bolditalic.ttf"},
  {"ubuntu-r.ttf", "ubuntu-b.ttf", "ubuntu-ri.ttf", "ubuntu-bi.ttf"},
  {"roboto-regular.ttf", "roboto-bold.ttf", "roboto-italic.ttf", "roboto-bolditalic.ttf"},
  {"opensans-regular.ttf", "opensans-bold.ttf", "opensans-italic.ttf", "opensans-bolditalic.ttf"},
  {"freesans.ttf", "freesansbold.ttf", "freesansoblique.ttf", "freesansboldoblique.ttf"},
};

std::string find_font(const char* names) {
  const auto& files = font_files();
  for (const std::string& n : split(names, '|')) {
    if (n.empty()) continue;
    auto it = files.find(n);
    if (it != files.end()) return it->second;
  }
  return "";
}

// The subfamily ("Regular", "Bold Oblique", ...) of member `index`, lower case.
std::string subfamily(const std::vector<uint8_t>& data, int index) {
  stbtt_fontinfo info;
  int off = stbtt_GetFontOffsetForIndex(data.data(), index);
  if (off < 0 || !stbtt_InitFont(&info, data.data(), off)) return "";
  int len = 0;
  const char* s = stbtt_GetFontNameString(&info, &len, STBTT_PLATFORM_ID_MICROSOFT,
                                          STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, 2);
  std::string out;
  if (s) {
    for (int i = 0; i + 1 < len; i += 2) out += (char)std::tolower((unsigned char)s[i + 1]);
    return out;
  }
  s = stbtt_GetFontNameString(&info, &len, STBTT_PLATFORM_ID_MAC, STBTT_MAC_EID_ROMAN,
                              STBTT_MAC_LANG_ENGLISH, 2);
  if (s)
    for (int i = 0; i < len; i++) out += (char)std::tolower((unsigned char)s[i]);
  return out;
}

// Mathematical alphanumerics (U+1D400-1D7FF) as the plain letter plus the
// style they stand for; 0 when cp is not one of them.
uint32_t fold_math_alnum(uint32_t cp, int* style) {
  if (cp < 0x1D400 || cp > 0x1D7FF) return 0;
  if (cp < 0x1D6A4) {
    static const int st[13] = {1, 2, 3, 2, 3, 0, 0, 1, 0, 1, 2, 3, 0};
    int idx = (int)(cp - 0x1D400), blk = idx / 52, off = idx % 52;
    *style = st[blk];
    return off < 26 ? 'A' + off : 'a' + (off - 26);
  }
  if (cp == 0x1D6A4) { *style = 2; return 0x131; }
  if (cp == 0x1D6A5) { *style = 2; return 0x237; }
  if (cp >= 0x1D6A8 && cp < 0x1D7CA) {
    static const int st[5] = {1, 2, 3, 1, 3};
    static const uint32_t extra[7] = {0x2202, 0x3F5, 0x3D1, 0x3F0, 0x3D5, 0x3F1, 0x3D6};
    int idx = (int)(cp - 0x1D6A8), blk = idx / 58, off = idx % 58;
    *style = st[blk];
    if (off < 17) return 0x391 + off;
    if (off == 17) return 0x3F4;
    if (off < 25) return 0x3A3 + (off - 18);
    if (off == 25) return 0x2207;
    if (off < 51) return 0x3B1 + (off - 26);
    return extra[off - 51];
  }
  if (cp == 0x1D7CA) { *style = 1; return 0x3DC; }
  if (cp == 0x1D7CB) { *style = 1; return 0x3DD; }
  if (cp >= 0x1D7CE) {
    static const int st[5] = {1, 0, 0, 1, 0};
    int idx = (int)(cp - 0x1D7CE);
    *style = st[idx / 10];
    return '0' + idx % 10;
  }
  return 0;
}

// "dir/Foo-Regular.ttf": the bold, italic and bold italic files of the same
// family in the same directory, by the usual naming schemes.
void sibling_styles(const std::string& path, std::string files[4]) {
  size_t slash = path.find_last_of("/\\");
  std::string dir = slash == std::string::npos ? "." : path.substr(0, slash);
  std::string name = to_lower(slash == std::string::npos ? path : path.substr(slash + 1));
  size_t dot = name.find_last_of('.');
  if (dot == std::string::npos) return;
  std::string stem = name.substr(0, dot), ext = name.substr(dot);
  for (const char* suf : {"-regular", "_regular", " regular", "regular", "-roman", "-book", "-r"}) {
    size_t n = strlen(suf);
    if (stem.size() > n && stem.compare(stem.size() - n, n, suf) == 0) { stem.resize(stem.size() - n); break; }
  }
  std::map<std::string, std::string> here;   // lower-case name -> real name
  if (DIR* d = opendir(dir.c_str())) {
    while (struct dirent* e = readdir(d)) here.emplace(to_lower(e->d_name), e->d_name);
    closedir(d);
  }
  static const char* const kSuffix[4][6] = {
    {nullptr},
    {"-bold", "bold", "_bold", " bold", "-b", "bd"},
    {"-italic", "-oblique", "italic", "_italic", " italic", "-it"},
    {"-bolditalic", "-boldoblique", "bolditalic", "_bolditalic", " bold italic", "-bi"},
  };
  for (int st = 1; st < 4; st++)
    for (const char* suf : kSuffix[st]) {
      auto it = here.find(stem + suf + ext);
      if (it != here.end()) { files[st] = dir + "/" + it->second; break; }
    }
}

}  // namespace

PropFont::~PropFont() {
  for (Face& f : faces_) delete static_cast<stbtt_fontinfo*>(f.info);
  delete static_cast<stbtt_fontinfo*>(cjk_.info);
}

bool PropFont::load_face(Face& f, const std::string& path, int index) {
  auto data = load_font_file(path);
  if (!data) return false;
  auto* info = new stbtt_fontinfo();
  int off = stbtt_GetFontOffsetForIndex(data->data(), index);
  if (off < 0 || !stbtt_InitFont(info, data->data(), off)) { delete info; return false; }
  f.data = data;
  f.info = info;
  return true;
}

bool PropFont::init(const std::string& want, double px_h, std::string* err) {
  for (Face& f : faces_) { delete static_cast<stbtt_fontinfo*>(f.info); f = Face(); }
  delete static_cast<stbtt_fontinfo*>(cjk_.info);
  cjk_ = Face();
  cache_.clear();
  for (auto& row : ascii_adv_) for (int& v : row) v = -1;
  px_h_ = std::max(6.0, px_h);
  embolden_ = std::max(1, (int)std::lround(px_h_ / 20.0));

  std::string files[4];
  int index[4] = {0, 0, 0, 0};
  if (!want.empty() && want != "sans") {
    // a file of the reader's choice, and its family's other styles when they
    // sit next to it ("Foo-Regular.ttf" -> "Foo-Bold.ttf", ...); whatever is
    // missing is synthesised
    files[0] = want;
    sibling_styles(want, files);
  } else {
    for (const Family& fam : kSansFamilies) {
      std::string reg = find_font(fam.reg);
      if (reg.empty()) continue;
      files[0] = reg;
      if (!*fam.bold && to_lower(reg).size() > 4 && to_lower(reg).substr(reg.size() - 4) == ".ttc") {
        // a collection: pick the members by subfamily name
        auto data = load_font_file(reg);
        int n = data ? stbtt_GetNumberOfFonts(data->data()) : 0;
        bool found[4] = {false, false, false, false};
        for (int i = 0; i < n && i < 32; i++) {
          std::string sub = subfamily(*data, i);
          int st = -1;
          if (sub == "regular" || sub == "roman" || sub == "book") st = 0;
          else if (sub == "bold") st = 1;
          else if (sub == "italic" || sub == "oblique") st = 2;
          else if (sub == "bold italic" || sub == "bold oblique") st = 3;
          if (st < 0 || found[st]) continue;
          found[st] = true;
          files[st] = reg;
          index[st] = i;
        }
        for (int st = 1; st < 4; st++) if (!found[st]) files[st].clear();
      } else {
        files[1] = find_font(fam.bold);
        files[2] = find_font(fam.ital);
        files[3] = find_font(fam.bital);
      }
      break;
    }
  }
  if (files[0].empty() || !load_face(faces_[0], files[0], index[0])) {
    if (err)
      *err = files[0].empty() ? "no proportional font found (DejaVu Sans, Noto Sans, Segoe UI, Arial, ...)"
                              : "cannot read the font " + files[0];
    return false;
  }
  path_ = files[0];
  for (int s = 1; s < 4; s++) {
    if (!files[s].empty() && load_face(faces_[s], files[s], index[s])) continue;
    // bold italic falls back to the bold or the italic file before the regular one
    int from = 0;
    if (s == 3 && faces_[1].data && !faces_[1].synth_bold) from = 1;
    else if (s == 3 && faces_[2].data && !faces_[2].synth_italic) from = 2;
    load_face(faces_[s], from ? files[from] : files[0], from ? index[from] : index[0]);
    faces_[s].synth_bold = (s & Bold) && from != 1;
    faces_[s].synth_italic = (s & Italic) && from != 2;
    if (from == 1) faces_[s].synth_bold = false;
    if (from == 2) faces_[s].synth_italic = false;
  }
  // ascent + descent of the regular face fill px_h, like FontRaster's cell fit
  auto* info = static_cast<stbtt_fontinfo*>(faces_[0].info);
  float scale0 = stbtt_ScaleForPixelHeight(info, (float)px_h_);
  int a = 0, d = 0, g = 0;
  stbtt_GetFontVMetrics(info, &a, &d, &g);
  asc_ = (int)std::lround(a * scale0);
  desc_ = (int)std::lround(-d * scale0);
  // the other styles at the same em size as the regular face
  float em_px = scale0 / stbtt_ScaleForMappingEmToPixels(info, 1.0f);
  for (Face& f : faces_)
    if (f.info) f.scale = stbtt_ScaleForMappingEmToPixels(static_cast<stbtt_fontinfo*>(f.info), em_px);

  std::vector<std::string> cjk_paths;
  for (const char* p : kCjkCandidates) cjk_paths.push_back(p);
  for (auto& p : cjk_scan()) cjk_paths.push_back(p);
  for (const std::string& p : cjk_paths) {
    if (!file_exists(p)) continue;
    if (!load_face(cjk_, p, 0)) continue;
    // CJK fonts declare a larger ascent + descent than 1 em: map the em box,
    // the way FontRaster does (0.86 of the cell = 0.88 of px_h)
    cjk_.scale = stbtt_ScaleForMappingEmToPixels(static_cast<stbtt_fontinfo*>(cjk_.info),
                                                 (float)(px_h_ * 0.88));
    break;
  }
  return true;
}

const PropFont::Glyph& PropFont::glyph(uint32_t cp, int style) {
  style &= 3;
  uint64_t key = ((uint64_t)cp << 2) | (uint64_t)style;
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second;

  // which face draws it
  const Face* f = &faces_[style];
  Face cjk_tmp;
  int gi = stbtt_FindGlyphIndex(static_cast<stbtt_fontinfo*>(f->info), (int)cp);
  if (!gi) {
    int fs = 0;
    if (uint32_t base = fold_math_alnum(cp, &fs)) {
      const Glyph& g = glyph(base, style | fs);
      Glyph copy = g;
      return cache_[key] = std::move(copy);
    }
    if (cjk_.info) {
      int gj = stbtt_FindGlyphIndex(static_cast<stbtt_fontinfo*>(cjk_.info), (int)cp);
      if (gj) {
        cjk_tmp = cjk_;
        cjk_tmp.synth_bold = (style & Bold) != 0;
        cjk_tmp.synth_italic = (style & Italic) != 0;
        f = &cjk_tmp;
        gi = gj;
      }
    }
  }
  auto* info = static_cast<stbtt_fontinfo*>(f->info);
  Glyph g;
  int adv = 0, lsb = 0;
  stbtt_GetGlyphHMetrics(info, gi, &adv, &lsb);
  g.adv_u = (int)std::lround(adv * f->scale * 64.0);
  if (f->synth_bold) g.adv_u += embolden_ * 64;
  int x0, y0, x1, y1;
  stbtt_GetGlyphBitmapBox(info, gi, f->scale, f->scale, &x0, &y0, &x1, &y1);
  int w = x1 - x0, h = y1 - y0;
  if (w > 0 && h > 0 && cp != ' ') {
    std::vector<uint8_t> a((size_t)w * h, 0);
    stbtt_MakeGlyphBitmap(info, a.data(), w, h, w, f->scale, f->scale, gi);
    int ox = x0;
    if (f->synth_italic) {
      // shear: rows above the baseline move right (12 degrees)
      const double k = 0.21;
      int smin = (int)std::floor(-(y0 + h - 1) * k), smax = (int)std::ceil(-y0 * k);
      int nw = w + (smax - smin);
      std::vector<uint8_t> b((size_t)nw * h, 0);
      for (int y = 0; y < h; y++) {
        double sh = -(y0 + y) * k - smin;
        int si = (int)std::floor(sh);
        double fr = sh - si;
        for (int x = 0; x < w; x++) {
          int v = a[(size_t)y * w + x];
          if (!v) continue;
          int x1i = x + si;
          int v0 = (int)std::lround(v * (1 - fr)), v1 = v - v0;
          if (x1i >= 0 && x1i < nw) b[(size_t)y * nw + x1i] = (uint8_t)std::min(255, b[(size_t)y * nw + x1i] + v0);
          if (x1i + 1 < nw) b[(size_t)y * nw + x1i + 1] = (uint8_t)std::min(255, b[(size_t)y * nw + x1i + 1] + v1);
        }
      }
      a.swap(b);
      w = nw;
      ox += smin;
    }
    if (f->synth_bold) {
      int n = embolden_;
      int nw = w + n;
      std::vector<uint8_t> b((size_t)nw * h, 0);
      for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
          int v = a[(size_t)y * w + x];
          if (!v) continue;
          for (int k = 0; k <= n; k++) {
            uint8_t& d = b[(size_t)y * nw + x + k];
            d = (uint8_t)std::max<int>(d, v);
          }
        }
      a.swap(b);
      w = nw;
    }
    g.w = w;
    g.h = h;
    g.off_x = ox;
    g.off_y = y0;
    g.a.swap(a);
  }
  return cache_[key] = std::move(g);
}

int PropFont::advance_u(uint32_t cp, int style) {
  style &= 3;
  if (cp < 128) {
    int& v = ascii_adv_[style][cp];
    if (v < 0) v = glyph(cp, style).adv_u;
    return v;
  }
  if (cp_width(cp) <= 0 && cp != 0x200B) return 0;  // combining marks ride on the previous glyph
  return glyph(cp, style).adv_u;
}

long PropFont::text_u(const std::string& s, int style) {
  long u = 0;
  size_t i = 0;
  while (i < s.size()) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) { u += advance_u(c, style); i++; continue; }
    u += advance_u(utf8_next(s, i), style);
  }
  return u;
}

long PropFont::draw(Image& img, long pen_u, int base_y, const std::string& s, int style, RGB fg,
                    bool dim, int clip_y0, int clip_y1) {
  clip_y0 = std::max(0, clip_y0);
  clip_y1 = std::min(img.h, clip_y1);
  size_t i = 0;
  while (i < s.size()) {
    uint32_t cp = utf8_next(s, i);
    int adv = advance_u(cp, style);
    const Glyph& g = glyph(cp, style);
    if (!g.a.empty()) {
      // a combining mark (no advance) centres over the previous character
      long at = adv ? pen_u : pen_u - 32 * 8;
      int gx = (int)((at + 32) >> 6) + g.off_x;
      int gy = base_y + g.off_y;
      for (int y = 0; y < g.h; y++) {
        int yy = gy + y;
        if (yy < clip_y0 || yy >= clip_y1) continue;
        uint8_t* row = &img.rgba[(size_t)yy * img.w * 4];
        for (int x = 0; x < g.w; x++) {
          int xx = gx + x;
          if (xx < 0 || xx >= img.w) continue;
          int a = g.a[(size_t)y * g.w + x];
          if (!a) continue;
          if (dim) a /= 2;
          uint8_t* p = row + (size_t)xx * 4;
          p[0] = (uint8_t)((fg.r * a + p[0] * (255 - a)) / 255);
          p[1] = (uint8_t)((fg.g * a + p[1] * (255 - a)) / 255);
          p[2] = (uint8_t)((fg.b * a + p[2] * (255 - a)) / 255);
          p[3] = 255;
        }
      }
    }
    pen_u += adv;
  }
  return pen_u;
}

bool PropFonts::init(const std::string& w, int cw, int ch, std::string* err) {
  if (body.ok() && cw == cell_w && ch == cell_h && w == want) return true;
  double px = ch * 0.98;
  if (!body.init(w, px, err) || !h1.init(w, px * kH1, err) || !h2.init(w, px * kH2, err))
    return false;
  cell_w = cw;
  cell_h = ch;
  want = w;
  return true;
}

}  // namespace mdt
