// render.cpp : layout + drawing for DocView.
#include "render.h"

#include "font.h"

#include "platform.h"

#include <algorithm>
#include <climits>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace mdt {

// ============================================================ highlighting ==
namespace {
struct LangDef {
  const char* ext;
  const char* keywords;
  bool hash_comment;
  bool slash_comment;
  bool backtick_string;
};
const LangDef kLangs[] = {
  {"c",   "auto break case char const continue default do double else enum extern float for goto if inline int long register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while class namespace template typename public private protected virtual override new delete nullptr using try catch throw constexpr bool true false", true, true, false},
  {"cpp", "auto break case char const continue default do double else enum extern float for goto if inline int long register return short signed sizeof static struct switch typedef union unsigned void volatile while class namespace template typename public private protected virtual override new delete nullptr using try catch throw constexpr bool true false std string vector map set unique_ptr shared_ptr const auto", true, true, false},
  {"py",  "and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield None True False self", true, false, false},
  {"js",  "var let const function return if else for while do break continue new delete typeof instanceof class extends super this null undefined true false try catch finally throw async await import export from default of in", false, true, true},
  {"rust","fn let mut const struct enum impl trait pub use mod match if else while for loop return break continue unsafe where async await move ref self Self true false as dyn box", false, true, false},
  {"go",  "func var const type struct interface map chan package import return if else for range go defer select switch case default break continue nil true false", false, true, true},
  {"sh",  "if then else elif fi for while do done case esac function return export local echo cd exit set unset source alias", true, false, false},
  {"json","true false null", false, false, false},
};
const LangDef* lang_for(const std::string& lang) {
  std::string l = to_lower(lang);
  if (l.empty()) return nullptr;
  if (l == "c++" || l == "cc" || l == "cxx" || l == "hpp" || l == "h++" ) l = "cpp";
  if (l == "c" || l == "h") l = "c";
  if (l == "python" || l == "py3") l = "py";
  if (l == "javascript" || l == "ts" || l == "typescript" || l == "jsx" || l == "tsx") l = "js";
  if (l == "rs") l = "rust";
  if (l == "golang") l = "go";
  if (l == "bash" || l == "zsh" || l == "console" || l == "shell") l = "sh";
  for (auto& d : kLangs) if (l == d.ext) return &d;
  return nullptr;
}
bool is_word_char(char c) { return isalnum((unsigned char)c) || c == '_'; }
}  // namespace

CodeHighlight highlight_code(const std::string& code, const std::string& lang, const Theme& th) {
  CodeHighlight out;
  const LangDef* def = lang_for(lang);
  if (!def) return out;
  RGB kw{197, 134, 192};      // keywords
  RGB str{152, 195, 121};     // strings
  RGB com{128, 134, 148};     // comments
  RGB num{209, 154, 102};     // numbers
  RGB typ{86, 182, 194};      // types / builtins
  auto lines = split_lines(code);
  out.colors.resize(lines.size());
  bool in_block_comment = false;
  for (size_t li = 0; li < lines.size(); li++) {
    const std::string& l = lines[li];
    auto& row = out.colors[li];
    row.assign(l.size(), RGB{0, 0, 0});
    size_t i = 0;
    bool in_string = false, in_char = false;
    while (i < l.size()) {
      char c = l[i];
      if (in_block_comment) {
        row[i] = com;
        if (c == '*' && i + 1 < l.size() && l[i + 1] == '/') { row[i + 1] = com; i += 2; in_block_comment = false; continue; }
        i++;
        continue;
      }
      if (in_string || in_char) {
        row[i] = str;
        out.any = true;
        if (c == '\\' && i + 1 < l.size()) { row[i + 1] = str; i += 2; continue; }
        if ((in_string && c == '"') || (in_char && c == '\'')) { in_string = in_char = false; }
        i++;
        continue;
      }
      if (def->slash_comment && c == '/' && i + 1 < l.size() && l[i + 1] == '/') {
        for (size_t k = i; k < l.size(); k++) row[k] = com;
        out.any = true;
        break;
      }
      if (def->slash_comment && c == '/' && i + 1 < l.size() && l[i + 1] == '*') {
        in_block_comment = true;
        row[i] = row[i + 1] = com;
        i += 2;
        continue;
      }
      if (def->hash_comment && c == '#') {
        for (size_t k = i; k < l.size(); k++) row[k] = com;
        out.any = true;
        break;
      }
      if (c == '"' || c == '\'' || (def->backtick_string && c == '`')) {
        in_string = (c == '"' || c == '`');
        in_char = (c == '\'');
        row[i] = str;
        out.any = true;
        i++;
        continue;
      }
      if (isdigit((unsigned char)c) && (i == 0 || !is_word_char(l[i - 1]))) {
        size_t k = i;
        while (k < l.size() && (isalnum((unsigned char)l[k]) || l[k] == '.' || l[k] == 'x' || l[k] == '_')) k++;
        for (size_t j = i; j < k; j++) row[j] = num;
        out.any = true;
        i = k;
        continue;
      }
      if (isalpha((unsigned char)c) || c == '_') {
        size_t k = i;
        while (k < l.size() && is_word_char(l[k])) k++;
        std::string word = l.substr(i, k - i);
        std::string kwlist = def->keywords;
        bool is_kw = false;
        size_t p = 0;
        while (p < kwlist.size()) {
          size_t e = kwlist.find(' ', p);
          std::string kwn = kwlist.substr(p, e == std::string::npos ? std::string::npos : e - p);
          if (!kwn.empty() && kwn == word) { is_kw = true; break; }
          if (e == std::string::npos) break;
          p = e + 1;
        }
        if (is_kw) {
          for (size_t j = i; j < k; j++) row[j] = kw;
          out.any = true;
        } else if (!word.empty() && isupper((unsigned char)word[0]) && word.find('_') == std::string::npos) {
          for (size_t j = i; j < k; j++) row[j] = typ;
          out.any = true;
        }
        i = k;
        continue;
      }
      i++;
    }
  }
  (void)th;
  return out;
}

// ============================================================== DocView =====
int DocView::em_px() const {
  if (opt_.em_px_override > 0) return opt_.em_px_override;
  int ch = term_ ? term_->caps.px_cell_h() : 16;
  return std::max(8, (int)std::lround(ch * 0.85));
}
int DocView::cell_baseline_px() const {
  int ch = term_ ? term_->caps.px_cell_h() : 16;
  return (int)std::lround(ch * theme_.baseline);
}
int DocView::cell_w() const { return term_ ? term_->caps.px_cell_w() : 8; }
int DocView::cell_h() const { return term_ ? term_->caps.px_cell_h() : 16; }

DocView::LayoutStats DocView::layout_stats() const {
  LayoutStats st;
  st.rows = total_rows_;
  st.blocks = (int)layout_.size();
  for (const auto& bl : layout_) {
    st.lines += bl.lines.size();
    for (const auto& l : bl.lines) {
      st.runs += l.runs.size();
      st.cells += l.cells.size();
      for (const auto& run : l.runs) st.run_bytes += run.text.capacity();
    }
  }
  return st;
}

// Link targets of the laid-out runs, one copy per distinct URL for the whole
// session (a reload adds only the URLs it did not see before).
static std::vector<std::string>& link_pool() {
  static std::vector<std::string> v;
  return v;
}

DocView::RunStyle::RunStyle(const Span& s)
    : kind(s.kind), bold(s.bold), italic(s.italic), strike(s.strike), underline(s.underline),
      dim(s.dim), is_link(s.is_link), has_color(s.has_color), color(s.color) {
  if (s.link.empty()) return;
  static std::unordered_map<std::string, int> index;
  auto it = index.find(s.link);
  if (it != index.end()) { link_id = it->second; return; }
  link_id = (int)link_pool().size();
  link_pool().push_back(s.link);
  index.emplace(s.link, link_id);
}

const std::string& DocView::RunStyle::link() const {
  static const std::string none;
  return link_id < 0 ? none : link_pool()[(size_t)link_id];
}

void DocView::struct_sizes(size_t* block, size_t* span, size_t* line, size_t* run, size_t* cell) {
  if (block) *block = sizeof(Block);
  if (span) *span = sizeof(Span);
  if (line) *line = sizeof(Line);
  if (run) *run = sizeof(Run);
  if (cell) *cell = sizeof(TCell);
}

void DocView::set_document(MdDocument doc, const std::string& path, const std::string& base_dir) {
  doc_ = std::move(doc);
  path_ = path;
  base_dir_ = base_dir;
  assets_.clear();
  asset_map_.clear();
  scroll_ = 0;
  relayout();
}

// Drops the document and its layout before a reload parses the new file, so
// that the old and the new copy of a big document never live side by side
// (an 11 MB file: 690 MB peak instead of 456 MB).
void DocView::release() {
  doc_ = MdDocument();
  std::vector<BlockLayout>().swap(layout_);
  clip_cache_.clear();
  assets_.clear();
  asset_map_.clear();
  images_.clear();
  total_rows_ = 0;
  next_row_ = 0;
}

void DocView::set_width(int cols) {
  if (cols == cols_) return;
  cols_ = cols;
  relayout();
}

// ------------------------------------------------------------- assets -------
std::shared_ptr<DocView::ImageAsset> DocView::sub_variant(const ImageAsset& a, int clip_top,
                                                          int vis_h) {
  int chh = std::max(1, cell_h());
  if (clip_top < 0) clip_top = 0;
  if (clip_top >= a.px_h) clip_top = a.px_h - 1;
  if (vis_h <= 0 || vis_h > a.px_h - clip_top) vis_h = a.px_h - clip_top;
  vis_h = std::max(chh, (vis_h / chh) * chh);   // stay on the cell grid
  auto key = std::make_tuple(&a, clip_top, vis_h);
  auto it = clip_cache_.find(key);
  if (it != clip_cache_.end()) return it->second;
  auto ca = std::make_shared<ImageAsset>(a);
  ca->rgba.assign((size_t)a.px_w * vis_h * 4, 0);
  for (int y = 0; y < vis_h; y++)
    memcpy(&ca->rgba[(size_t)y * a.px_w * 4],
           &a.rgba[(size_t)(y + clip_top) * a.px_w * 4], (size_t)a.px_w * 4);
  ca->px_h = vis_h;
  ca->rows = vis_h / chh;
  ca->baseline_px = a.baseline_px - clip_top;
  ca->png = png_encode(ca->rgba.data(), ca->px_w, vis_h);
  clip_cache_[key] = ca;
  return ca;
}

std::shared_ptr<DocView::ImageAsset> DocView::make_canvas(Image& img, int cols, int rows,
                                                          int target_w_px, int target_h_px,
                                                          double baseline_px, int ink_y) {
  auto a = std::make_shared<ImageAsset>();
  int cw = std::max(1, cell_w()), chh = std::max(1, cell_h());
  int canvas_w = std::max(1, target_w_px);
  int canvas_h = std::max(1, target_h_px);
  bool pad = (canvas_w > img.w + 1 || canvas_h > img.h + 1);
  if (canvas_w == img.w && canvas_h == img.h) {
    a->rgba = img.rgba;
  } else {
    a->rgba.assign((size_t)canvas_w * canvas_h * 4, 0);
    int ox = pad ? (canvas_w - img.w) / 2 : 0;
    int oy = pad ? (canvas_h - img.h) / 2 : 0;
    if (ink_y != -1000000) { oy = ink_y; pad = true; }   // caller bakes the offset
    // when not padding, scale the source to exactly the canvas size (keeps aspect
    // because the caller computed both dimensions from the same ratio)
    if (!pad && (img.w != canvas_w || img.h != canvas_h)) {
      Image sc = img.scaled(canvas_w, canvas_h);
      if (!sc.empty()) { a->rgba = sc.rgba; img = sc; }
    } else {
      for (int y = 0; y < img.h; y++) {
        if (y + oy < 0 || y + oy >= canvas_h) continue;
        memcpy(&a->rgba[((size_t)(y + oy) * canvas_w + std::max(0, ox)) * 4],
               &img.rgba[(size_t)y * img.w * 4],
               (size_t)std::min(img.w, canvas_w) * 4);
      }
    }
  }
  a->px_w = canvas_w;
  a->px_h = canvas_h;
  a->cols = cols;
  a->rows = rows;
  a->baseline_px = baseline_px;
  a->png = png_encode(a->rgba.data(), a->px_w, a->px_h);
  (void)cw; (void)chh;
  return a;
}

// Cheap TeX size estimate used before the real typesetting happens.
void DocView::estimate_math_size(const std::string& tex, bool display, int& w, int& h) {
  double em = em_px();
  double width = 0;
  for (size_t i = 0; i < tex.size();) {
    if (tex[i] == '\\') {
      size_t j = i + 1;
      while (j < tex.size() && isalpha((unsigned char)tex[j])) j++;
      std::string cmd = tex.substr(i, j - i);
      ((void)0);
      width += (cmd == "\\frac" || cmd == "\\dfrac" || cmd == "\\tfrac" || cmd == "\\sum" ||
                cmd == "\\int" || cmd == "\\prod" || cmd == "\\sqrt" || cmd == "\\lim" ||
                cmd == "\\begin")
                   ? 1.0 * em
                   : 0.75 * em;
      i = (j > i + 1) ? j : i + 2;
      continue;
    }
    char c = tex[i++];
    if (c == '^' || c == '_') width += 0.25 * em;
    else if (c == '{' || c == '}') continue;
    else if (c == ' ' || c == '&' || c == ',') width += 0.25 * em;
    else if (isupper((unsigned char)c)) width += 0.62 * em;
    else if (isalnum((unsigned char)c)) width += 0.5 * em;
    else width += 0.4 * em;
  }
  width *= 1.12;
  double height = display ? 2.6 * em : 1.05 * em;
  w = std::max(4, (int)std::lround(width));
  h = std::max(4, (int)std::lround(height));
}

std::shared_ptr<DocView::ImageAsset> DocView::asset_for_math(const std::string& tex, bool display,
                                                             int max_w_px, int max_h_px,
                                                             bool allow_pending, bool force) {
  std::string key = fmt("M|%d|%d|%d|%s", display ? 1 : 0, max_w_px, max_h_px, tex.c_str());
  if (opt_.text_math) {  // user asked for plain Unicode formulas
    auto a = std::make_shared<ImageAsset>();
    a->source = tex;
    a->failed = true;
    a->err = "text maths";
    asset_map_[key] = a;
    return a;
  }
  if (!force) {
    auto it = asset_map_.find(key);
    if (it != asset_map_.end()) return it->second;
  }
  if (lazy_metrics_ && allow_pending && math_) {
    MathMetrics probe;
    if (!math_->metrics_cached(tex, display, em_px(), &probe)) {
      // defer the real typesetting until the formula is actually visible
      auto p = std::make_shared<ImageAsset>();
      p->source = tex;
      p->pending = true;
      p->is_display = display;
      p->max_w = max_w_px;
      p->max_h = max_h_px;
      int ew = 0, eh = 0;
      estimate_math_size(tex, display, ew, eh);
      double scale = 1.0;
      if (ew > max_w_px) scale = (double)max_w_px / ew;
      if (eh * scale > max_h_px) scale = (double)max_h_px / eh;
      p->px_w = std::max(4, (int)std::lround(ew * scale));
      p->px_h = std::max(4, (int)std::lround(eh * scale));
      int cw = std::max(1, cell_w()), chh = std::max(1, cell_h());
      p->cols = std::max(1, (int)std::ceil((double)p->px_w / cw));
      p->rows = std::max(1, (int)std::ceil((double)p->px_h / chh));
      p->px_w = p->cols * cw;   // same snap as the real asset (see below)
      p->px_h = p->rows * chh;
      // the placeholder has to sit on the same cell row as the real bitmap,
      // otherwise the layout jumps when the formula is finally typeset
      p->baseline_px = display ? 0 : cell_baseline_px();
      asset_map_[key] = p;
      return p;
    }
  }
  auto a = std::make_shared<ImageAsset>();
  a->source = tex;
  if (!math_) {
    a->failed = true;
    a->err = "math disabled";
    asset_map_[key] = a;
    return a;
  }
  double em = em_px();
  MathMetrics m = math_->metrics(tex, display, em);
  if (!m.ok) {
    a->failed = true;
    a->err = "cannot typeset";
    if (getenv("MDT_DEBUG_SVG")) fprintf(stderr, "[mdt] asset: no metrics for: %s\n", tex.c_str());
    asset_map_[key] = a;
    return a;
  }
  // fit box
  double scale = 1.0;
  if (m.px_w > max_w_px) scale = max_w_px / m.px_w;
  if (m.px_h * scale > max_h_px) scale = max_h_px / m.px_h;
  int ink_w = std::max(2, (int)std::ceil(m.px_w * scale));
  int ink_h = std::max(2, (int)std::ceil(m.px_h * scale));
  int cw = std::max(1, cell_w()), chh = std::max(1, cell_h());
  // Rasterise onto the exact cell grid: cols*cw by rows*chh pixels.  Anything
  // else makes the terminal rescale the bitmap to fit whole cells, which is
  // what makes formulas look soft.
  int w = std::max(cw, (int)std::ceil((double)ink_w / cw) * cw);
  int h = std::max(chh, (int)std::ceil((double)ink_h / chh) * chh);
  // An inline formula lives on a text row, and its bitmap is placed at a cell
  // boundary.  The sub-cell offset is baked into the bitmap instead of being
  // asked for in the placement: a terminal that cannot put an image at a pixel
  // offset inside a cell (iTerm2, sixel; and kitty's Y= does not do what one
  // might expect either) used to draw the formula a whole row too high, because
  // a baseline a fraction of a pixel above the text's anchored the bitmap on
  // the row above.  grid_ink_y() gives the drawing's row inside the canvas whose
  // top is the boundary the placement will use.
  int ink_y = -1000000;  // -1000000 = let raster_grid centre the drawing
  if (!display) {
    if (ink_h > chh) {
      // A multi-row formula (aligned, matrix, ...) gets its own rows in the
      // layout, so its ink starts at the top of the canvas instead of hanging
      // off a text baseline: the reserved block then hugs the drawing.
      ink_y = 0;
    } else {
      int cb = cell_baseline_px();
      double off = (double)cb - m.baseline_px * scale;  // ink top vs the text row top
      int rows_above = (int)std::floor(off / chh);
      ink_y = (int)std::lround(off - (double)rows_above * chh);
      if (ink_y < 0) { ink_y += chh; rows_above -= 1; }
      if (ink_y >= chh) { ink_y -= chh; rows_above += 1; }
    }
    h = std::max(chh, (int)std::ceil((double)(ink_y + ink_h) / chh) * chh);
  }
  Image img;
  int off_x = 0, off_y = 0;
  if (getenv("MDT_DEBUG_SVG"))
    fprintf(stderr, "[mdt] asset build src=%.40s display=%d em=%.1f ink=%.1fx%.1f max=%dx%d scale=%.3f -> %dx%d\n",
            tex.c_str(), display ? 1 : 0, em, m.px_w, m.px_h, max_w_px, max_h_px, scale, w, h);
  if (!math_->raster_grid(tex, display, em * scale, w, h, theme_.math_fg, img, &off_x, &off_y,
                          ink_y)) {
    a->failed = true;
    a->err = "raster failed";
    if (getenv("MDT_DEBUG_SVG"))
      fprintf(stderr, "[mdt] asset: raster failed (%dx%d px, scale %.2f, ink %.1fx%.1f) for: %s\n",
              w, h, scale, m.px_w, m.px_h, tex.c_str());
    asset_map_[key] = a;
    return a;
  }
  a->cols = w / cw;
  a->rows = h / chh;
  a->baseline_px = off_y + m.baseline_px * scale;
  a->rgba = img.rgba;
  a->px_w = w;
  a->px_h = h;
  a->png = png_encode(a->rgba.data(), w, h);
  a->natural_w = m.px_w;
  a->natural_h = m.px_h;
  if (a->png.empty()) a->failed = true;
  asset_map_[key] = a;
  return a;
}

std::shared_ptr<DocView::ImageAsset> DocView::asset_for_image(const std::string& src, int max_w_px,
                                                              int max_h_px, bool inline_mode) {
  std::string key = fmt("I|%d|%d|%d|%s", inline_mode ? 1 : 0, max_w_px, max_h_px, src.c_str());
  auto it = asset_map_.find(key);
  if (it != asset_map_.end()) return it->second;
  auto a = std::make_shared<ImageAsset>();
  a->source = src;
  Image img;
  std::string err;
  std::string lower = to_lower(src);
  bool svg = ends_with(lower, ".svg") || (is_remote_url(src) == false && file_exists(src) == false && false);
  std::string local = src;
  if (!is_remote_url(local) && !local.empty() && local[0] != '~' && !is_absolute_path(local)) {
    local = base_dir_.empty() ? local : base_dir_ + "/" + local;
  }
  // Pictures on the web are downloaded by a worker thread: a 题解 with three
  // images on a slow host used to block the event loop for the whole download,
  // which looked exactly like a dead keyboard.  Until the bytes are here the
  // picture is a short placeholder line, and the layout is refreshed once.
  // Rasters and SVGs alike: before 0.3.27 a remote .svg skipped the loader and
  // downloaded synchronously right here (README's "images never block reading"
  // did not hold for SVGs on a slow server).
  bool remote = is_remote_url(src);
  RemoteImageLoader::Result loaded;
  if (remote) {
    if (!opt_.remote_images) {  // no graphics, or a text dump: no network at all
      a->failed = true;
      a->err = "remote image";
      asset_map_[key] = a;
      return a;
    }
    loaded = loader_.get(src);
    if (getenv("MDT_DEBUG_IMAGE"))
      fprintf(stderr, "[mdt] image %s: cached=%d%s\n", src.c_str(), loaded ? 1 : 0,
              loaded ? (loaded->ok ? " ok" : (" failed: " + loaded->err).c_str())
                     : " (still downloading)");
    if (!loaded) {
      if (opt_.async_images) {
        if (getenv("MDT_DEBUG_IMAGE")) fprintf(stderr, "[mdt] image %s: queued\n", src.c_str());
        loader_.request(src);
        a->failed = true;      // drawn as "[loading…]" until the image arrives
        a->err = "loading…";
        asset_map_[key] = a;
        return a;
      }
    } else if (!loaded->ok) {
      a->failed = true;
      a->err = loaded->err;
      asset_map_[key] = a;
      return a;
    } else if (!loaded->svg_raw) {
      img = loaded->img;       // already downloaded and decoded
    }
  }
  if (ends_with(lower, ".svg") || svg || (loaded && loaded->svg_raw)) {
    std::string xml;
    if (remote) {
      if (loaded && loaded->svg_raw) {
        xml = loaded->raw;     // bytes from the worker, rasterised below
      } else if (loaded) {
        a->failed = true;      // an ".svg" URL that decoded as a raster
        a->err = "not an svg";
        asset_map_[key] = a;
        return a;
      } else {
        // no worker (a text dump or a screenshot): fetching here is fine
        std::string data;
        if (!http_get(src, data, &err)) { a->failed = true; a->err = err; asset_map_[key] = a; return a; }
        xml = std::move(data);
      }
    } else if (!read_file(local, xml)) {
      a->failed = true;
      a->err = "cannot read " + local;
      asset_map_[key] = a;
      return a;
    }
    SvgImage doc;
    if (!svg_parse(xml, doc, &err)) {
      a->failed = true;
      a->err = err;
      asset_map_[key] = a;
      return a;
    }
    double tw = std::min((double)max_w_px, (double)max_h_px * 4);
    if (!svg_rasterize(doc, tw, theme_.fg, img)) {
      a->failed = true;
      a->err = "svg raster failed";
      asset_map_[key] = a;
      return a;
    }
  } else if (!remote || !loaded) {
    if (!image_load_source(src, img, &err, &base_dir_)) {
      if (getenv("MDT_DEBUG_IMAGE"))
        fprintf(stderr, "[mdt] image %s: download failed: %s\n", src.c_str(), err.c_str());
      a->failed = true;
      a->err = err.empty() ? "cannot load image" : err;
      asset_map_[key] = a;
      return a;
    }
  }
  a->natural_w = img.w;
  a->natural_h = img.h;
  double fit = 1.0;
  if (img.w > max_w_px) fit = (double)max_w_px / img.w;
  if (img.h * fit > max_h_px) fit = (double)max_h_px / img.h;
  int fit_w = std::max(1, (int)std::lround(img.w * fit));
  int fit_h = std::max(1, (int)std::lround(img.h * fit));
  Image scaled = img.scaled(fit_w, fit_h);
  if (scaled.empty()) { a->failed = true; a->err = "scale failed"; asset_map_[key] = a; return a; }
  int cw = std::max(1, cell_w()), chh = std::max(1, cell_h());
  int cols = std::max(1, (int)std::ceil((double)fit_w / cw));
  int rows = std::max(1, (int)std::ceil((double)fit_h / chh));
  // cell aligned canvas (keeps placement simple and avoids overlaps)
  int canvas_w = inline_mode ? fit_w : cols * cw;
  int canvas_h = inline_mode ? fit_h : rows * chh;
  double baseline = 0;  // a block picture hangs from the row it starts on
  int pic_y = -1000000;
  if (inline_mode) {
    // A picture inside a line of text sits on the text baseline, and its canvas
    // is grid-aligned the same way a formula's is (see asset_for_math).
    int cb = cell_baseline_px();
    double off = (double)cb - (double)fit_h;
    int rows_above = (int)std::floor(off / chh);
    pic_y = (int)std::lround(off - (double)rows_above * chh);
    if (pic_y < 0) { pic_y += chh; rows_above -= 1; }
    if (pic_y >= chh) { pic_y -= chh; rows_above += 1; }
    canvas_h = std::max(1, (int)std::ceil((double)(pic_y + fit_h) / chh)) * chh;
    rows = canvas_h / chh;
    baseline = pic_y + fit_h;
  }
  auto canvas = make_canvas(scaled, cols, rows, canvas_w, canvas_h, baseline, pic_y);
  canvas->source = src;
  canvas->natural_w = img.w;
  canvas->natural_h = img.h;
  canvas->err = a->err;
  canvas->failed = a->failed;
  asset_map_[key] = canvas;
  return canvas;
}

// -------------------------------------------------------------- layout ------
bool DocView::poll_images() {
  if (!loader_.take_changed()) return false;
  relayout();  // rebuild the picture rows; the image is cached in the loader
  return true;
}

void DocView::relayout() {
  layout_dirty_ = false;  // the flag only means "layout may be stale"
  dirty_blocks_.clear();
  clip_cache_.clear();    // the assets the cuts refer to are gone
  assets_.clear();
  asset_map_.clear();
  layout_.clear();
  images_.clear();
  layout_blocks();
  int maxr = std::max(0, total_rows_ - std::max(1, view_rows_));
  scroll_ = std::min(scroll_, maxr);
  if (scroll_ < 0) scroll_ = 0;
}


// ------------------------------------------------------------------ tables --
// One table = one frame: a top border, the rows, a rule under the header and
// a bottom border.  Nested tables (inside list items or quotes) only differ
// ------------------------------------------------- maths inside a table cell --
// The bitmap of a cell formula is exactly as wide as its Unicode transcription
// and one cell high, and the page colour is painted behind the ink.  Placed on
// the cell it covers the transcription completely, and because the bitmap is
// already the size of the cells it is drawn into, the terminal does not scale
// it (that is what keeps formulas sharp elsewhere too).  The baked geometry
// depends on where the formula sits in the cell (pc.col: the box is clamped to
// the cell edges and the transcription position inside the bitmap follows it),
// so the column offset is part of the cache key - without it a formula cached
// at one column was reused at another and painted over that cell's text.
std::shared_ptr<DocView::ImageAsset> DocView::cell_math_asset(const TCell::Piece& pc, int cw, int chh,
                                                             int max_cells, RGB bg) {
  std::string key = fmt("CM|%d|%d|%d|%d|%d|%d|%06x|%s", cw, chh, pc.cols, pc.col, max_cells,
                        pc.display ? 1 : 0, (bg.r << 16) | (bg.g << 8) | bg.b, pc.tex.c_str());
  auto it = asset_map_.find(key);
  if (it != asset_map_.end()) return it->second;
  auto a = std::make_shared<ImageAsset>();
  a->source = pc.tex;
  asset_map_[key] = a;
  if (opt_.text_math || !math_) { a->failed = true; a->err = "no bitmap here"; return a; }
  double em = em_px();
  MathMetrics m = math_->metrics(pc.tex, false, em);
  if (!m.ok) { a->failed = true; a->err = "cannot typeset"; return a; }
  int h = chh;
  int cb = cell_baseline_px();
  // Scale for the cell height first (the size of the text around it), then
  // give the ink as many cells as it needs at that size - centred on the
  // transcription - so a short formula like "n\le" is not shrunk to a stamp.
  // Only when even the whole group is too narrow does it scale down.
  double scale = std::min(1.0, (double)(h - 2) / std::max(1.0, (double)m.px_h));
  if (m.baseline_px > 1 && m.baseline_px * scale > cb) scale = (double)cb / m.baseline_px;
  if (m.px_h * scale > h) scale = (double)h / std::max(1.0, (double)m.px_h);
  int need = (int)std::ceil((m.px_w * scale) / (double)std::max(1, cw));
  int box = std::max(std::max(2, pc.cols), need);
  if (box > max_cells) box = max_cells;
  double scale_w = (double)(box * cw) / std::max(1.0, (double)m.px_w);
  if (scale > scale_w) scale = scale_w;
  int w = box * cw;
  int bx = pc.col - (box - pc.cols) / 2;
  if (bx < 0) bx = 0;
  if (bx + box > max_cells) bx = max_cells - box;
  Image img;
  int off_x = 0, off_y = 0;
  if (!math_->raster_grid(pc.tex, false, em * scale, w, h, theme_.math_fg, img, &off_x, &off_y)) {
    a->failed = true;
    a->err = "raster failed";
    return a;
  }
  // centre the ink horizontally inside its (possibly widened) box
  int ink_w = 0, ink_left = 0;
  {
    int minx = w, maxx = -1;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
        if (img.rgba[((size_t)y * w + x) * 4 + 3] > 0) {
          if (x < minx) minx = x;
          if (x > maxx) maxx = x;
        }
    if (maxx >= 0) {
      ink_w = maxx - minx + 1;
      ink_left = (int)std::lround((w - ink_w) / 2.0);
      int dx = ink_left - minx;
      if (dx != 0) {
        std::vector<unsigned char> moved((size_t)w * h * 4, 0);
        for (int y = 0; y < h; y++)
          for (int x = 0; x < w; x++) {
            int sx = x - dx;
            if (sx < 0 || sx >= w) continue;
            memcpy(&moved[((size_t)y * w + x) * 4], &img.rgba[((size_t)y * w + sx) * 4], 4);
          }
        img.rgba.swap(moved);
      }
    }
  }
  // shift the ink so that its baseline lands exactly on the cell baseline
  int shift = (int)std::lround(cb - m.baseline_px * scale) - off_y;
  if (shift != 0) {
    std::vector<unsigned char> moved((size_t)w * h * 4, 0);
    for (int y = 0; y < h; y++) {
      int sy = y - shift;
      if (sy < 0 || sy >= h) continue;
      memcpy(&moved[(size_t)y * w * 4], &img.rgba[(size_t)sy * w * 4], (size_t)w * 4);
    }
    img.rgba.swap(moved);
  }
  // Paint the cell background behind the ink and behind the transcription it
  // replaces, so nothing shows through - but leave the rest of a widened box
  // transparent, so the cell's own wash/padding stays untouched.
  int tx0 = (pc.col - bx) * cw;
  int u0 = std::min(tx0, ink_left);
  int u1 = std::max(tx0 + pc.cols * cw, ink_left + ink_w);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      size_t i = ((size_t)y * w + x) * 4;
      if (x < u0 || x >= u1) {
        img.rgba[i] = img.rgba[i + 1] = img.rgba[i + 2] = img.rgba[i + 3] = 0;
        continue;
      }
      double al = img.rgba[i + 3] / 255.0;
      for (int k = 0; k < 3; k++) {
        double fg = img.rgba[i + k];
        double bgc = k == 0 ? bg.r : (k == 1 ? bg.g : bg.b);
        img.rgba[i + k] = (uint8_t)std::lround(fg * al + bgc * (1 - al));
      }
      img.rgba[i + 3] = 255;
    }
  a->rgba = img.rgba;
  a->px_w = w;
  a->px_h = h;
  a->cols = box;
  a->box_col = bx;
  a->rows = 1;
  a->baseline_px = cb;  // the ink was baked onto this baseline
  if (getenv("MDT_DEBUG_CELLMATH"))
    fprintf(stderr, "[mdt]   %s: px=%dx%d baseline=%.1f off_y=%d scale=%.3f -> base_in_box=%.1f\n",
            pc.tex.c_str(), (int)m.px_w, (int)m.px_h, m.baseline_px, off_y, scale, a->baseline_px);
  a->png = png_encode(a->rgba.data(), w, h);
  if (a->png.empty()) a->failed = true;
  if (getenv("MDT_DEBUG_CELLMATH")) {  // write the bitmap out for inspection
    static int n = 0;
    std::string path = fmt("/tmp/cellmath-%d.png", n++);
    if (FILE* f = plat::open_file(path, "wb")) {
      fwrite(a->png.data(), 1, a->png.size(), f);
      fclose(f);
      fprintf(stderr, "[mdt] cell maths %dx%d px -> %s (%s)\n", w, h, path.c_str(),
              pc.tex.c_str());
    }
  }
  return a;
}

// Places the cell's formulas as bitmaps on top of their transcription.
void DocView::place_cell_math(Screen* scr, int cell_x, int cell_w, int yy, const TCell& tc, int cw,
                              int chh, int scroll_row, RGB bg) {
  if (tc.pieces.empty()) return;
  if (opt_.text_math || !math_) return;
  if (!offscreen_ && term_ && !term_->caps.can_show_images()) return;
  if (yy - scroll_row < 0) return;  // this row is scrolled out
  int inner = std::max(2, cell_w - 2);
  for (const TCell::Piece& pc : tc.pieces) {
    if (pc.col + pc.cols > inner) continue;  // does not fit the column: text only
    auto a = cell_math_asset(pc, cw, chh, cell_w, bg);
    if (a->failed || a->png.empty()) continue;
    cell_assets_.push_back(a);  // PlacedImage only holds pointers into it
    PlacedImage im;
    // cell_x is already the first column of the cell's content (the caller adds
    // its padding and alignment); a widened box starts left of the piece.
    im.x = cell_x + a->box_col;
    // The bitmap is one cell tall with the formula's baseline baked in at the
    // cell's own baseline (see cell_math_asset), so it is placed exactly on the
    // cell row: no sub-cell offset, nothing spilling into the row above or
    // below, and the transcription underneath is covered completely.
    im.y = yy - scroll_row;
    im.sub_y = 0;
    im.cols = a->cols;
    im.rows = 1;
    im.px_w = a->px_w;
    im.px_h = a->px_h;
    im.png = &a->png;
    im.rgba = &a->rgba;
    images_.push_back(im);
    // Terminals paint cell text above placed images, so the Unicode
    // transcription has to go from the text layer or it shows through/around
    // the bitmap.  Without graphics the transcription is what remains.
    if (scr) {
      // blank the transcription itself; the padding around a widened box is
      // already empty
      for (int k = 0; k < pc.cols && pc.col + k < cell_w; k++)
        scr->put(cell_x + pc.col + k, im.y, ' ', theme_.fg, bg);
    }
  }
}

// Table cells are drawn as text inside a fixed grid, so a typeset formula has
// no place there.  Inline maths becomes the Unicode transcription instead of
// the raw TeX ("$\frac{a}{b}$" used to be shown verbatim).
std::string spans_cell_text(const std::vector<Span>& spans) {
  std::string out;
  for (auto& s : spans) {
    if (s.kind == Span::Math) out += latex_to_unicode(s.tex, s.display_math);
    else out += s.text;
  }
  return out;
}

// in the indent they start at.
void DocView::layout_table(const Block& b, int indent, int avail_w, BlockLayout& bl, int& row) {

    int ncols = 0;
    for (auto& r : b.rows) ncols = std::max(ncols, (int)r.size());
    if (ncols == 0) { row += 1; return; }
    std::vector<int> natural(ncols, 0), minw(ncols, 3);
    for (auto& r : b.rows)
      for (int c = 0; c < (int)r.size(); c++) {
        std::string txt = spans_cell_text(r[(size_t)c].spans);
        natural[c] = std::max(natural[c], str_width(txt));
        // Longest unbreakable word, in DISPLAY COLUMNS.  Only narrow (one
        // cell) characters form words: CJK and emoji wrap between any two
        // characters anyway (the cell wrapper below breaks anywhere), so a
        // long Chinese run must not set a minimum.  Counting UTF-8 bytes here
        // (as before 0.3.27) made minw exceed the natural width of CJK cells
        // (3 bytes per character vs 2 columns), the shrink loop bailed out at
        // once and wide tables kept their full width - the right columns and
        // border were clipped off screen instead of wrapped.
        int cur = 0;
        for (size_t i = 0; i < txt.size();) {
          uint32_t cp = utf8_next(txt, i);
          int cwid = cp_width(cp);
          if (cp == ' ' || cwid > 1) {
            minw[c] = std::max(minw[c], cur);
            cur = 0;
          } else {
            cur += cwid;
          }
        }
        minw[c] = std::max(minw[c], cur);
      }
    int avail = avail_w - 2 - (ncols - 1) * 3 - 2;  // outer frame + separators
    int total = 0;
    for (int c = 0; c < ncols; c++) { natural[c] += 2; total += natural[c]; }
    std::vector<int> w = natural;
    while (total > avail) {
      int widest = 0;
      for (int c = 1; c < ncols; c++) if (w[c] > w[widest]) widest = c;
      if (w[widest] <= minw[widest] + 2) break;
      w[widest]--;
      total--;
    }
    auto border_line = [&](int idx, int src_row = -1) {  // full-width border
      Line l;
      l.kind = Line::Table;
      l.row = row - bl.row;
      l.code_index = idx;  // 0 top, 2 bottom, 3 header rule, 4 body-row rule
      l.img = src_row;     // for 4: the source row above the rule
      l.x = indent;        // blocks nested in a list item start further right
      int x = 0;
      for (int c = 0; c < ncols; c++) { TCell tc; tc.x = x; tc.width = w[c]; x += w[c] + 1; l.cells.push_back(tc); }
      bl.lines.push_back(std::move(l));
      row++;
    };
    // ONE box around all rows (a border per row made each row its own box)
    border_line(0);
    size_t nrows = b.rows.size();
    std::vector<std::vector<std::vector<std::string>>> all_lines(nrows);
    std::vector<int> maxlines(nrows, 1);
    for (size_t ri = 0; ri < nrows; ri++) {
      auto& rr = b.rows[ri];
      all_lines[ri].assign(rr.size(), {});
      for (int c = 0; c < (int)rr.size(); c++) {
        std::string txt = spans_cell_text(rr[(size_t)c].spans);
        int inner = std::max(2, w[c] - 2);
        std::vector<std::string> cl;
        std::string cur;
        int curw = 0;
        for (size_t i = 0; i < txt.size();) {
          size_t save = i;
          uint32_t cp = utf8_next(txt, i);
          int cwid = cp_width(cp);
          std::string piece = txt.substr(save, i - save);
          if (cp == ' ' && curw > 0) {
            // break opportunity
          }
          if (curw + cwid > inner && curw > 0) {
            cl.push_back(rtrim(cur));
            cur.clear();
            curw = 0;
            if (piece == " ") continue;
          }
          cur += piece;
          curw += cwid;
        }
        cl.push_back(rtrim(cur));
        all_lines[ri][c] = cl;
        maxlines[ri] = std::max(maxlines[ri], (int)cl.size());
      }
    }
    // vertical merges: the origin's content sits in the middle of the display
    // rows the whole merged block occupies (vmap: slot -> origin row + line)
    std::vector<std::vector<std::vector<std::pair<int, int>>>> vmap(
        nrows, std::vector<std::vector<std::pair<int, int>>>());
    for (size_t ri = 0; ri < nrows; ri++)
      vmap[ri].assign(b.rows[ri].size(), std::vector<std::pair<int, int>>());
    // sepmap[t][c]: the origin line that rides the separator under row t
    std::vector<std::vector<std::pair<int, int>>> sepmap(
        nrows ? nrows - 1 : 0, std::vector<std::pair<int, int>>(ncols, {-2, -2}));
    for (int c = 0; c < ncols; c++) {
      size_t ri = 0;
      while (ri < nrows) {
        if (c >= (int)b.rows[ri].size() || b.rows[ri][(size_t)c].merge == 1) { ri++; continue; }
        size_t o = ri, re = ri + 1;
        while (re < nrows && c < (int)b.rows[re].size() && b.rows[re][(size_t)c].merge == 1) re++;
        if (re > o + 1) {
          // display slots of the span: each row's text lines plus the
          // separator line between every pair - that is what the reader sees,
          // so the origin's content centres over all of them (an even span
          // puts it on the middle separator line)
          std::vector<std::pair<int, int>> slots;
          for (size_t t = o; t < re; t++) {
            for (int k = 0; k < maxlines[t]; k++) slots.push_back({(int)t, k});
            if (t + 1 < re) slots.push_back({(int)t, -1});
          }
          int dy = ((int)slots.size() - maxlines[o]) / 2;
          for (size_t t = o; t < re; t++) vmap[t][(size_t)c].assign((size_t)maxlines[t], {-1, -1});
          for (int lno = 0; lno < maxlines[o]; lno++) {
            int idx = dy + lno;
            if (idx < 0 || idx >= (int)slots.size()) continue;
            if (slots[(size_t)idx].second >= 0)
              vmap[slots[(size_t)idx].first][(size_t)c][slots[(size_t)idx].second] =
                  std::make_pair((int)o, lno);
            else
              sepmap[slots[(size_t)idx].first][(size_t)c] = std::make_pair((int)o, lno);
          }
        }
        ri = re;
      }
    }
    // "^" under a colspan group: what does the separator to its right do?
    // Walk up through the rows above until a concrete "<"/">" answers.
    auto above_open = [&](int rr, int c) {
      while (rr >= 0) {
        const auto& row = b.rows[(size_t)rr];
        if (c + 1 >= (int)row.size()) return false;
        if (row[(size_t)c + 1].merge == 2 || row[(size_t)c].merge == 3) return true;
        if (row[(size_t)c + 1].merge == 1 && row[(size_t)c].merge == 1) { rr--; continue; }
        return false;
      }
      return false;
    };
    for (size_t ri = 0; ri < nrows; ri++) {
      auto& r = b.rows[ri];
      int ml = maxlines[ri];
      for (int lno = 0; lno < ml; lno++) {
        Line l;
        l.kind = Line::Table;
        l.row = row - bl.row;
        l.code_index = 1;  // 1 = content row
        l.x = indent;
        int x = 0;
        for (int c = 0; c < (int)r.size(); c++) {
          TCell tc;
          tc.x = x;
          tc.width = w[c];
          tc.align = r[(size_t)c].align;
          tc.header = r[(size_t)c].header;
          tc.merge = r[(size_t)c].merge;
          if (tc.merge == 1 && c + 1 < (int)r.size() && r[(size_t)c + 1].merge == 1)
            tc.hinherit = above_open((int)ri - 1, c);
          // a vertically merged block draws the origin's content centred:
          // this slot may belong to another row of the span (or be empty)
          int orow = (int)ri, olno = lno;
          if (c < (int)vmap[ri].size() && lno < (int)vmap[ri][(size_t)c].size()) {
            auto vm = vmap[ri][(size_t)c][(size_t)lno];
            if (vm.first == -1) { orow = -1; }
            else if (vm.first >= 0) { orow = vm.first; olno = vm.second; }
          }
          const std::vector<Span>* sp_src = &r[(size_t)c].spans;
          if (orow == -1) {
            tc.text = "";
            sp_src = nullptr;
          } else if (orow != (int)ri) {
            tc.v_row = orow;
            tc.v_lno = olno;
            tc.text = olno < (int)all_lines[(size_t)orow][c].size()
                          ? all_lines[(size_t)orow][c][(size_t)olno]
                          : "";
            tc.align = b.rows[(size_t)orow][(size_t)c].align;
            tc.header = b.rows[(size_t)orow][(size_t)c].header;
            sp_src = &b.rows[(size_t)orow][(size_t)c].spans;
          } else {
            tc.text = lno < (int)all_lines[ri][c].size() ? all_lines[ri][c][(size_t)lno] : "";
          }
          // where the formulas sit inside that text, in columns
          int col = 0;
          bool fits = true;
          if (sp_src)
          for (const Span& sp : *sp_src) {
            if (sp.kind != Span::Math) { col += str_width(sp.text); continue; }
            std::string plain = latex_to_unicode(sp.tex, sp.display_math);
            int pw = str_width(plain);
            if (olno == 0 && sp_src != nullptr && orow != -1) {
              TCell::Piece pc;
              pc.col = col;
              pc.cols = std::max(2, pw);
              pc.tex = sp.tex;
              pc.display = sp.display_math;
              tc.pieces.push_back(pc);
            }
            col += pw;
          }
          (void)fits;
          l.cells.push_back(tc);
          x += w[c] + 1;
        }
        bl.lines.push_back(std::move(l));
        row++;
      }
      if (!r.empty() && r[0].header) border_line(3);
      else if (ri + 1 < nrows) {
        border_line(4, (int)ri);  // a separator between every pair of rows
        Line& sl = bl.lines.back();
        for (int c = 0; c < ncols && c < (int)sl.cells.size(); c++) {
          auto sm = sepmap[ri][(size_t)c];
          if (sm.first < 0) continue;
          TCell& tc = sl.cells[(size_t)c];
          const auto& orow = b.rows[(size_t)sm.first];
          tc.text = sm.second < (int)all_lines[(size_t)sm.first][c].size()
                        ? all_lines[(size_t)sm.first][(size_t)c][(size_t)sm.second]
                        : "";
          if (c < (int)orow.size()) {
            tc.align = orow[(size_t)c].align;
            tc.header = orow[(size_t)c].header;
            int col = 0;
            for (const Span& sp : orow[(size_t)c].spans) {
              if (sp.kind != Span::Math) { col += str_width(sp.text); continue; }
              std::string plain = latex_to_unicode(sp.tex, sp.display_math);
              int pw = str_width(plain);
              if (sm.second == 0) {
                TCell::Piece pc;
                pc.col = col;
                pc.cols = std::max(2, pw);
                pc.tex = sp.tex;
                pc.display = sp.display_math;
                tc.pieces.push_back(pc);
              }
              col += pw;
            }
          }
          const auto& below = b.rows[(size_t)ri + 1];
          tc.merge = c < (int)below.size() ? below[(size_t)c].merge : 0;
          tc.hinherit = tc.merge == 1 && c + 1 < (int)below.size() &&
                                below[(size_t)c + 1].merge == 1
                            ? above_open((int)ri, c)
                            : false;
        }
      }
    }
    border_line(2);
    row += opt_.paragraph_gap;
  
}

// Width of a code block's frame.  The frame spans the page by default; with
// --code-fit it hugs the code instead (a short snippet then gets a small box).
int DocView::code_frame_width(const Block& b) const {
  if (!opt_.code_fit) return std::min(cols_, content_w_ + 1);
  int maxw = 0;
  for (const std::string& l : split_lines(b.code)) maxw = std::max(maxw, str_width(l));
  int w = maxw + 4;                                   // 2 borders + 2 padding
  if (!b.lang.empty()) w = std::max(w, (int)str_width(b.lang) + 9);  // label in the top border
  w = std::min(w, content_w_ + 1);
  return std::max(20, w);
}

// Columns the line-number gutter takes inside a code frame (0 when off; a
// Luogu document turns it on by itself).  The layout must subtract this from
// the wrap width: before 0.3.27 segments were wrapped at frame_w-3 and then
// clipped by the gutter while drawing, silently dropping the tail of every
// full line (4 characters lost per line in a 12-line block at width 40).
int DocView::code_gutter_width(const Block& b) const {
  if (!(opt_.show_line_numbers || doc_.luogu)) return 0;
  int nlines = (int)split_lines(b.code).size();
  return (int)std::to_string(nlines).size() + 2;
}

// Splits one code line into segments of at most `width` columns, remembering
// the byte offset each segment starts at (that is what syntax colours index).
void DocView::wrap_code_line(const std::string& line, int width,
                             std::vector<std::pair<std::string, int>>& out) {
  if (line.empty()) { out.emplace_back("", 0); return; }
  size_t i = 0, start = 0;
  int cur = 0;
  while (i < line.size()) {
    size_t save = i;
    uint32_t cp = utf8_next(line, i);
    int cw = std::max(1, cp_width(cp));
    if (cur + cw > width && i > start) {
      out.emplace_back(line.substr(start, save - start), (int)start);
      start = save;
      cur = 0;
    }
    cur += cw;
  }
  out.emplace_back(line.substr(start), (int)start);
}

namespace {
// The four Luogu callout severities and their bar colours (tokyo-night-ish,
// matching the palette the themes already use).
bool is_callout_name(const std::string& n) {
  return n == "info" || n == "success" || n == "warning" || n == "error";
}
RGB band_hover_tint(const RGB& c) {  // pointer-on-title wash: 32% of the colour
  return RGB{(uint8_t)((c.r * 32 + 24 * 68) / 100), (uint8_t)((c.g * 32 + 26 * 68) / 100),
             (uint8_t)((c.b * 32 + 31 * 68) / 100)};
}
RGB callout_color(const std::string& n) {
  if (n == "success") return RGB{158, 206, 106};
  if (n == "warning") return RGB{224, 175, 104};
  if (n == "error")   return RGB{247, 118, 142};
  return RGB{126, 197, 255};  // info
}
}  // namespace

void DocView::layout_blocks() {
  content_w_ = std::max(20, cols_ - 2 * opt_.content_margin);
  layout_.reserve(doc_.blocks.size());  // one entry per block: no slack, no moves
  next_row_ = 0;
  if (!opt_.progressive_layout || doc_.blocks.size() < (size_t)std::max(0, opt_.progressive_min_blocks)) {
    extend_layout(doc_.blocks.size(), -1, -1.0);
    return;
  }
  // The first screen (and the next one, for a page-down) right away, then
  // whatever fits in a few tens of milliseconds; layout_step() does the rest.
  extend_layout(0, scroll_ + 2 * std::max(1, view_rows_), -1.0);
  if (opt_.progressive_first_ms > 0) extend_layout(doc_.blocks.size(), -1, opt_.progressive_first_ms);
}

void DocView::extend_layout(size_t upto_block, int upto_row, double budget_ms) {
  size_t n = doc_.blocks.size();
  if (layout_.size() >= n) return;
  auto t0 = std::chrono::steady_clock::now();
  bool added = false;
  while (layout_.size() < n) {
    bool need = layout_.size() < upto_block || (upto_row >= 0 && next_row_ <= upto_row);
    if (!need) break;
    if (budget_ms >= 0 && added) {
      double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
                      .count();
      if (ms >= budget_ms) break;
    }
    // Chunks keep the clock reads rare; a block costs ~4 us on average.
    size_t first = layout_.size();
    size_t last = std::min(n, first + 256);
    if (upto_row >= 0 && layout_.size() >= upto_block) last = std::min(last, first + 64);
    next_row_ = layout_range(first, last, next_row_, layout_);
    added = true;
  }
  if (added || layout_.size() >= n) update_total_rows();
}

bool DocView::layout_step(double budget_ms) {
  if (layout_complete()) return false;
  size_t before = layout_.size();
  extend_layout(doc_.blocks.size(), -1, budget_ms);
  return layout_.size() != before;
}

void DocView::update_total_rows() {
  size_t n = doc_.blocks.size(), done = layout_.size();
  if (done >= n || done == 0) {
    total_rows_ = std::max(1, next_row_ + 1);
  } else {
    double per_block = (double)next_row_ / (double)done;
    total_rows_ = std::max(1, next_row_ + 1 + (int)std::lround(per_block * (double)(n - done)));
  }
  if (done >= n) {
    int maxr = std::max(0, total_rows_ - std::max(1, view_rows_));
    scroll_ = std::max(0, std::min(scroll_, maxr));
  }
}

// Lays out blocks [first, last) starting at screen row `row` and appends them
// to `out`; returns the row after the last one.  A block's lines are stored
// relative to the block, so one block can be laid out again on its own and
// the blocks behind it only move (see refresh_layout()).
int DocView::layout_range(size_t first, size_t last, int row, std::vector<BlockLayout>& out) {
  int cw = std::max(1, cell_w()), chh = std::max(1, cell_h());
  int max_img_rows = std::max(3, view_rows_ * opt_.max_image_rows_pct / 100);

  for (size_t bi = first; bi < last && bi < doc_.blocks.size(); bi++) {
    const Block& b = doc_.blocks[bi];
    BlockLayout bl;
    bl.block = (int)bi;
    bl.row = row;
    bl.gen = theme_gen_;

    switch (b.type) {
      case Block::Heading: {
        Span base;
        base.bold = true;
        base.has_color = true;
        base.color = theme_.heading[std::min(6, std::max(1, b.level))];
        // A dimmed "#", "##", ... in front of the text: without it a heading is
        // only recognisable by its colour, which is hard to see on some
        // terminals.  Wrapped heading lines stay aligned with the text.
        std::string hashes((size_t)std::min(6, std::max(1, b.level)), '#');
        int marker_w = (int)hashes.size() + 1;
        int text_x = 1 + marker_w;
        row += (bi == 0 ? 0 : 1);
        if (prop_) {
          // Proportional faces: headings 1 and 2 in their own bigger face
          // (PropFonts::kH1 / kH2, two rows a line), the rest in the body
          // face.  A formula or a picture keeps the body size: its bitmap is
          // made for the cell height.
          int face = b.level == 1 ? 1 : b.level == 2 ? 2 : 0;
          for (const Span& sp : b.spans)
            if (sp.kind == Span::Math || sp.kind == Span::Image) face = 0;
          long cell_u = (long)std::max(1, cell_w()) * 64;
          long mark_u = prop_->face(face)->text_u(hashes + " ", PropFont::Bold);
          int tx = 1 + (int)((mark_u + cell_u - 1) / cell_u);
          std::vector<Line> lines;
          prop_face_ = face;
          build_lines(b.spans, tx, content_w_ - tx, base, lines);
          prop_face_ = 0;
          for (size_t li2 = 0; li2 < lines.size(); li2++) {
            if (li2 == 0) { lines[li2].marker = hashes + " "; lines[li2].marker_w = tx - 1; }
            if (face) lines[li2].rows = std::max(lines[li2].rows, 2);
            lines[li2].row = row - bl.row;
            row += lines[li2].rows;
            bl.lines.push_back(std::move(lines[li2]));
          }
          if (b.level <= 2) {
            Line rule;
            rule.kind = Line::Rule;
            rule.row = row - bl.row;
            bl.lines.push_back(rule);
            row++;
            row += (b.level == 1 ? 1 : 0);
          }
          break;
        }
        // The page renderer draws headings 1-2 at twice the size.  Only plain
        // ones: a formula, a picture or a link inside would need its bitmap
        // and its hit box scaled as well, and keeps the normal size instead.
        bool big = opt_.big_headings && b.level <= 2;
        for (const Span& sp : b.spans)
          if (sp.kind == Span::Math || sp.kind == Span::Image || sp.is_link) big = false;
        if (big) {
          // laid out in enlarged cells: half the width, two rows per line
          int avail = (content_w_ - 1) / 2 - marker_w;
          std::vector<Line> lines;
          build_lines(b.spans, marker_w, std::max(4, avail), base, lines);
          for (size_t li2 = 0; li2 < lines.size(); li2++) {
            if (li2 == 0) { lines[li2].marker = hashes + " "; lines[li2].marker_w = marker_w; }
            lines[li2].scale = 2;
            lines[li2].rows = 2;
            lines[li2].row = row - bl.row;
            bl.lines.push_back(lines[li2]);
            row += 2;
          }
          Line rule;
          rule.kind = Line::Rule;
          rule.row = row - bl.row;
          bl.lines.push_back(rule);
          row++;
          row += (b.level == 1 ? 1 : 0);
        } else if (b.level <= 2) {
          // headings 1-2 get a rule underneath
          std::vector<Line> lines;
          build_lines(b.spans, text_x, content_w_ - text_x, base, lines);
          for (size_t li2 = 0; li2 < lines.size(); li2++) {
            if (li2 == 0) { lines[li2].marker = hashes + " "; lines[li2].marker_w = marker_w; }
            lines[li2].row = row - bl.row;
            bl.lines.push_back(lines[li2]);
            row += lines[li2].rows;
          }
          Line rule;
          rule.kind = Line::Rule;
          rule.row = row - bl.row;
          bl.lines.push_back(rule);
          row++;
          row += (b.level == 1 ? 1 : 0);
        } else {
          std::vector<Line> lines;
          build_lines(b.spans, text_x, content_w_ - text_x, base, lines);
          for (size_t li2 = 0; li2 < lines.size(); li2++) {
            if (li2 == 0) { lines[li2].marker = hashes + " "; lines[li2].marker_w = marker_w; }
            lines[li2].row = row - bl.row;
            bl.lines.push_back(lines[li2]);
            row += lines[li2].rows;
          }
        }
        break;
      }
      case Block::Paragraph: {
        // a paragraph that only holds images or display maths becomes an image row
        std::vector<const Span*> meaningful;
        for (auto& sp : b.spans) {
          if (sp.kind == Span::Text && trim(sp.text).empty()) continue;
          meaningful.push_back(&sp);
        }
        bool img_only = !meaningful.empty();
        for (auto* sp : meaningful) if (sp->kind != Span::Image) img_only = false;
        bool math_only = meaningful.size() == 1 && meaningful[0]->kind == Span::Math &&
                         meaningful[0]->display_math;
        if (math_only) {
          int maxw = content_w_ * cw - 8;
          int maxh = max_img_rows * chh;
          auto a = asset_for_math(meaningful[0]->tex, true, maxw, maxh);
          Line l;
          l.kind = Line::Image;
          l.row = 0;
          if (!a->failed) {
            l.img = (int)assets_.size();
            assets_.push_back(a);
            l.img_rows = a->rows;
            l.rows = a->rows;
          } else {
            l.kind = Line::Text;
          }
          bl.lines.push_back(std::move(l));
          int rows_needed = (!a->failed ? a->rows : 1);
          row += rows_needed;
          if (!a->failed) row += 0;
        } else if (img_only && opt_.inline_images) {  // a text dump keeps the alt text
          for (auto* sp : meaningful) {
            if (sp->kind != Span::Image) continue;
            int maxw = content_w_ * cw - 8;
            int maxh = max_img_rows * chh;
            auto a = asset_for_image(sp->link, maxw, maxh, false);
            Line l;
            // Every picture gets its own row: this used to be a fixed 0, so a
            // paragraph with several images stacked them all on the block's
            // first row (the later ones covered the earlier ones) while the
            // row counter still reserved space for each - empty gap below.
            l.row = row - bl.row;
            if (!a->failed) {
              l.kind = Line::Image;
              l.img = (int)assets_.size();
              assets_.push_back(a);
              l.img_rows = a->rows;
              l.rows = a->rows;
              row += a->rows + 1;
            } else {
              l.kind = Line::Text;
              row += 1;
            }
            bl.lines.push_back(std::move(l));
          }
        } else {
          std::vector<Line> lines;
          build_lines(b.spans, 1, content_w_ - 1, Span{}, lines);
          for (auto& l : lines) { l.row = row - bl.row; bl.lines.push_back(std::move(l)); row += l.rows; }
        }
        row += opt_.paragraph_gap;
        break;
      }
      case Block::CodeBlock: {
        std::vector<std::string> clines = split_lines(b.code);
        if (clines.empty()) clines.push_back("");
        int frame_w = code_frame_width(b);
        // The line-number gutter eats into the wrap width; it used to be
        // ignored here while draw_code_block reserved it, so every full
        // segment lost its tail (see code_gutter_width).
        int inner = std::max(8, frame_w - 3 - code_gutter_width(b));
        // The frame: a top border, the wrapped lines, a bottom border.
        Line top;
        top.kind = Line::Code;
        top.row = 0;
        top.code_index = -1;
        bl.lines.push_back(top);
        row++;
        for (size_t k = 0; k < clines.size(); k++) {
          std::vector<std::pair<std::string, int>> segs;
          wrap_code_line(clines[k], inner, segs);
          for (auto& seg : segs) {
            Line l;
            l.kind = Line::Code;
            l.code_index = (int)k;          // source line, for syntax colours
            l.code_col = seg.second;        // byte offset inside that line
            l.code_text = seg.first;
            l.row = row - bl.row;
            bl.lines.push_back(std::move(l));
            row++;
          }
        }
        Line bottom;
        bottom.kind = Line::Code;
        bottom.row = row - bl.row;
        bottom.code_index = -2;
        bl.lines.push_back(bottom);
        row++;
        row += opt_.paragraph_gap;
        break;
      }
      case Block::Quote: {
        int start_row = row;
        std::vector<std::vector<Line>> chunks;
        for (auto& sublist : b.items)
          for (const Block& sb : sublist) {
            std::vector<Line> lines;
            quote_lines(lines, sb, 3, std::vector<int>{1});
            if (!lines.empty()) chunks.push_back(std::move(lines));
          }
        for (size_t k = 0; k < chunks.size(); k++) {
          if (k) {  // the blank line that separated the two paragraphs
            Line gap;
            gap.bars = std::vector<int>{1};
            gap.row = row - bl.row;
            bl.lines.push_back(gap);
            row++;
          }
          for (Line& l : chunks[k]) {
            l.row = row - bl.row;
            bl.lines.push_back(std::move(l));
            row += l.rows;
          }
        }
        if (row == start_row) {
          Line l;
          l.row = 0;
          bl.lines.push_back(std::move(l));
          row++;
        }
        row += opt_.paragraph_gap;
        break;
      }
      case Block::List: {
        int li = 0;
        for (size_t k = 0; k < b.items.size(); k++) {
          bool task = k < b.item_is_task.size() && b.item_is_task[k];
          bool checked = k < b.item_checked.size() && b.item_checked[k];
          std::string marker;
          RGB marker_color = theme_.bullet;
          if (task) {
            // "[x]" / "[ ]" instead of U+2611/U+2610: those glyphs have
            // ambiguous or emoji presentation, so the tick and the empty box
            // do not line up in every font.  Brackets are always one cell.
            marker = checked ? "[x] " : "[ ] ";
            marker_color = checked ? RGB{140, 195, 140} : theme_.muted;
          } else if (!b.x().marker.empty()) {
            // a definition list (": definition") keeps its own marker
            marker = b.x().marker + " ";
          } else if (b.ordered) {
            marker = std::to_string(b.start_num + li) + ". ";
          } else {
            marker = "\u2022 ";
          }
          int marker_w = str_width(marker);
          int item_indent = 2 + marker_w;
          bool first_line_done = false;
          const std::vector<Block>& sub = b.items[k];
          if (sub.empty()) {
            Line l;
            l.row = row - bl.row;
            Run r;
            r.text = marker;
            r.x = 2;
            r.width = marker_w;
            r.style.has_color = true;
            r.style.color = marker_color;
            l.runs.push_back(r);
            bl.lines.push_back(std::move(l));
            row++;
          }
          for (const Block& sb : sub) {
            std::vector<Line> lines;
            Span base;
            switch (sb.type) {
              case Block::Heading: {
                base.bold = true;
                base.has_color = true;
                base.color = theme_.heading[std::min(6, std::max(1, sb.level))];
                build_lines(sb.spans, item_indent, content_w_ - item_indent, base, lines);
                break;
              }
              case Block::Paragraph:
                build_lines(sb.spans, item_indent, content_w_ - item_indent, Span{}, lines);
                break;
              case Block::CodeBlock: {
                Span cb;
                cb.has_color = true;
                cb.color = theme_.code_fg;
                for (auto& cl : split_lines(sb.code)) {
                  Line l;
                  l.kind = Line::Code;
                  Run r;
                  r.text = cl;
                  r.x = item_indent;
                  r.width = str_width(cl);
                  r.style = cb;
                  l.runs.push_back(r);
                  lines.push_back(std::move(l));
                }
                break;
              }
              case Block::List: {
                // Nested list.  Before 0.3.27 this loop rendered only plain
                // Paragraph children one level deep: a third-level list and
                // code/quote/table/math blocks in a second-level item were
                // silently dropped.  nested_list_lines handles every block
                // type at any depth (the marker logic is the same).
                nested_list_lines(sb, item_indent, lines);
                break;
              }
              case Block::Hr: {
                Line l;
                l.kind = Line::Rule;
                lines.push_back(std::move(l));
                break;
              }
              case Block::Quote: {
                // a quote inside a list item keeps its bar, just indented
                for (auto& sublist : sb.items)
                  for (const Block& qb : sublist) {
                    std::vector<Line> qlines;
                    quote_lines(qlines, qb, item_indent + 2, std::vector<int>{item_indent});
                    for (Line& l2 : qlines) lines.push_back(l2);
                  }
                break;
              }
              case Block::Table: {
                // nested table: drawn by draw_table, so it needs its own lines
                if (!first_line_done) {
                  Line l;
                  Run r;
                  r.text = marker;
                  r.x = 2;
                  r.width = marker_w;
                  r.style.has_color = true;
                  r.style.color = marker_color;
                  l.runs.push_back(r);
                  l.row = row - bl.row;
                  bl.lines.push_back(std::move(l));
                  row++;
                  first_line_done = true;
                }
                layout_table(sb, item_indent, content_w_ - item_indent, bl, row);
                break;
              }
              default: {
                // Never drop content: anything else is shown as its plain text.
                // (Before 0.3.21 the span was never added to `sp`, so whatever
                // reached this branch - a $$ block in a list item - came out as
                // an empty row.)
                std::string t = sb.type == Block::MathBlock ? latex_to_unicode(sb.code, true)
                              : !sb.spans.empty()           ? spans_plain_text(sb.spans)
                                                            : sb.code;
                if (!t.empty()) {
                  std::vector<Span> sp;
                  Span s2;
                  s2.text = t;
                  if (sb.type == Block::MathBlock) { s2.has_color = true; s2.color = theme_.math_fg; }
                  sp.push_back(s2);
                  build_lines(sp, item_indent, content_w_ - item_indent, Span{}, lines);
                }
                break;
              }
            }
            for (auto& l : lines) {
              if (!first_line_done) {
                Run r;
                r.text = marker;
                r.x = 2;
                r.width = marker_w;
                r.style.has_color = true;
                r.style.color = marker_color;
                l.runs.insert(l.runs.begin(), r);
                first_line_done = true;
              }
              l.row = row - bl.row;
              bl.lines.push_back(std::move(l));
              row += l.rows;
            }
            if (!first_line_done) {
              Line l;
              l.row = row - bl.row;
              Run r;
              r.text = marker;
              r.x = 2;
              r.width = marker_w;
              r.style.has_color = true;
              r.style.color = marker_color;
              l.runs.push_back(r);
              bl.lines.push_back(std::move(l));
              row++;
              first_line_done = true;
            }
          }
          bool tight = true;
          if (!tight) row++;
          li++;
        }
        row += opt_.paragraph_gap;
        break;
      }
      case Block::Table: {
        layout_table(b, 0, content_w_, bl, row);
        row += opt_.paragraph_gap;
        break;
      }

      case Block::Directive: {
        directive_layout(bl, b, row, 1, std::vector<int>{}, std::vector<RGB>{}, false,
                         RGB{0, 0, 0});
        row += opt_.paragraph_gap;
        break;
      }
      case Block::Hr: {
        Line l;
        l.kind = Line::Rule;
        l.row = 0;
        bl.lines.push_back(std::move(l));
        row += 1;
        row += opt_.paragraph_gap;
        break;
      }
      case Block::MathBlock: {
        int maxw = content_w_ * cw - 8;
        int maxh = max_img_rows * chh;
        auto a = asset_for_math(b.code, true, maxw, maxh);
        Line l;
        l.kind = Line::Image;
        l.row = 0;
        if (!a->failed) {
          l.img = (int)assets_.size();
          assets_.push_back(a);
          l.img_rows = a->rows;
          l.rows = a->rows;
          row += a->rows;
        } else {
          std::vector<Span> sp;
          Span s2;
          s2.text = latex_to_unicode(b.code, true);
          s2.has_color = true;
          s2.color = theme_.math_fg;
          sp.push_back(s2);
          std::vector<Line> ml;
          build_lines(sp, 2, content_w_ - 4, Span{}, ml);
          for (auto& ml2 : ml) { ml2.row = row - bl.row; bl.lines.push_back(ml2); row++; }
          row += opt_.paragraph_gap;
          break;
        }
        bl.lines.push_back(std::move(l));
        row += opt_.paragraph_gap;
        break;
      }
      case Block::Html: {
        Span base;
        base.has_color = true;
        base.color = theme_.muted;
        base.dim = true;
        std::vector<Line> lines;
        build_lines(b.spans, 1, content_w_ - 1, base, lines);
        if (lines.empty()) {
          // raw html block: show a trimmed excerpt
          std::string txt = collapse_ws(b.code);
          if (txt.size() > 200) txt = txt.substr(0, 200) + " ...";
          std::vector<Span> sp;
          Span s;
          s.text = txt;
          sp.push_back(s);
          build_lines(sp, 1, content_w_ - 1, base, lines);
        }
        for (auto& l : lines) { l.row = row - bl.row; bl.lines.push_back(std::move(l)); row++; }
        row += opt_.paragraph_gap;
        break;
      }
      default: break;
    }
    bl.rows = row - bl.row;
    if (bl.rows < 1) bl.rows = 1;
    // The lines were moved in, so the vectors and strings still have the
    // slack of push_back / append; trimmed once here (a big document:
    // ~35 MB).  Copying them in used to trim as a side effect, at the cost of
    // copying every line two or three times.
    bl.lines.shrink_to_fit();
    for (auto& l : bl.lines) {
      l.runs.shrink_to_fit();
      for (auto& r : l.runs) r.text.shrink_to_fit();
      l.cells.shrink_to_fit();
    }
    out.push_back(std::move(bl));
  }
  return row;
}

// A formula that came into view was measured and is not the size the layout
// guessed.  Only the blocks that drew such a formula are laid out again; the
// rest of the document just shifts.  (Laying out everything again cost ~1 s
// on a 10 MB document, on every page that showed a new formula.)  The result
// matches relayout() for every block that has been drawn since the formulas
// were measured (tools/refresh_check.cpp checks it).
void DocView::refresh_layout() {
  layout_dirty_ = false;
  std::vector<int> dirty;
  dirty.swap(dirty_blocks_);
  std::sort(dirty.begin(), dirty.end());
  dirty.erase(std::unique(dirty.begin(), dirty.end()), dirty.end());
  if (dirty.empty() || layout_.size() > doc_.blocks.size()) {
    relayout();
    return;
  }
  int shift = 0;
  size_t next = 0;  // first block not yet shifted
  if (dirty.front() < 0 || (size_t)dirty.back() >= layout_.size()) {
    relayout();
    return;
  }
  for (int bi : dirty) {
    for (; next < (size_t)bi; next++) layout_[next].row += shift;
    BlockLayout& old = layout_[(size_t)bi];
    int top = old.row + shift;
    std::vector<BlockLayout> one;
    layout_range((size_t)bi, (size_t)bi + 1, top, one);
    if (one.size() != 1) { relayout(); return; }
    shift += one[0].rows - old.rows;
    // The block's own entries in assets_ (one per occurrence) are not used by
    // anyone else: drop their bitmaps instead of keeping them until the next
    // full relayout.  The slots stay, so the other blocks' indices hold.
    release_assets(old);
    old = std::move(one[0]);
    next = (size_t)bi + 1;
  }
  for (; next < layout_.size(); next++) layout_[next].row += shift;
  next_row_ += shift;
  update_total_rows();
  clip_cache_.clear();
  int maxr = std::max(0, total_rows_ - std::max(1, view_rows_));
  scroll_ = std::min(scroll_, maxr);
  if (scroll_ < 0) scroll_ = 0;
}

void DocView::release_assets(const BlockLayout& bl) {
  static const std::shared_ptr<ImageAsset> gone = [] {
    auto a = std::make_shared<ImageAsset>();
    a->failed = true;
    a->err = "released";
    return a;
  }();
  auto drop = [&](int i) {
    if (i >= 0 && (size_t)i < assets_.size()) assets_[(size_t)i] = gone;
  };
  for (const Line& l : bl.lines) {
    if (l.kind == Line::Image) drop(l.img);
    for (const Run& r : l.runs) drop(r.img);
  }
}

void DocView::recolour(const Theme& th) {
  bool same_geometry = th.baseline == theme_.baseline && th.sprites == theme_.sprites;
  theme_ = th;
  theme_gen_++;
  if (!same_geometry || layout_.size() > doc_.blocks.size()) {
    relayout();
    return;
  }
  // The bitmaps carry the old ink and page colours (issue #3): the cache goes,
  // the blocks pick new ones up when draw() lays them out again.
  asset_map_.clear();
  clip_cache_.clear();
}

// Lays out again the blocks in rows [top, top + h) whose colours are from an
// older theme (see recolour()).
void DocView::refresh_stale(int top, int h) {
  bool any = false;
  for (const BlockLayout& bl : layout_) {
    if (bl.row + bl.rows <= top) continue;
    if (bl.row >= top + h) break;
    if (bl.gen != theme_gen_) { dirty_blocks_.push_back(bl.block); any = true; }
  }
  if (any) refresh_layout();
}

// Debug/test aid: a text fingerprint of the layout (rows, lines, run texts).
std::string DocView::layout_signature() const {
  std::string out;
  for (const BlockLayout& bl : layout_) {
    out += fmt("B%d@%d+%d\n", bl.block, bl.row, bl.rows);
    for (const Line& l : bl.lines) {
      out += fmt(" L%d k%d r%d x%d c%d %s|%s", l.row, (int)l.kind, l.rows, l.x, (int)l.cells.size(),
                 l.marker.c_str(), l.code_text.c_str());
      out += fmt(" bar%02x%02x%02x band%02x%02x%02x/%02x%02x%02x arrow%02x%02x%02x", l.bar_rgb.r,
                 l.bar_rgb.g, l.bar_rgb.b, l.band_bg.r, l.band_bg.g, l.band_bg.b, l.band_hover.r,
                 l.band_hover.g, l.band_hover.b, l.arrow_rgb.r, l.arrow_rgb.g, l.arrow_rgb.b);
      for (const RGB& c : l.bar_rgbs) out += fmt(" %02x%02x%02x", c.r, c.g, c.b);
      for (const Run& r : l.runs) {
        out += fmt("[%d,%d,%d,%d%02x%02x%02x k%d %d%d%d%d%d%d i%d %s:%s]", r.x, r.width, r.rows,
                   r.style.has_color ? 1 : 0, r.style.color.r, r.style.color.g, r.style.color.b,
                   (int)r.style.kind, r.style.bold, r.style.italic, r.style.strike, r.style.underline,
                   r.style.dim, r.style.is_link, r.img >= 0 ? 1 : 0, r.style.link().c_str(), r.text.c_str());
        if (r.px >= 0) out += fmt("@%d", r.px);   // proportional runs: the pixel position too
      }
      for (const TCell& c : l.cells) out += fmt("{%d,%d:%s}", c.x, c.width, c.text.c_str());
      out += "\n";
    }
  }
  out += fmt("total %d\n", total_rows_);
  return out;
}

// Lines for a list nested inside a list item or a blockquote.  Markers start
// at `marker_x`, item text at marker_x + 2 + marker width.  Items may hold
// blocks of any type at any depth: before 0.3.27 only plain paragraphs were
// rendered here, so a third-level list - and code/quote/table/math blocks in a
// second-or-deeper item - were silently dropped (the export path blocks_plain
// still printed them, so the screen and the copy exported with `e` disagreed).
void DocView::nested_list_lines(const Block& lb, int marker_x, std::vector<Line>& out) {
  for (size_t kk = 0; kk < lb.items.size(); kk++) {
    bool task = kk < lb.item_is_task.size() && lb.item_is_task[kk];
    bool checked = kk < lb.item_checked.size() && lb.item_checked[kk];
    std::string m = task ? (checked ? "[x] " : "[ ] ")
                   : !lb.x().marker.empty() ? lb.x().marker + " "
                   : lb.ordered ? std::to_string(lb.start_num + (int)kk) + ". "
                                : "\u2022 ";
    RGB mcol = task ? (checked ? RGB{140, 195, 140} : theme_.muted) : theme_.bullet;
    int mw = str_width(m);
    bool firstm = true;
    for (const Block& sbb : lb.items[kk]) {
      std::vector<Line> l2;
      nested_item_lines(sbb, marker_x + 2 + mw, l2);
      for (auto& l : l2) {
        if (firstm) {
          // The marker rides the item's first line only.  A table or rule
          // line has no text runs to carry it, so it gets a row of its own.
          if (l.kind == Line::Text || l.kind == Line::Code) {
            Run r;
            r.text = m;
            r.x = marker_x;
            r.width = mw;
            r.style.has_color = true;
            r.style.color = mcol;
            l.runs.insert(l.runs.begin(), r);
          } else {
            Line ml;
            Run r;
            r.text = m;
            r.x = marker_x;
            r.width = mw;
            r.style.has_color = true;
            r.style.color = mcol;
            ml.runs.push_back(r);
            out.push_back(std::move(ml));
          }
          firstm = false;
        }
        out.push_back(std::move(l));
      }
    }
    if (firstm) {  // an empty item still shows its marker
      Line l;
      Run r;
      r.text = m;
      r.x = marker_x;
      r.width = mw;
      r.style.has_color = true;
      r.style.color = mcol;
      l.runs.push_back(r);
      out.push_back(std::move(l));
    }
  }
}

// One block inside a nested list item (recursion target for lists all the way
// down).  Appends the lines it produces to `out`, in document order.
void DocView::nested_item_lines(const Block& sb, int text_x, std::vector<Line>& out) {
  std::vector<Line> lines;
  switch (sb.type) {
    case Block::Heading: {
      Span base;
      base.bold = true;
      base.has_color = true;
      base.color = theme_.heading[std::min(6, std::max(1, sb.level))];
      build_lines(sb.spans, text_x, content_w_ - text_x, base, lines);
      break;
    }
    case Block::Paragraph:
      build_lines(sb.spans, text_x, content_w_ - text_x, Span{}, lines);
      break;
    case Block::CodeBlock: {
      Span cb;
      cb.has_color = true;
      cb.color = theme_.code_fg;
      for (auto& cl : split_lines(sb.code)) {
        Line l;
        l.kind = Line::Code;
        Run r;
        r.text = cl;
        r.x = text_x;
        r.width = str_width(cl);
        r.style = cb;
        l.runs.push_back(r);
        lines.push_back(std::move(l));
      }
      break;
    }
    case Block::List:
      nested_list_lines(sb, text_x, lines);
      break;
    case Block::Quote:
      // a quote inside a nested item keeps its bar; quote_lines sets it
      for (auto& sublist : sb.items)
        for (const Block& qb : sublist)
          quote_lines(out, qb, text_x + 2, std::vector<int>{text_x});
      return;
    case Block::Table: {
      // Drawn by draw_table from its own line kind, exactly like the "table in
      // a top-level list item" case; the rows travel like ordinary lines.
      BlockLayout tmp;
      tmp.row = 0;
      int row = 0;
      layout_table(sb, text_x, content_w_ - text_x, tmp, row);
      lines = std::move(tmp.lines);
      break;
    }
    case Block::Hr: {
      Line l;
      l.kind = Line::Rule;
      lines.push_back(std::move(l));
      break;
    }
    default: {
      // Never drop content: anything else is shown as its plain text - the
      // same fallback the top-level list-item switch uses.
      std::string t = sb.type == Block::MathBlock ? latex_to_unicode(sb.code, true)
                    : !sb.spans.empty()           ? spans_plain_text(sb.spans)
                                                  : sb.code;
      if (!t.empty()) {
        std::vector<Span> sp;
        Span s2;
        s2.text = t;
        if (sb.type == Block::MathBlock) { s2.has_color = true; s2.color = theme_.math_fg; }
        sp.push_back(s2);
        build_lines(sp, text_x, content_w_ - text_x, Span{}, lines);
      }
      break;
    }
  }
  for (auto& l : lines) out.push_back(std::move(l));
}

// Builds wrapped, styled lines from a list of spans.
void DocView::quote_lines(std::vector<Line>& out, const Block& qb, int indent,
                          std::vector<int> bars, std::vector<RGB> bar_cols) {
  if (qb.type == Block::Quote) {
    // > > nested: one more bar in the column the inner text used to start at
    bars.push_back(indent);
    bar_cols.push_back(theme_.quote_bar);
    for (auto& sublist : qb.items)
      for (const Block& inner : sublist)
        quote_lines(out, inner, indent + 2, bars, bar_cols);
    return;
  }
  std::vector<Line> lines;
  switch (qb.type) {
    case Block::Heading: {
      Span base;
      base.bold = true;
      base.has_color = true;
      base.color = theme_.heading[std::min(6, std::max(1, qb.level))];
      build_lines(qb.spans, indent, content_w_ - indent, base, lines);
      break;
    }
    case Block::Paragraph:
    case Block::Html: {
      Span base;
      base.has_color = true;
      base.color = theme_.quote_fg;
      build_lines(qb.spans.empty() ? std::vector<Span>{} : qb.spans, indent,
                  content_w_ - indent, base, lines);
      break;
    }
    case Block::CodeBlock: {
      Span base;
      base.has_color = true;
      base.color = theme_.code_fg;
      for (auto& cl : split_lines(qb.code)) {
        Line l;
        l.kind = Line::Code;
        Run r;
        r.text = cl;
        r.x = indent;
        r.width = str_width(cl);
        r.style = base;
        l.runs.push_back(r);
        lines.push_back(std::move(l));
      }
      break;
    }
    case Block::Hr: {
      Line l;
      l.kind = Line::Rule;
      lines.push_back(std::move(l));
      break;
    }
    case Block::List: {
      // A list inside a quote (before 0.3.27 it fell through to `default`,
      // whose spans/code are empty for a list - the whole list vanished).
      nested_list_lines(qb, indent, lines);
      // Lines that come back from a deeper quote already carry their own bar
      // chain, which starts at this level: the enclosing bars go in front of
      // it instead of overwriting it.
      for (Line& l : lines) {
        l.bars.insert(l.bars.begin(), bars.begin(), bars.end());
        l.bar_rgbs.insert(l.bar_rgbs.begin(), bar_cols.begin(), bar_cols.end());
        out.push_back(std::move(l));
      }
      lines.clear();
      break;
    }
    case Block::Table: {
      // A table inside a quote (same disappearance as lists before 0.3.27):
      // laid out like a table in a list item, the rows get the quote bars from
      // the loop below and draw_table paints them.
      BlockLayout tmp;
      tmp.row = 0;
      int row = 0;
      layout_table(qb, indent, content_w_ - indent, tmp, row);
      lines = std::move(tmp.lines);
      break;
    }
    default: {
      std::string t = qb.type == Block::MathBlock ? latex_to_unicode(qb.code, true)
                    : !qb.spans.empty()           ? spans_plain_text(qb.spans)
                                                  : qb.code;
      if (!t.empty()) {
        std::vector<Span> sp;
        Span s2;
        s2.text = t;
        s2.has_color = true;
        s2.color = theme_.quote_fg;
        if (qb.type == Block::MathBlock) s2.color = theme_.math_fg;
        sp.push_back(s2);
        Span base;
        base.has_color = true;
        base.color = theme_.quote_fg;
        build_lines(sp, indent, content_w_ - indent, base, lines);
      }
      break;
    }
  }
  for (Line& l : lines) {
    l.bars = bars;
    l.bar_rgbs = bar_cols;
    out.push_back(std::move(l));
  }
}

// One Luogu directive container: callout (coloured bar + bold title),
// align{left|center|right}, epigraph (right-aligned, dimmed, attribution) or
// an unknown name (content passes through unchanged).  Nesting works because
// children go through directive_child_layout, which calls back into here.
// A callout title sits on a faint wash of its own colour so it reads as a
// collapsible-box header instead of an ordinary bold line.
RGB DocView::band_tint(RGB c) const {
  RGB b = theme_.bg;
  return RGB{(uint8_t)((b.r * 84 + c.r * 16) / 100),
             (uint8_t)((b.g * 84 + c.g * 16) / 100),
             (uint8_t)((b.b * 84 + c.b * 16) / 100)};
}

void DocView::directive_layout(BlockLayout& bl, const Block& b, int& row, int indent,
                               const std::vector<int>& bars, const std::vector<RGB>& bar_cols,
                               bool custom, RGB bar_rgb) {
  if (b.dir_leaf) return;
  bool callout = is_callout_name(b.x().dir_name);
  RGB c = callout ? callout_color(b.x().dir_name) : bar_rgb;
  bool cu = custom || callout;
  // A titled Luogu callout is a folding box: collapsed unless {open} says so,
  // clicking the title band toggles it (DocView::toggle_box_at).
  bool collapsible = callout && !b.x().dir_label.empty() && opt_.fold_ui;
  bool expanded = true;
  if (collapsible) {
    auto it = box_open_.find(b.uid);
    if (it == box_open_.end()) it = box_open_.emplace(b.uid, b.dir_open).first;
    expanded = it->second;
  }
  // A callout draws its own bar in column `indent`; everything belonging to it
  // (title, content, nested containers) carries that column plus its colour.
  std::vector<int> own_bars = bars;
  std::vector<RGB> own_cols = bar_cols;
  if (callout) { own_bars.push_back(indent); own_cols.push_back(c); }
  if (callout && !b.x().dir_label.empty()) {
    // The title is ordinary inline markup - Luogu titles regularly carry
    // formulas (:::info[$x^2$ 标题]) - so parse and wrap it like a paragraph.
    std::vector<Span> sp = inline_parser_.parse_inline(b.x().dir_label);
    Span base;
    base.bold = true;
    base.has_color = true;
    base.color = c;
    std::vector<Line> tl;
    build_lines(sp, indent + 2, content_w_ - indent - 2, base, tl);
    if (tl.empty()) tl.resize(1);
    if (collapsible) {
      tl[0].arrow_col = indent - 1;  // margin cell left of the callout bar
      tl[0].arrow_open = expanded;
      tl[0].arrow_rgb = c;
    }
    RGB tint = band_tint(c);
    RGB htint = band_hover_tint(c);
    for (Line& l : tl) {
      l.bars = own_bars;
      l.bar_rgbs = own_cols;
      l.bars_custom = cu;
      l.bar_rgb = c;
      l.toggle_uid = collapsible ? b.uid : -1;
      l.band = true;
      l.band_bg = tint;
      l.band_hover = htint;
      l.band_x0 = indent;             // from the callout's own bar column ...
      l.band_x1 = content_w_ - 1;     // ... to the right content edge
      l.row = row - bl.row;
      bl.lines.push_back(std::move(l));
      row += l.rows;
    }
  }
  std::vector<int> bars2 = own_bars;
  std::vector<RGB> cols2 = own_cols;
  int ind2 = indent;
  if (callout) ind2 = indent + 2;

  std::string a = to_lower(b.x().dir_attrs);
  Align al = Align::Left;
  bool shift = false, epi = false;
  if (b.x().dir_name == "align") {
    al = a == "center" ? Align::Center : a == "right" ? Align::Right : Align::Left;
    shift = al != Align::Left;
  } else if (b.x().dir_name == "epigraph") {
    al = Align::Right;
    shift = epi = true;
  }

  size_t first = bl.lines.size();
  static const std::vector<Block> no_blocks;
  const std::vector<Block>& sub = b.items.empty() ? no_blocks : b.items[0];
  if (!collapsible || expanded)
    for (const Block& sb : sub)
      directive_child_layout(bl, sb, row, ind2, bars2, cols2, cu, c);

  if (shift) {
    // move each built line so its content sits centred / right-aligned inside
    // the content width
    for (size_t k = first; k < bl.lines.size(); k++) {
      Line& l = bl.lines[k];
      if (l.runs.empty()) continue;
      if (prop_line(l)) {
        // proportional: aligned to the pixel, not to the cell
        long cu = (long)std::max(1, cell_w()) * 64;
        long minu = LONG_MAX, maxu = 0;
        for (const auto& r : l.runs) {
          long a = r.px >= 0 ? r.px : r.x * cu;
          long e = a + (r.px >= 0 ? run_u(r, l.face) : r.width * cu);
          minu = std::min(minu, a);
          maxu = std::max(maxu, e);
        }
        long du = al == Align::Center ? (content_w_ * cu - (maxu - minu)) / 2 - minu
                                      : (content_w_ - 1) * cu - maxu;
        for (auto& r : l.runs) {
          if (r.px < 0) { r.x += (int)(du / cu); continue; }
          set_run_px(r, r.px + du, run_u(r, l.face));
        }
        continue;
      }
      int minx = 1 << 30, maxx = 0;
      for (const auto& r : l.runs) {
        if (r.width <= 0 && r.text.empty()) continue;
        minx = std::min(minx, r.x);
        maxx = std::max(maxx, r.x + r.width);
      }
      if (minx > maxx) continue;
      int delta = al == Align::Center ? (content_w_ - (maxx - minx)) / 2 - minx
                                      : (content_w_ - 1) - maxx;
      for (auto& r : l.runs) r.x += delta;
    }
  }
  if (epi) {
    // readable quote colour instead of DIM-on-muted: the epigraph used to be
    // the darkest text on the page
    for (size_t k = first; k < bl.lines.size(); k++)
      for (auto& r : bl.lines[k].runs) {
        if (!r.style.has_color) { r.style.has_color = true; r.style.color = theme_.quote_fg; }
      }
    if (!b.x().dir_label.empty()) {
      Line l;
      Run r;
      r.text = b.x().dir_label;
      r.width = str_width(r.text);
      r.x = std::max(1, content_w_ - 1 - r.width);
      r.style.has_color = true;
      r.style.color = theme_.muted;
      if (prop_) {   // flush with the right edge of the proportional text
        long cu = (long)std::max(1, cell_w()) * 64, w = run_u(r, 0);
        set_run_px(r, std::max(cu, (content_w_ - 1) * cu - w), w);
      }
      l.runs.push_back(r);
      l.bars = bars;
      l.bar_rgbs = bar_cols;
      l.bars_custom = custom;
      l.bar_rgb = bar_rgb;
      l.row = row - bl.row;
      bl.lines.push_back(std::move(l));
      row += 1;
    }
  }
}

// One child block inside a directive container.  Everything ends up as lines
// of the SAME BlockLayout (tables go through layout_table, formulas through
// build_lines so their bitmaps reserve rows just like everywhere else).
void DocView::directive_child_layout(BlockLayout& bl, const Block& sb, int& row, int indent,
                                     const std::vector<int>& bars,
                                     const std::vector<RGB>& bar_cols, bool custom, RGB bar_rgb) {
  auto stamp = [&](std::vector<Line>& lines) {
    for (auto& l : lines) {
      if (!l.bars.empty() || !bars.empty()) {
        if (l.bars.empty()) { l.bars = bars; l.bar_rgbs = bar_cols; }
        if (custom) { l.bars_custom = true; l.bar_rgb = bar_rgb; }
      }
      l.row = row - bl.row;
      bl.lines.push_back(std::move(l));
      row += l.rows;
    }
  };
  switch (sb.type) {
    case Block::Directive:
      directive_layout(bl, sb, row, indent, bars, bar_cols, custom, bar_rgb);
      return;
    case Block::Heading: {
      Span base;
      base.bold = true;
      base.has_color = true;
      base.color = theme_.heading[std::min(6, std::max(1, sb.level))];
      std::vector<Line> lines;
      build_lines(sb.spans, indent, content_w_ - indent, base, lines);
      stamp(lines);
      return;
    }
    case Block::Paragraph:
    case Block::Html: {
      std::vector<Line> lines;
      build_lines(sb.spans, indent, content_w_ - indent, Span{}, lines);
      stamp(lines);
      return;
    }
    case Block::CodeBlock: {
      Span base;
      base.has_color = true;
      base.color = theme_.code_fg;
      int idx = 0;
      for (auto& cl : split_lines(sb.code)) {
        Line l;
        l.kind = Line::Code;
        l.code_index = idx++;
        l.code_text = cl;
        Run r;
        r.text = cl;
        r.x = indent;
        r.width = str_width(cl);
        r.style = base;
        l.runs.push_back(r);
        std::vector<Line> one{std::move(l)};
        stamp(one);
      }
      return;
    }
    case Block::Hr: {
      std::vector<Line> lines(1);
      lines[0].kind = Line::Rule;
      stamp(lines);
      return;
    }
    case Block::MathBlock: {
      Span ms;
      ms.kind = Span::Math;
      ms.tex = sb.code;
      ms.display_math = true;
      std::vector<Line> lines;
      build_lines(std::vector<Span>{ms}, indent, content_w_ - indent, Span{}, lines);
      stamp(lines);
      return;
    }
    case Block::Table:
      layout_table(sb, indent, content_w_ - indent, bl, row);
      return;
    case Block::Quote: {
      std::vector<Line> lines;
      quote_lines(lines, sb, indent, bars, bar_cols);
      if (custom)
        for (auto& l : lines) { l.bars_custom = true; l.bar_rgb = bar_rgb; }
      stamp(lines);
      return;
    }
    case Block::List: {
      int li = 0;
      for (size_t k = 0; k < sb.items.size(); k++) {
        bool task = k < sb.item_is_task.size() && sb.item_is_task[k];
        bool checked = k < sb.item_checked.size() && sb.item_checked[k];
        std::string marker = task ? (checked ? "[x] " : "[ ] ")
                           : !sb.x().marker.empty() ? sb.x().marker + " "
                           : sb.ordered ? std::to_string(sb.start_num + li) + ". "
                                        : "\u2022 ";
        li++;
        int mw = str_width(marker);
        bool firstm = true;
        for (const Block& ib : sb.items[k]) {
          if (ib.type != Block::Paragraph && ib.type != Block::Html) {
            directive_child_layout(bl, ib, row, indent + mw, bars, bar_cols, custom, bar_rgb);
            firstm = false;
            continue;
          }
          std::vector<Line> lines;
          build_lines(ib.spans, indent + mw, content_w_ - indent - mw, Span{}, lines);
          for (auto& l : lines) {
            if (firstm) {
              Run r;
              r.text = marker;
              r.x = indent;
              r.width = mw;
              r.style.has_color = true;
              r.style.color = task ? (checked ? RGB{140, 195, 140} : theme_.muted)
                                   : theme_.bullet;
              l.runs.insert(l.runs.begin(), r);
              firstm = false;
            }
            std::vector<Line> one{std::move(l)};
            stamp(one);
          }
        }
        if (firstm) row += 0;  // empty item: nothing to show
      }
      return;
    }
    default:
      return;
  }
}

bool DocView::prop_line(const Line& l) {
  for (const Run& r : l.runs)
    if (r.px >= 0) return true;
  return false;
}

// The advance of a laid-out run in 1/64 px, measured the way build_lines did.
long DocView::run_u(const Run& r, int face) const {
  long cu = (long)std::max(1, cell_w()) * 64;
  if (r.img >= 0 && r.img < (int)assets_.size()) return (long)assets_[(size_t)r.img]->px_w * 64;
  if (!prop_) return r.width * cu;
  if (r.style.kind == Span::Code && face == 0) return str_width(r.text) * cu;
  int st = r.style.kind == Span::Code ? 0
         : (r.style.bold ? PropFont::Bold : 0) | (r.style.italic ? PropFont::Italic : 0);
  return prop_->face(face)->text_u(r.text, st);
}

void DocView::set_run_px(Run& r, long u, long w) const {
  long cu = (long)std::max(1, cell_w()) * 64;
  if (u < 0) u = 0;
  r.px = (int)u;
  r.x = (int)(u / cu);
  r.width = std::max(1, (int)((u + std::max(0L, w) + cu - 1) / cu) - r.x);
}

void DocView::build_lines(const std::vector<Span>& spans, int indent, int width, const Span& base,
                          std::vector<Line>& out) {
  if (width <= 4) width = 4;
  int cw = std::max(1, cell_w()), chh = std::max(1, cell_h());
  // Page renderer with proportional faces: every width below is in 1/64 px
  // (PropFont units) instead of cells, and the runs get pixel positions.
  PropFont* pf = prop_ ? prop_->face(prop_face_) : nullptr;
  const long cell_u = (long)cw * 64;
  const bool mono_code = prop_face_ == 0;   // body code spans keep the cell font
  auto pstyle = [](const RunStyle& st) {
    return (st.bold ? PropFont::Bold : 0) | (st.italic ? PropFont::Italic : 0);
  };
  auto text_w = [&](const std::string& t, const RunStyle& st) -> int {
    if (!pf) return str_width(t);
    if (st.kind == Span::Code && mono_code) return (int)(str_width(t) * cell_u);
    return (int)pf->text_u(t, st.kind == Span::Code ? 0 : pstyle(st));
  };
  const long wlimit = pf ? width * cell_u : width;
  struct Atom {
    std::string text;
    RunStyle style;  // converted once per span (a link is looked up once, not per word)
    int w = 0;
    bool space = false;
    bool brk = false;     // line may break after this atom
    int img = -1;
    int px_w = 0, px_h = 0;
    double baseline = 0;
    bool is_math = false, is_display = false;
    std::string tex;
    std::string src;
    bool is_image = false;
  };
  std::vector<Atom> atoms;
  {
    size_t guess = 1;  // about one atom per word and one per space
    for (const Span& sp : spans) guess += 1 + sp.text.size() / 3;
    atoms.reserve(guess);
  }
  for (const Span& sp : spans) {
    Span style = base;
    if (sp.bold) style.bold = true;
    if (sp.italic) style.italic = true;
    if (sp.strike) style.strike = true;
    if (sp.underline || sp.is_link) style.underline = true;
    if (sp.kind == Span::Code) {
      style.has_color = true;
      style.color = theme_.code_fg;
      style.kind = Span::Code;   // runs keep the kind: draw gives them a wash
    }
    if (sp.is_link && sp.kind != Span::Image) {
      style.has_color = true;
      style.color = theme_.link;
      style.is_link = true;    // hit testing needs the URL on the run
      style.link = sp.link;
    }
    if (sp.has_color) { style.has_color = true; style.color = sp.color; }
    const RunStyle rstyle(style);
    switch (sp.kind) {
      case Span::Text: {
        const std::string& t = sp.text;
        size_t i = 0;
        std::string cur;
        int cur_w = 0;
        auto flush_word = [&]() {
          if (!cur.empty()) {
            Atom a;
            a.text = cur;
            a.style = rstyle;
            a.w = pf ? text_w(cur, rstyle) : cur_w;
            a.brk = true;
            atoms.push_back(std::move(a));
            cur.clear();
            cur_w = 0;
          }
        };
        while (i < t.size()) {
          unsigned char c0 = (unsigned char)t[i];
          if (c0 > ' ' && c0 < 0x7F) {  // printable ASCII, not a space: part of a word
            cur += (char)c0;
            cur_w++;
            i++;
            continue;
          }
          size_t save = i;
          uint32_t cp = utf8_next(t, i);
          int cwid = cp_width(cp);
          if (cp == ' ' || cp == '\t' || cp == '\n') {
            flush_word();
            size_t j = i;
            while (j < t.size() && (t[j] == ' ' || t[j] == '\t' || t[j] == '\n')) j++;
            i = j;
            Atom a;
            a.text = " ";
            a.space = true;
            a.w = pf ? pf->advance_u(' ', pstyle(rstyle)) : 1;
            a.brk = true;
            a.style = rstyle;
            atoms.push_back(std::move(a));
            continue;
          }
          if (cwid == 2) {  // CJK: breakable between characters
            flush_word();
            Atom a;
            a.text.assign(t, save, i - save);
            a.style = rstyle;
            a.w = pf ? text_w(a.text, rstyle) : 2;
            a.brk = true;
            atoms.push_back(std::move(a));
            continue;
          }
          cur.append(t, save, i - save);
          cur_w += cwid;
        }
        flush_word();
        break;
      }
      case Span::Code: {
        Atom a;
        a.text = " " + sp.text + " ";
        a.style = rstyle;
        a.w = text_w(a.text, rstyle);
        a.brk = true;
        atoms.push_back(std::move(a));
        break;
      }
      case Span::Math: {
        Atom a;
        a.is_math = true;
        a.tex = sp.tex;
        a.is_display = sp.display_math;
        a.style = rstyle;
        a.brk = true;
        if (sp.display_math) {
          a.img = -2;  // display maths inside a paragraph: own line
          atoms.push_back(std::move(a));
          break;
        }
        int maxw = std::min((width)*cw, 40 * cw);
        int maxh = std::max(chh * 2, (int)(chh * 3.2));
        auto asset = asset_for_math(sp.tex, false, maxw, maxh);
        if (asset->failed) {
          a.text = " " + latex_to_unicode(sp.tex, false) + " ";
          a.style.has_color = true;
          a.style.color = theme_.math_fg;
          a.w = text_w(a.text, a.style);
          atoms.push_back(std::move(a));
        } else {
          a.img = (int)assets_.size();
          assets_.push_back(asset);
          a.px_w = asset->px_w;
          a.px_h = asset->px_h;
          a.baseline = asset->baseline_px;
          a.w = pf ? asset->px_w * 64 : std::max(1, (int)std::ceil((double)asset->px_w / cw));
          atoms.push_back(std::move(a));
        }
        break;
      }
      case Span::Image: {
        if (!opt_.inline_images) {
          Atom a;
          a.text = "[" + (sp.text.empty() ? std::string("image") : sp.text) + "]";
          a.style.has_color = true;
          a.style.color = theme_.link;
          a.w = text_w(a.text, a.style);
          atoms.push_back(std::move(a));
          break;
        }
        Atom a;
        a.is_image = true;
        a.src = sp.link;
        a.style = rstyle;
        a.brk = true;
        int maxh = chh * 2;
        int maxw = std::min(width * cw, 24 * cw);
        auto asset = asset_for_image(sp.link, maxw, maxh, true);
        if (asset->failed) {
          a.text = "[" + (sp.text.empty() ? asset->err : sp.text) + "]";
          a.style.has_color = true;
          a.style.color = theme_.muted;
          a.w = text_w(a.text, a.style);
          atoms.push_back(std::move(a));
        } else {
          a.img = (int)assets_.size();
          assets_.push_back(asset);
          a.px_w = asset->px_w;
          a.px_h = asset->px_h;
          a.w = pf ? asset->px_w * 64 : std::max(1, (int)std::ceil((double)asset->px_w / cw));
          atoms.push_back(std::move(a));
        }
        break;
      }
      case Span::LineBreak: {
        Atom a;
        a.text = "";
        a.w = 0;
        a.brk = false;
        a.style = rstyle;
        // hard break marker
        a.text = "\n";
        atoms.push_back(std::move(a));
        break;
      }
      default: break;
    }
  }
  // greedy wrap
  std::vector<Line> lines;
  {
    long total_w = 0;
    for (const Atom& a : atoms) total_w += a.w;
    lines.reserve((size_t)(total_w / wlimit) + 2);
  }
  Line cur;
  int x = 0;
  auto start_line = [&]() {
    cur.runs.clear();
    cur.rows = 1;
    x = 0;
  };
  size_t i = 0;
  auto emit_text = [&](Atom& a, bool as_space) {  // the atom is not used again: its text moves
    if (!as_space && a.text.empty() && a.img < 0) return;
    if (!as_space) {
      Run r;
      r.text = std::move(a.text);
      r.style = a.style;
      r.x = x;
      r.width = a.w;
      if (a.img >= 0) {
        r.img = a.img;
        r.rows = std::max(1, (int)std::ceil((double)a.px_h / chh));
        r.width = a.w;
      }
      cur.rows = std::max(cur.rows, r.rows);
      if (!cur.runs.empty() && cur.runs.back().img < 0 && r.img < 0 &&
          cur.runs.back().style.color == r.style.color &&
          cur.runs.back().style.bold == r.style.bold &&
          cur.runs.back().style.italic == r.style.italic &&
          cur.runs.back().style.underline == r.style.underline &&
          cur.runs.back().style.strike == r.style.strike &&
          cur.runs.back().style.has_color == r.style.has_color &&
          cur.runs.back().style.kind == r.style.kind &&
          cur.runs.back().style.link_id == r.style.link_id) {
        cur.runs.back().text += r.text;
        cur.runs.back().width += r.width;
      } else {
        cur.runs.push_back(std::move(r));
      }
      x += a.w;
    } else {
      Run r;
      r.text = " ";
      r.style = a.style;
      r.x = x;
      r.width = a.w;
      // proportional: a space joins only a run in the same face, which draws
      // it exactly as wide as it was measured
      if (!cur.runs.empty() && cur.runs.back().img < 0 && cur.runs.back().style.has_color == r.style.has_color &&
          cur.runs.back().style.color == r.style.color &&
          (!pf || (cur.runs.back().style.bold == r.style.bold &&
                   cur.runs.back().style.italic == r.style.italic &&
                   cur.runs.back().style.kind == r.style.kind))) {
        cur.runs.back().text += " ";
        cur.runs.back().width += a.w;
      } else {
        cur.runs.push_back(std::move(r));
      }
      x += a.w;
    }
  };
  auto trim_line = [&]() {
    if (!cur.runs.empty() && cur.runs.back().img < 0) {
      while (!cur.runs.empty()) {
        Run& r = cur.runs.back();
        std::string t = rtrim(r.text);
        int removed = pf ? (t.size() < r.text.size() ? text_w(r.text.substr(t.size()), r.style) : 0)
                         : r.width - str_width(t);
        if (removed > 0) { r.text = t; r.width -= removed; }
        if (r.text.empty()) cur.runs.pop_back();
        else break;
      }
    }
  };
  while (i < atoms.size()) {
    Atom& a = atoms[i];
    if (a.text == "\n" && a.img < 0) {  // hard break
      trim_line();
      cur.row = (int)lines.size();
      lines.push_back(std::move(cur));
      start_line();
      i++;
      continue;
    }
    if (a.img == -2) {  // display maths inside a paragraph: its own centred line
      trim_line();
      if (!cur.runs.empty()) {
        cur.row = (int)lines.size();
        lines.push_back(std::move(cur));
        start_line();
      }
      Line l;
      l.kind = Line::Image;
      int maxw = content_w_ * cw - 8;
      int maxh = std::max(chh * 3, view_rows_ * opt_.max_image_rows_pct / 100 * chh);
      auto asset = asset_for_math(a.tex, true, maxw, maxh);
      if (!asset->failed) {
        l.img = (int)assets_.size();
        assets_.push_back(asset);
        l.img_rows = asset->rows;
        l.rows = asset->rows;
      } else {
        std::vector<Span> sp;
        Span s2;
        s2.text = latex_to_unicode(a.tex, true);
        s2.has_color = true;
        s2.color = theme_.math_fg;
        sp.push_back(s2);
        std::vector<Line> ml;
        build_lines(sp, indent + 2, content_w_ - indent - 4, Span{}, ml);
        for (auto& ml2 : ml) { ml2.row = (int)lines.size(); lines.push_back(ml2); }
        start_line();
        i++;
        continue;
      }
      l.row = (int)lines.size();
      lines.push_back(std::move(l));
      start_line();
      i++;
      continue;
    }
    if (a.space) {
      if (cur.runs.empty()) { i++; continue; }  // no leading space
      emit_text(a, true);
      i++;
      continue;
    }
    if (x + a.w > wlimit && x > 0) {
      // wrap
      trim_line();
      cur.row = (int)lines.size();
      lines.push_back(std::move(cur));
      start_line();
      continue;  // retry atom on the new line
    }
    emit_text(a, false);
    i++;
  }
  trim_line();
  if (!cur.runs.empty() || lines.empty()) {
    cur.row = (int)lines.size();
    lines.push_back(std::move(cur));
  }
  for (auto& l : lines) {
    l.row = 0;
    if (pf) {
      // pixel position from the origin column, and the cells it touches
      l.face = (uint8_t)prop_face_;
      for (auto& r : l.runs) set_run_px(r, indent * cell_u + r.x, r.width);
      continue;
    }
    for (auto& r : l.runs) r.x += indent;
  }
  for (auto& l : lines) out.push_back(std::move(l));
}

}  // namespace mdt
