// render.h : document layout + drawing (text grid) with graphics overlays.
#pragma once
#include <tuple>   // libc++'s <map> needs std::forward_as_tuple (Xcode 15+)
#include <map>
#include <tuple>
#include <memory>
#include <string>
#include <vector>

#include "image.h"
#include "mdmath.h"
#include "md.h"
#include "svg.h"
#include "term.h"
#include "util.h"

namespace mdt {

struct Theme {
  RGB bg{24, 26, 31};
  RGB fg{222, 226, 232};
  RGB muted{130, 137, 151};
  RGB heading[7] = {{0, 0, 0},
                    {126, 197, 255},   // h1
                    {139, 210, 214},   // h2
                    {164, 208, 254},   // h3
                    {198, 208, 224},   // h4
                    {186, 190, 200},   // h5
                    {172, 176, 186}};  // h6
  RGB link{102, 170, 245};
  RGB code_fg{222, 178, 128};
  RGB code_bg{32, 35, 42};
  RGB code_frame{58, 63, 74};
  RGB quote_fg{168, 176, 190};
  RGB quote_bar{94, 129, 172};
  RGB bullet{126, 197, 255};
  RGB rule{66, 72, 86};
  RGB table_border{70, 77, 92};
  RGB table_header_bg{38, 42, 53};
  RGB table_header_fg{198, 214, 235};
  RGB math_fg{235, 219, 178};
  RGB status_bg{32, 35, 42};
  RGB status_fg{158, 166, 180};
  RGB marker_bg{58, 63, 74};
  RGB image_frame{60, 66, 80};
  bool flat_bg = true;     // document panels share the page background
  bool syntax = true;      // light syntax highlighting inside code blocks
  bool sprites = true;     // draw block characters as graphics sprites
  double baseline = 0.76;  // font baseline as a fraction of the cell height
};

// Enlarged text for the page renderer (--render=image): a heading drawn with
// glyphs `scale` times the cell size, so each character covers scale x scale
// cells.  The cell grid underneath holds only the background; whoever turns
// the frame into pixels draws these on top.
struct BigText {
  int x = 0, y = 0;       // top-left screen cell
  int scale = 2;
  struct Piece {
    std::string text;
    RGB fg{0, 0, 0};
    uint8_t attr = 0;
    int col = 0;          // in enlarged cells, from x
  };
  std::vector<Piece> pieces;
  RGB bg{0, 0, 0};
  int clip_y0 = 0, clip_y1 = 0;  // screen rows it may paint: [clip_y0, clip_y1)
};

// Proportional text for the page renderer (--render=image, PropFonts): one
// laid-out line whose runs carry pixel positions.  The cell grid underneath
// holds only the background; PageRaster draws the pieces on top.
struct PropText {
  int x0_px = 0;      // pixel x the piece positions count from
  int y = 0;          // screen row of the line's top
  int rows = 1;       // rows the face is centred in (2 for the big headings)
  int face = 0;       // 0 body, 1 heading 1, 2 heading 2 (PropFonts::face)
  struct Piece {
    std::string text;
    RGB fg{0, 0, 0};
    RGB wash{0, 0, 0};
    bool has_wash = false;  // inline code: a background behind the piece
    bool mono = false;      // inline code in body text: the cell font, cell by cell
    int style = 0;          // PropFont::Bold | PropFont::Italic
    uint8_t attr = 0;       // A_UNDER, A_STRIKE, A_DIM
    long px_u = 0;          // pen start, 1/64 px from x0_px
  };
  std::vector<Piece> pieces;
  int clip_y0 = 0, clip_y1 = 0;   // screen rows it may paint: [clip_y0, clip_y1)
};

struct PropFonts;

// Minimal highlighter for common languages (keywords/strings/comments/numbers).
struct CodeHighlight {
  std::vector<std::vector<RGB>> colors;  // per line, per code point (0,0,0 = default)
  bool any = false;
};
CodeHighlight highlight_code(const std::string& code, const std::string& lang, const Theme& th);

struct RenderOptions {
  int content_margin = 1;       // blank columns left/right
  int paragraph_gap = 1;        // blank rows between paragraphs
  int max_image_rows_pct = 60;  // image height cap (% of the viewport)
  bool show_line_numbers = false;
  bool inline_images = true;
  bool remote_images = true;   // fetch http(s):// pictures at all
  bool async_images = false;   // ... on a worker thread (interactive reading)
  bool text_math = false;       // force the plain-Unicode maths fallback
  bool fold_ui = true;          // callout boxes fold (off = plain-text dump:
                                // always show the full content, no arrows)
  bool lazy_metrics = true;     // typeset only formulas that are on screen
  int em_px_override = 0;       // 0 = derive from the cell size
  bool code_fit = false;        // code frames hug the code instead of the page
  // Page renderer only: level 1-2 headings at twice the size (BigText).  A
  // text terminal cannot draw them, so this stays off everywhere else.
  bool big_headings = false;
  // Interactive reader: lay out only what the first screen needs and the rest
  // in idle moments (layout_step()).  Everything that needs a row further
  // down (row_of_block, scroll_to, scroll_end, draw) lays out up to it first.
  // Off for --dump/--screenshot and the tools: they want the whole layout.
  bool progressive_layout = false;
  int progressive_min_blocks = 2000;  // smaller documents are laid out at once
  double progressive_first_ms = 40.0; // laid out beyond the first screen up front
};

class DocView {
 public:
  void set_terminal(Terminal* t) { term_ = t; }
  void set_math(MathRenderer* m) { math_ = m; }
  void set_theme(const Theme& th) {
    theme_ = th;
    // A formula's bitmap has the theme's ink colour and the page background
    // composited into it, and the layout keeps those bitmaps, so re-theming
    // without rebuilding them leaves the old theme's formulas - including
    // their background - on screen (issue #3).  relayout() rebuilds them;
    // theme_gen() lets the caller re-key the terminal's image cache too.
    theme_gen_++;
    // relayout() drops the layout's own caches (assets_, asset_map_,
    // clip_cache_) and rebuilds the pictures for the new colours.  The image
    // loader is deliberately *not* cleared: it holds downloaded pictures, which
    // do not depend on the theme, and clearing it makes mdt download every
    // picture again (tools/async_image_test.py catches exactly that).
    relayout();
  }
  int theme_gen() const { return theme_gen_; }
  // Another colour theme for the same geometry (the `t` key).  Nothing is laid
  // out here: every block remembers the theme it was laid out with, and draw()
  // lays out again only the stale blocks it is about to show.  A full
  // relayout of a 10 MB document took ~0.8 s per key press.  set_theme() stays
  // the full rebuild (the cell size changed, the theme came with new options).
  void recolour(const Theme& th);
  void set_options(const RenderOptions& o) { opt_ = o; lazy_metrics_ = o.lazy_metrics; }
  const RenderOptions& options() const { return opt_; }
  void set_document(MdDocument doc, const std::string& path, const std::string& base_dir);
  void release();  // frees the document + layout (before a reload parses the new file)
  const MdDocument& doc() const { return doc_; }
  const std::string& path() const { return path_; }
  const Theme& theme() const { return theme_; }

  void set_width(int cols);
  int width() const { return cols_; }
  void relayout();
  // After a draw measured formulas (layout_dirty()): lays out only the blocks
  // that showed them again.  Same result as relayout(), much cheaper.
  void refresh_layout();
  std::string layout_signature() const;  // tests: a text fingerprint of the layout
  // True when a formula measured during drawing disagrees with the layout
  // estimate; the caller should relayout once (all metrics are cached by then).
  bool layout_dirty() const { return layout_dirty_; }
  void set_lazy_metrics(bool on) { lazy_metrics_ = on; }
  // Off-screen rendering (--screenshot): there is no terminal to ask, and the
  // caller composites the images itself, so bitmaps are always built.
  void set_offscreen(bool on) { offscreen_ = on; }
  int cell_w() const;
  int cell_h() const;

  // While the layout is still incomplete (progressive_layout) this is an
  // estimate: the laid-out rows plus the average block height times the
  // blocks still to do.  Exact once layout_complete().
  int total_rows() const { return total_rows_; }
  bool layout_complete() const { return layout_.size() >= doc_.blocks.size(); }
  // Lays out more blocks for about `budget_ms`; true when anything was added.
  bool layout_step(double budget_ms);
  void finish_layout() { extend_layout(doc_.blocks.size(), -1, -1.0); }
  int laid_blocks() const { return (int)layout_.size(); }
  int block_count() const { return (int)doc_.blocks.size(); }

  // Introspection for --diag and tools/mem_report.cpp: what the laid-out
  // document costs.  A reader that refuses to say how much memory it wants is
  // hard to argue with.
  struct LayoutStats {
    int rows = 0;
    int blocks = 0;
    size_t lines = 0, runs = 0, cells = 0, run_bytes = 0;
  };
  LayoutStats layout_stats() const;
  static void struct_sizes(size_t* block, size_t* span, size_t* line, size_t* run, size_t* cell);
  int block_at_row(int row) const;
  int row_of_block(int block);  // lays out up to the block first
  const Block& block(int i) const { return doc_.blocks[(size_t)i]; }

  void scroll_to(int row);
  void scroll_by(int dy);
  void scroll_page(int dir);
  void scroll_home();
  void scroll_end();
  int scroll_top() const { return scroll_; }
  // The last scroll was G / End: a resize or a reload that changes the height
  // of the document keeps the end in view (App::render() calls scroll_end()).
  bool at_end() const { return at_end_; }
  int view_rows() const { return view_rows_; }
  void set_view_rows(int r) { view_rows_ = r; }

  // Renders the visible part into `scr` and fills images() with placements.
  void draw(Screen& scr, int x0, int y0, int w, int h, int scroll_row);
  const std::vector<PlacedImage>& images() const { return images_; }
  const std::vector<BigText>& big_texts() const { return big_texts_; }
  const std::vector<PropText>& prop_texts() const { return prop_texts_; }
  // Page renderer: lay text out in these proportional faces (nullptr = the
  // cell grid).  Returns whether it changed; the caller then relayouts.
  bool set_prop_fonts(std::shared_ptr<PropFonts> f) {
    if (f == prop_) return false;
    prop_ = std::move(f);
    return true;
  }
  bool prop_text() const { return prop_ != nullptr; }
  // Downloads that finished since the last call; the event loop then relayouts
  // and redraws.  Never blocks.
  bool poll_images();
  bool images_pending() const { return loader_.busy(); }
  // Forget downloaded pictures (the "reload images" key).
  void clear_image_cache() { loader_.clear(); }

  std::string plain_text() const;

  // cell geometry helpers (used by the app for hit testing)
  int content_cols() const { return content_w_; }
  // Screen-cell hit test for links: true when (mx, my) is inside a link run
  // of the currently laid-out, scrolled document; `url` receives its target.
  bool link_at(int mx, int my, std::string& url) const;
  // Screen-cell hit test for callout title bands: folds/unfolds the box and
  // relayouts.  True when something changed (the caller redraws).
  bool toggle_box_at(int mx, int my);
  // opens the folding boxes listed by uid, outermost first (search / outline /
  // J,K jumps into a folded box would otherwise land on hidden rows);
  // relayouts when anything actually opened
  bool open_fold_path(const std::vector<int>& uids);
  // uid of the folding-box title band under (mx, my), -1 when none
  int fold_title_at(int mx, int my) const;
  bool set_hover_fold(int uid) {
    if (uid == hover_fold_) return false;
    hover_fold_ = uid;
    return true;
  }

 private:
  // What a laid-out run needs of its Span: 20 bytes instead of 120 (the Span
  // carries three strings).  The link target is interned, see link_id().
  struct RunStyle {
    Span::Kind kind = Span::Text;
    bool bold = false, italic = false, strike = false, underline = false, dim = false;
    bool is_link = false, has_color = false;
    RGB color{0, 0, 0};
    int link_id = -1;
    RunStyle() = default;
    RunStyle(const Span& s);  // NOLINT: implicit on purpose (r.style = span)
    const std::string& link() const;
  };
  struct Run {
    std::string text;
    RunStyle style;
    int x = 0, width = 0;
    int img = -1;  // index into assets_ for maths / inline images
    int rows = 1;
    // Proportional text (page renderer): where the run starts, in 1/64 px
    // from the line's origin column; x and width are then the cells it
    // touches (for hit testing).  -1 = a cell run.  (Fits the padding: a Run
    // stays 72 bytes.)
    int px = -1;
  };
  struct TCell {
    std::string text;
    // Typeset formulas inside the cell.  The cell keeps showing the Unicode
    // transcription (so terminals without graphics, and sixel, still read),
    // and the bitmap - exactly as wide as that transcription and one cell
    // tall, with the page colour behind the ink - is drawn over it.
    struct Piece {
      int col = 0;    // column inside the cell where it starts
      int cols = 1;   // width in cells (= width of the transcription)
      std::string tex;
      bool display = false;
    };
    std::vector<Piece> pieces;
    int x = 0, width = 0;
    Align align = Align::Left;
    int merge = 0;   // Luogu cell merging: 1 "^" up, 2 "<" left, 3 ">" right
    int pad = 1;
    // vertical merge: this slot shows line `v_lno` of the origin row `v_row`
    // (-1 = empty slot of the span, -2 = not shifted); layout centres the
    // origin's content in the display rows of the whole merged block
    int v_row = -2, v_lno = -2;
    bool header = false;
    // a "^" sitting under a colspan group: the vertical separator to its
    // right stays open like in the row above ("^|^" reads like "^|<")
    bool hinherit = false;
  };
  // Field order: the vectors and strings first, then the ints, then the
  // bytes - one Line per screen row of the whole document, so the padding
  // between mixed-size fields was 24 bytes a row.
  struct Line {
    std::vector<Run> runs;
    std::vector<TCell> cells;   // kind == Table
    std::vector<int> bars;      // blockquote bar columns, outermost first
    std::vector<RGB> bar_rgbs;  // per-bar-column colours, parallel to bars;
                                // empty falls back to bars_custom/quote colour
    std::string code_text;      // wrapped code line (code blocks)
    std::string marker;         // dimmed prefix drawn before the text (heading "#")
    enum Kind { Text, Code, Rule, Table, Image } kind = Text;
    int row = 0;                // row offset inside the block
    int toggle_uid = -1;        // callout title: clicking the band folds/unfolds
    // fold-state arrow in a fixed gutter BEFORE the title (it never takes part
    // in the title's line wrapping, so a LaTeX title cannot orphan it)
    int arrow_col = -1;
    int band_x0 = 0, band_x1 = 0;  // band span, content columns inclusive
    int img = -1;               // kind == Image
    int img_rows = 1;
    // How many terminal rows this line occupies.  A text line that carries an
    // inline formula or picture taller than one row has to reserve the extra
    // rows, otherwise the bitmap is drawn over whatever the layout put below
    // it (a multi-line aligned block used to cover the next paragraph).
    int rows = 1;
    int code_index = -1;        // source line index for code blocks
    int x = 0;                  // extra column offset (blocks inside list items)
    int code_col = 0;           // byte offset of this segment inside the source line
    int marker_w = 0;
    // 2 = an enlarged heading line (RenderOptions::big_headings): run x and
    // widths count enlarged cells, and the line covers rows = 2 screen rows.
    int scale = 1;
    RGB bar_rgb{0, 0, 0};       // Luogu callouts colour their bar by severity
    RGB band_hover{0, 0, 0};    // ... and a brighter wash while the pointer is on it
    RGB arrow_rgb{0, 0, 0};
    RGB band_bg{0, 0, 0};       // ... in a tint of the callout colour
    bool bars_custom = false;   // bars use bar_rgb instead of the quote colour
    bool band = false;          // callout titles get a light background band
    bool arrow_open = false;
    uint8_t face = 0;           // proportional heading face (PropText::face)
  };
  struct BlockLayout {
    int block = 0;
    int row = 0;
    int rows = 1;
    int gen = 0;  // theme_gen_ the colours were laid out with (see recolour())
    std::vector<Line> lines;
  };
  struct ImageAsset {
    std::string source;
    int cols = 0, rows = 0;
    // cell maths: where the (possibly widened) bitmap box starts, in cells
    // from the cell content's first column
    int box_col = 0;
    int px_w = 0, px_h = 0;
    double baseline_px = 0;
    std::vector<uint8_t> rgba;
    std::vector<uint8_t> png;
    bool failed = false;
    bool pending = false;        // size estimated, not typeset yet
    bool is_display = false;
    int max_w = 0, max_h = 0;
    std::string err;
    double natural_w = 0, natural_h = 0;
  };

  Terminal* term_ = nullptr;
  MathRenderer* math_ = nullptr;
  MdDocument doc_;
  Theme theme_;
  MarkdownParser inline_parser_;   // callout titles carry inline markup / maths
  RGB band_tint(RGB c) const;      // callout colour mixed towards the background
  RGB draw_line_chrome(Screen& scr, int x0, int sy, const Line& line);
  RenderOptions opt_;
  std::string path_, base_dir_;
  int cols_ = 80, view_rows_ = 24, content_w_ = 78;
  int total_rows_ = 0, scroll_ = 0;
  // per-callout fold state, keyed by Block::uid; seeded from the {open} attr
  std::map<int, bool> box_open_;
  int hover_fold_ = -1;         // title band under the pointer (hover wash)
  bool lazy_metrics_ = true;
  bool offscreen_ = false;
  bool layout_dirty_ = false;
  std::vector<int> dirty_blocks_;  // blocks whose formulas were measured (refresh_layout)
  int drawing_block_ = -1;         // the block draw() is at (-1: unknown -> full relayout)
  std::vector<BlockLayout> layout_;
  std::vector<PlacedImage> images_;
  std::vector<BigText> big_texts_;
  std::vector<PropText> prop_texts_;
  std::shared_ptr<PropFonts> prop_;
  int prop_face_ = 0;               // the face build_lines measures with
  int clip_y0_ = 0, clip_y1_ = 0;   // the rows draw() was asked to fill
  mutable RemoteImageLoader loader_;   // remote pictures, fetched off-thread
  // Keeps the cell-formula bitmaps alive while the frame is being emitted:
  // PlacedImage holds raw pointers into them.
  std::vector<std::shared_ptr<ImageAsset>> cell_assets_;
  std::vector<std::shared_ptr<ImageAsset>> assets_;
  std::map<std::string, std::shared_ptr<ImageAsset>> asset_map_;

  int em_px() const;
  int cell_baseline_px() const;
  std::shared_ptr<ImageAsset> asset_for_math(const std::string& tex, bool display, int max_w_px,
                                             int max_h_px, bool allow_pending = true,
                                             bool force = false);
  void estimate_math_size(const std::string& tex, bool display, int& w, int& h);
  std::shared_ptr<ImageAsset> asset_for_image(const std::string& src, int max_w_px, int max_h_px,
                                              bool inline_mode);
  std::shared_ptr<ImageAsset> resolve_asset(const ImageAsset& a);
  std::shared_ptr<ImageAsset> make_canvas(Image& img, int cols, int rows, int target_w_px,
                                          int target_h_px, double baseline_px,
                                          int ink_y = -1000000);
  // The part of a bitmap that is visible when the viewport cuts it: rows
  // [clip_top, clip_top+vis_h) on a fresh grid-aligned canvas.  Cached, because
  // scrolling revisits the same cut over and over.
  std::shared_ptr<ImageAsset> sub_variant(const ImageAsset& a, int clip_top, int vis_h);
  std::map<std::tuple<const ImageAsset*, int, int>, std::shared_ptr<ImageAsset>> clip_cache_;
  int theme_gen_ = 0;

  void layout_blocks();
  // Appends blocks until `upto_block` blocks are laid out and the layout
  // reaches past row `upto_row`, or `budget_ms` ran out (<0: no limit).
  void extend_layout(size_t upto_block, int upto_row, double budget_ms);
  void ensure_rows(int row) { if (!layout_complete()) extend_layout(0, row, -1.0); }
  void update_total_rows();
  int next_row_ = 0;  // the row after the last laid-out block
  bool at_end_ = false;
  int layout_range(size_t first, size_t last, int row, std::vector<BlockLayout>& out);
  void release_assets(const BlockLayout& bl);
  void refresh_stale(int top, int h);
  // Lays a table out into bl, starting at column `indent` with `avail` columns
  // available.  Also used for tables nested in list items and quotes.
  void layout_table(const Block& b, int indent, int avail, BlockLayout& bl, int& row);
  void place_cell_math(Screen* scr, int cell_x, int cell_w, int yy, const TCell& tc, int cw,
                       int chh, int scroll_row, RGB bg);
  // Bitmap for a formula inside a table cell (see TCell::Piece).
  std::shared_ptr<ImageAsset> cell_math_asset(const TCell::Piece& pc, int cw, int chh,
                                              int max_cells, RGB bg);
  // Code blocks: the frame hugs the code instead of spanning the page, and long
  // lines are wrapped rather than cut off at the frame edge.
  int code_frame_width(const Block& b) const;
  // Columns the line-number gutter occupies inside a code frame (0 when off);
  // the wrap width and the drawing side must agree on it.
  int code_gutter_width(const Block& b) const;
  static void wrap_code_line(const std::string& line, int width,
                             std::vector<std::pair<std::string, int>>& out);
  int layout_paragraph(const std::vector<Span>& spans, int indent, int width, int row_start,
                       const Span& base, std::vector<Line>& out);
  // Lines for a list nested inside a list item or a quote: markers start at
  // `marker_x`, item text at marker_x + 2 + marker width.  Handles item blocks
  // of any type at any depth (before 0.3.27 only plain paragraphs survived).
  void nested_list_lines(const Block& lb, int marker_x, std::vector<Line>& out);
  // One block inside a nested list item; appends its lines to `out`.
  void nested_item_lines(const Block& sb, int text_x, std::vector<Line>& out);
  // Lines for one block inside a blockquote (recurses for nested quotes: the
  // nested block gets one more bar and two more columns of indent).
  void quote_lines(std::vector<Line>& out, const Block& qb, int indent, std::vector<int> bars,
                   std::vector<RGB> bar_cols = {});
  // Luogu remark-directive containers (callouts / align / epigraph / unknown):
  // laid out into the same BlockLayout as everything else, with coloured bars.
  void directive_layout(BlockLayout& bl, const Block& b, int& row, int indent,
                        const std::vector<int>& bars, const std::vector<RGB>& bar_cols,
                        bool custom, RGB bar_rgb);
  void directive_child_layout(BlockLayout& bl, const Block& sb, int& row, int indent,
                              const std::vector<int>& bars, const std::vector<RGB>& bar_cols,
                              bool custom, RGB bar_rgb);
  // Proportional runs (page renderer): any on the line, a run's advance in
  // 1/64 px, and placing a run at a pixel position (x/width follow).
  static bool prop_line(const Line& l);
  long run_u(const Run& r, int face) const;
  void set_run_px(Run& r, long u, long w) const;
  void build_lines(const std::vector<Span>& spans, int indent, int width, const Span& base,
                   std::vector<Line>& out);
  void draw_line(Screen& scr, int x0, int y0, int w, const Line& line, int sy);
  void draw_code_block(Screen& scr, int x0, int y0, int w, int h, const BlockLayout& bl);
  void draw_table(Screen& scr, int x0, int y0, int w, int h, const BlockLayout& bl);
  void draw_list_item(Screen& scr, int x0, int y0, int w, int h, const BlockLayout& bl);
};

}  // namespace mdt
