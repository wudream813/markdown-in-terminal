// font.h : small TrueType text rasteriser used by --screenshot (pure stb_truetype).
#pragma once
#include <tuple>   // libc++'s <map> needs std::forward_as_tuple (Xcode 15+)
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "image.h"
#include "term.h"
#include "util.h"

namespace mdt {

class FontRaster {
 public:
  FontRaster() = default;
  FontRaster(const FontRaster&) = delete;
  FontRaster& operator=(const FontRaster&) = delete;
  ~FontRaster();  // frees the stbtt_fontinfo objects handed to info_/info_cjk_

  // Loads the first usable monospace font (or a CJK fallback for wide glyphs).
  bool init(int cell_w, int cell_h, std::string* err = nullptr);
  bool ok() const { return ok_; }
  const std::string& path() const { return path_; }

  // Draws one code point into the cell box using the given colours.
  void draw_cell(Image& img, int cx, int cy, uint32_t cp, RGB fg, RGB bg, uint8_t attr);
  // Same at a pixel origin, painting only rows [clip_y0, clip_y1): the page
  // renderer draws enlarged headings at arbitrary cell positions and must not
  // spill them into the status bar.
  void draw_cell_px(Image& img, int px, int py, uint32_t cp, RGB fg, RGB bg, uint8_t attr,
                    int clip_y0, int clip_y1);
  int cell_w() const { return cell_w_; }
  int cell_h() const { return cell_h_; }
  int advance() const { return adv_; }
  int ascent() const { return asc_; }
  int descriptor() const { return desc_; }
  bool cjk_loaded() const { return info_cjk_ != nullptr; }

 private:
  struct GlyphCacheKey { uint32_t cp; int bold; bool operator<(const GlyphCacheKey& o) const { return cp != o.cp ? cp < o.cp : bold < o.bold; } };
  struct Glyph {
    int w = 0, h = 0, off_x = 0, off_y = 0;
    std::vector<uint8_t> a;
  };
  const Glyph* glyph(uint32_t cp, bool bold);

  std::shared_ptr<std::vector<uint8_t>> ttf_, ttf_cjk_;   // shared with every face (load_font_file)
  void* info_ = nullptr;      // stbtt_fontinfo*
  void* info_cjk_ = nullptr;  // stbtt_fontinfo*
  std::map<GlyphCacheKey, Glyph> cache_;
  std::map<uint32_t, Glyph> cjk_cache_;
  bool ok_ = false;
  int cell_w_ = 8, cell_h_ = 16, asc_ = 12, desc_ = 4, adv_ = 8;
  std::string path_;
};


// A proportional face for the page renderer (--render=image): the body text
// and the enlarged headings.  The layout measures with advance_u()/text_u()
// and page.cpp draws with draw(), which steps the pen by exactly the same
// advances, so a line is drawn exactly as wide as it was laid out.  Lengths
// are in 1/64 pixel ("u") so that rounding does not pile up along a line.
//
// The font comes from the system (DejaVu Sans, Noto Sans, Segoe UI, Arial,
// Helvetica, ...) or from a file; a style the family has no file for (bold,
// italic) is synthesised.  A character the face lacks is taken from the CJK
// fallback, and mathematical alphanumerics (U+1D400-1D7FF) fold to the plain
// letter in the matching style.
class PropFont {
 public:
  enum { Bold = 1, Italic = 2 };   // style bits
  PropFont() = default;
  PropFont(const PropFont&) = delete;
  PropFont& operator=(const PropFont&) = delete;
  ~PropFont();

  // want: "sans" (search the system) or the path of a .ttf/.otf/.ttc.
  // px_h: the pixel height ascent + descent is fitted to (0.98 of a cell for
  // the body, like FontRaster, so the baseline sits where the text mode has it).
  bool init(const std::string& want, double px_h, std::string* err = nullptr);
  bool ok() const { return faces_[0].info != nullptr; }
  const std::string& path() const { return path_; }
  int ascent() const { return asc_; }
  int descent() const { return desc_; }

  int advance_u(uint32_t cp, int style);
  long text_u(const std::string& s, int style);
  // Draws `s` with its pen starting at pen_u (1/64 px, image coordinates) on
  // the baseline `base_y`, painting only rows [clip_y0, clip_y1).  Returns the
  // pen after the last character.
  long draw(Image& img, long pen_u, int base_y, const std::string& s, int style, RGB fg,
            bool dim, int clip_y0, int clip_y1);

 private:
  struct Face {
    std::shared_ptr<std::vector<uint8_t>> data;
    void* info = nullptr;      // stbtt_fontinfo*
    float scale = 0;
    bool synth_bold = false, synth_italic = false;
  };
  struct Glyph {
    int w = 0, h = 0, off_x = 0, off_y = 0;
    int adv_u = 0;
    std::vector<uint8_t> a;
  };
  const Glyph& glyph(uint32_t cp, int style);
  bool load_face(Face& f, const std::string& path, int index);

  Face faces_[4];   // indexed by style; missing styles share the regular data
  Face cjk_;
  std::unordered_map<uint64_t, Glyph> cache_;
  int ascii_adv_[4][128];
  int asc_ = 0, desc_ = 0;
  double px_h_ = 16;
  int embolden_ = 1;  // pixels the synthetic bold smears
  std::string path_;
};

// The faces one page layout needs: body text, level 1 and level 2 headings.
struct PropFonts {
  static constexpr double kH1 = 2.0, kH2 = 1.5;
  PropFont body, h1, h2;
  int cell_w = 0, cell_h = 0;
  std::string want;
  PropFont* face(int f) { return f == 1 ? &h1 : f == 2 ? &h2 : &body; }
  bool init(const std::string& want, int cell_w, int cell_h, std::string* err = nullptr);
};

}  // namespace mdt
