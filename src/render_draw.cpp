// render_draw.cpp : the drawing half of DocView (text grid + graphics overlays).
#include <algorithm>
#include <cmath>
#include <cstring>

#include "render.h"
#include "font.h"

namespace mdt {

int DocView::block_at_row(int row) const {
  if (layout_.empty()) return -1;
  int lo = 0, hi = (int)layout_.size() - 1;
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (layout_[(size_t)mid].row <= row) lo = mid;
    else hi = mid - 1;
  }
  return layout_[(size_t)lo].block;
}
int DocView::row_of_block(int block) {
  if (block < 0) return 0;
  if (!layout_complete()) extend_layout((size_t)block + 1, -1, -1.0);
  // one entry per block, in order
  if ((size_t)block < layout_.size() && layout_[(size_t)block].block == block)
    return layout_[(size_t)block].row;
  for (auto& bl : layout_) if (bl.block == block) return bl.row;
  return 0;
}
void DocView::scroll_to(int row) {
  at_end_ = false;
  ensure_rows(row + std::max(1, view_rows_));  // the clamp below needs the real end
  int maxr = std::max(0, total_rows_ - std::max(1, view_rows_));
  scroll_ = std::max(0, std::min(row, maxr));
}
void DocView::scroll_by(int dy) { scroll_to(scroll_ + dy); }
void DocView::scroll_page(int dir) { scroll_to(scroll_ + dir * std::max(1, view_rows_ - 2)); }
void DocView::scroll_home() { scroll_to(0); }
void DocView::scroll_end() {
  finish_layout();
  scroll_to(total_rows_);
  at_end_ = true;
}

namespace {
// prefix every line of `body` with `pre` (quotes and list continuations)
void append_indent_lines(std::string& out, const std::string& pre, const std::string& body) {
  size_t p = 0;
  while (p < body.size()) {
    size_t nl = body.find('\n', p);
    if (nl == std::string::npos) {
      out += pre + body.substr(p) + "\n";
      break;
    }
    out += pre + body.substr(p, nl - p) + "\n";
    p = nl + 1;
  }
}
void blocks_plain(const std::vector<Block>& v, std::string& out, const std::string& pre) {
  for (const Block& b : v) {
    switch (b.type) {
      case Block::Heading:
        out += pre + std::string((size_t)std::max(1, b.level), '#') + " " +
               spans_plain_text(b.spans) + "\n\n";
        break;
      case Block::Paragraph:
        out += pre + spans_plain_text(b.spans) + "\n\n";
        break;
      case Block::CodeBlock:
        out += pre + "```" + b.lang + "\n";
        append_indent_lines(out, pre, b.code);
        out += pre + "```\n\n";
        break;
      case Block::MathBlock:
        out += pre + "$$\n";
        append_indent_lines(out, pre, b.code);
        out += pre + "$$\n\n";
        break;
      case Block::Hr:
        out += pre + "---\n\n";
        break;
      case Block::Quote: {
        std::string inner;
        for (const auto& nest : b.items) blocks_plain(nest, inner, "");
        append_indent_lines(out, pre + "> ", inner);
        out += "\n";
        break;
      }
      case Block::List: {
        int n = b.start_num;
        for (size_t i = 0; i < b.items.size(); i++) {
          std::string marker = b.ordered ? std::to_string(n++) + ". " : "- ";
          if (i < b.item_is_task.size() && b.item_is_task[i])
            marker = std::string("- [") +
                     (i < b.item_checked.size() && b.item_checked[i] ? "x" : " ") + "] ";
          std::string inner;
          blocks_plain(b.items[i], inner, "");
          size_t nl = inner.find('\n');
          std::string first = inner.substr(0, nl);
          std::string rest = nl == std::string::npos ? "" : inner.substr(nl + 1);
          out += pre + marker + first + "\n";
          if (!rest.empty())
            append_indent_lines(out, pre + std::string(marker.size(), ' '), rest);
          out += "\n";
        }
        break;
      }
      case Block::Table: {
        for (const auto& r : b.rows) {
          std::string line;
          for (const auto& c : r) {
            if (!line.empty()) line += " | ";
            line += spans_plain_text(c.spans);
          }
          out += pre + line + "\n";
        }
        out += "\n";
        break;
      }
      case Block::Image:
        out += pre + (b.x().img_alt.empty() ? b.x().img_src : b.x().img_alt) + "\n\n";
        break;
      case Block::Directive:
        if (!b.dir_leaf) {  // folded or not: the export carries everything
          if (!b.x().dir_label.empty()) out += pre + b.x().dir_label + "\n\n";
          for (const auto& nest : b.items) blocks_plain(nest, out, pre);
        }
        break;
      default:
        break;
    }
  }
}
}  // namespace

// The whole document as readable text (the "e" clipboard export): quotes keep
// their "> ", lists their markers, tables their pipes - nothing is dropped.
std::string DocView::plain_text() const {
  std::string out;
  blocks_plain(doc_.blocks, out, "");
  return out;
}

// ------------------------------------------------------------- drawing ------
// The wash behind a callout title plus the blockquote/callout bars, painted
// before any run so text and formulas sit on top of them.  Returns the line
// background runs should use.
bool DocView::link_at(int mx, int my, std::string& url) const {
  for (const auto& bl : layout_) {
    int base = bl.row - scroll_;
    if (my < base || my >= base + bl.rows) continue;
    for (const auto& line : bl.lines) {
      if (base + line.row != my) continue;
      for (const auto& r : line.runs) {
        if (r.style.is_link && !r.style.link().empty() && mx >= r.x && mx < r.x + r.width) {
          url = r.style.link();
          return true;
        }
      }
    }
  }
  return false;
}

bool DocView::open_fold_path(const std::vector<int>& uids) {
  bool changed = false;
  for (int uid : uids) {
    auto it = box_open_.find(uid);
    if (it != box_open_.end() && !it->second) {
      it->second = true;
      changed = true;
    }
  }
  if (changed) relayout();
  return changed;
}

int DocView::fold_title_at(int mx, int my) const {
  for (const auto& bl : layout_) {
    int base = bl.row - scroll_;
    if (my < base || my >= base + bl.rows) continue;
    for (const auto& line : bl.lines) {
      if (line.toggle_uid < 0) continue;
      if (my < base + line.row || my >= base + line.row + std::max(1, line.rows)) continue;
      int lo = line.arrow_col >= 0 ? std::min(line.band_x0, line.arrow_col) : line.band_x0;
      if (mx < lo || mx > line.band_x1) continue;
      return line.toggle_uid;
    }
  }
  return -1;
}

bool DocView::toggle_box_at(int mx, int my) {
  for (const auto& bl : layout_) {
    int base = bl.row - scroll_;
    if (my < base || my >= base + bl.rows) continue;
    for (const auto& line : bl.lines) {
      if (line.toggle_uid < 0) continue;
      if (my < base + line.row || my >= base + line.row + std::max(1, line.rows)) continue;
      int lo = line.arrow_col >= 0 ? std::min(line.band_x0, line.arrow_col) : line.band_x0;
      if (mx < lo || mx > line.band_x1) continue;
      auto it = box_open_.find(line.toggle_uid);
      if (it == box_open_.end()) continue;
      it->second = !it->second;
      // only this block changes; the ones behind it move (and the scroll
      // offset is clamped) - a full relayout of a big document took ~1 s
      dirty_blocks_.push_back(bl.block);
      refresh_layout();
      return true;
    }
  }
  return false;
}

RGB DocView::draw_line_chrome(Screen& scr, int x0, int sy, const Line& line) {
  RGB lbg = theme_.bg;
  int lrows = std::max(1, line.rows);
  if (line.band) {
    lbg = line.band_bg;
    if (line.toggle_uid >= 0 && line.toggle_uid == hover_fold_)
      lbg = line.band_hover;  // the pointer is on a clickable title
    int bx0 = x0 + line.band_x0;
    int bx1 = std::min(x0 + line.band_x1, x0 + cols_ - 1);
    // a title carrying a tall formula reserves several rows: the wash
    // has to cover all of them, not just the first
    if (bx1 >= bx0) scr.fill_rect(bx0, sy, bx1 - bx0 + 1, lrows, lbg);
  }
  for (int rr = 0; rr < lrows; rr++) {
    if (sy + rr >= scr.height()) break;
    for (size_t bi = 0; bi < line.bars.size(); bi++) {
      int bcol = line.bars[bi];
      if (bcol < 0) continue;
      RGB bc = bi < line.bar_rgbs.size()
                   ? line.bar_rgbs[bi]
                   : (line.bars_custom ? line.bar_rgb : theme_.quote_bar);
      // a bar left of the wash (a parent level's bar on a nested title
      // row) keeps the plain background, so the child tint cannot bleed
      // into the parent box
      RGB bbg = line.band && bcol >= line.band_x0 ? lbg : theme_.bg;
      scr.put(x0 + bcol, sy + rr, 0x2502, bc, bbg);
    }
  }
  if (line.arrow_col >= 0 && sy < scr.height())
    scr.put(x0 + line.arrow_col, sy, line.arrow_open ? 0x25be : 0x25b8, line.arrow_rgb,
            line.band && line.arrow_col >= line.band_x0 ? lbg : theme_.bg, A_BOLD);
  return lbg;
}

void DocView::draw_line(Screen& scr, int x0, int y0, int w, const Line& line, int sy) {
  (void)w;
  switch (line.kind) {
    case Line::Rule: {
      RGB c = theme_.rule;
      scr.hline(x0, sy, cols_ - x0, 0x2500, c, theme_.bg, A_DIM);
      break;
    }
    case Line::Table: {
      // handled in draw_table
      break;
    }
    case Line::Image: {
      // a display formula (callout titles may carry one) is placed as a
      // graphic, but its line still owes the title wash and the callout bars
      draw_line_chrome(scr, x0, sy, line);
      break;
    }
    case Line::Code:
    case Line::Text:
    default: {
      if (line.scale > 1) {
        // An enlarged heading: the grid keeps only the background, and the
        // glyphs go to the page renderer, which draws them at scale x size.
        BigText bt;
        bt.x = x0 + 1;
        bt.y = sy;
        bt.scale = line.scale;
        bt.bg = theme_.bg;
        bt.clip_y0 = clip_y0_;
        bt.clip_y1 = clip_y1_;
        if (!line.marker.empty()) {
          BigText::Piece pc;
          pc.text = line.marker;
          pc.fg = theme_.muted;
          pc.attr = A_DIM;
          bt.pieces.push_back(pc);
        }
        for (const Run& r : line.runs) {
          if (r.img >= 0) continue;
          BigText::Piece pc;
          pc.text = r.text;
          pc.fg = r.style.has_color ? r.style.color : theme_.fg;
          if (r.style.bold) pc.attr |= A_BOLD;
          if (r.style.underline) pc.attr |= A_UNDER;
          if (r.style.strike) pc.attr |= A_STRIKE;
          if (r.style.dim) pc.attr |= A_DIM;
          pc.col = r.x;
          bt.pieces.push_back(pc);
        }
        big_texts_.push_back(bt);
        break;
      }
      RGB lbg = draw_line_chrome(scr, x0, sy, line);
      bool prop = false;
      for (const Run& r : line.runs)
        if (r.px >= 0) { prop = true; break; }
      if (prop) {
        // Proportional text (page renderer): the grid keeps the background
        // and whatever is still cell-based (list markers, labels); the
        // glyphs go to PageRaster at their pixel positions.
        long cell_u = (long)std::max(1, cell_w()) * 64;
        PropText pt;
        pt.x0_px = x0 * std::max(1, cell_w());
        pt.y = sy;
        pt.face = line.face;
        pt.rows = line.face ? 2 : 1;
        pt.clip_y0 = clip_y0_;
        pt.clip_y1 = clip_y1_;
        if (!line.marker.empty()) {
          PropText::Piece pc;
          pc.text = line.marker;
          pc.fg = theme_.muted;
          pc.style = PropFont::Bold;
          pc.attr = A_DIM;
          pc.px_u = cell_u;
          pt.pieces.push_back(std::move(pc));
        }
        for (const Run& r : line.runs) {
          if (r.img >= 0) continue;
          RGB fg = r.style.has_color ? r.style.color : theme_.fg;
          bool code = r.style.kind == Span::Code;
          if (code && !r.style.has_color) fg = theme_.code_fg;
          uint8_t attr = 0;
          if (r.style.underline) attr |= A_UNDER;
          if (r.style.strike) attr |= A_STRIKE;
          if (r.style.dim) attr |= A_DIM;
          if (r.px < 0) {   // a cell run on a proportional line
            if (r.style.bold) attr |= A_BOLD;
            if (r.style.italic) attr |= A_ITALIC;
            scr.put_str(x0 + r.x, sy, r.text, fg, lbg, attr);
            continue;
          }
          PropText::Piece pc;
          pc.text = r.text;
          pc.fg = fg;
          pc.attr = attr;
          pc.px_u = r.px;
          if (code) {
            pc.has_wash = true;
            pc.wash = theme_.flat_bg
                          ? RGB{(uint8_t)((lbg.r * 90 + theme_.code_fg.r * 10) / 100),
                                (uint8_t)((lbg.g * 90 + theme_.code_fg.g * 10) / 100),
                                (uint8_t)((lbg.b * 90 + theme_.code_fg.b * 10) / 100)}
                          : theme_.code_bg;
            pc.mono = line.face == 0;
          } else {
            pc.style = (r.style.bold ? PropFont::Bold : 0) | (r.style.italic ? PropFont::Italic : 0);
          }
          pt.pieces.push_back(std::move(pc));
        }
        prop_texts_.push_back(std::move(pt));
        break;
      }
      if (!line.marker.empty())  // dimmed "#" before a heading
        scr.put_str(x0 + 1, sy, line.marker, theme_.muted, lbg, A_DIM);
      for (const Run& r : line.runs) {
        if (r.img >= 0) continue;  // graphics are placed separately
        RGB fg = r.style.has_color ? r.style.color : theme_.fg;
        RGB bg = lbg;
        if (r.style.kind == Span::Code)
          bg = theme_.flat_bg
                   ? RGB{(uint8_t)((lbg.r * 90 + theme_.code_fg.r * 10) / 100),
                         (uint8_t)((lbg.g * 90 + theme_.code_fg.g * 10) / 100),
                         (uint8_t)((lbg.b * 90 + theme_.code_fg.b * 10) / 100)}
                   : theme_.code_bg;
        if (r.style.kind == Span::Code && !r.style.has_color) fg = theme_.code_fg;
        uint8_t attr = 0;
        if (r.style.bold) attr |= A_BOLD;
        if (r.style.italic) attr |= A_ITALIC;
        if (r.style.underline) attr |= A_UNDER;
        if (r.style.strike) attr |= A_STRIKE;
        if (r.style.dim) attr |= A_DIM;
        int x = x0 + r.x;
        if (r.style.kind == Span::Code) {
          for (int k = 0; k < r.width && x + k < x0 + cols_; k++)
            if (x + k >= x0) scr.put(x + k, sy, ' ', fg, bg);
        }
        scr.put_str(x, sy, r.text, fg, bg, attr);
      }
      break;
    }
  }
}

void DocView::draw_code_block(Screen& scr, int x0, int y0, int w, int h, const BlockLayout& bl) {
  const Block& b = doc_.blocks[(size_t)bl.block];
  int top = y0 + bl.row;
  int rows = bl.rows - opt_.paragraph_gap;
  if (rows < 2) return;
  int frame_x = x0;
  int frame_w = std::min(std::max(1, cols_ - frame_x), code_frame_width(b));
  RGB bg = theme_.flat_bg ? theme_.bg : theme_.code_bg;
  RGB frame = theme_.code_frame;
  // background
  for (int yy = top; yy < top + rows; yy++)
    for (int xx = frame_x; xx < frame_x + frame_w; xx++) scr.put(xx, yy, ' ', theme_.code_fg, bg);
  // frame
  scr.box_rounded(frame_x, top, frame_w, rows, frame, bg);
  // language label in the top border
  if (!b.lang.empty()) {
    std::string label = " " + b.lang + " ";
    if ((int)label.size() + 6 < frame_w) scr.put_str(frame_x + 3, top, label, theme_.muted, bg);
  }
  CodeHighlight hl = theme_.syntax ? highlight_code(b.code, b.lang, theme_) : CodeHighlight();
  int text_x = frame_x + 2;
  // Luogu's editor shows the line-number plugin by default, so Luogu documents
  // get gutters without asking; everybody else opts in with --line-numbers.
  // The layout subtracts the same width from the wrap width
  // (code_gutter_width) - the two must not drift apart.
  int line_no_w = code_gutter_width(b);
  for (const Line& l : bl.lines) {
    if (l.kind != Line::Code || l.code_index < 0) continue;  // borders have index -1/-2
    int yy = top + l.row;
    if (yy >= top + rows - 1) break;
    // Luogu "```cpp lines=5-6,11": the listed source lines get a warm tint
    RGB lbg = bg;
    if (!b.x().hl_ranges.empty()) {
      int n1 = l.code_index + 1;
      for (const auto& rg : b.x().hl_ranges)
        if (n1 >= rg.first && n1 <= rg.second) {
          lbg = RGB{(uint8_t)std::min(255, bg.r + 26), (uint8_t)std::min(255, bg.g + 21),
                    (uint8_t)std::min(255, bg.b + 8)};
          break;
        }
    }
    if (lbg.r != bg.r || lbg.g != bg.g || lbg.b != bg.b)
      for (int xx = frame_x + 1; xx < frame_x + frame_w - 1; xx++)
        scr.put(xx, yy, ' ', theme_.code_fg, lbg);
    if (line_no_w > 0 && l.code_col == 0) {
      std::string num = fmt("%*d ", line_no_w - 1, l.code_index + 1);
      scr.put_str(text_x, yy, num, theme_.muted, lbg, A_DIM);
    }
    const std::string& text = l.code_text;
    int x = text_x + line_no_w;
    size_t i = 0;
    while (i < text.size()) {
      size_t save = i;
      uint32_t cp = utf8_next(text, i);
      int cwid = cp_width(cp);
      if (cwid == 0) continue;
      RGB fg = theme_.code_fg;
      size_t src_off = (size_t)l.code_col + save;  // offset inside the source line
      if (hl.any && (size_t)l.code_index < hl.colors.size() && src_off < hl.colors[(size_t)l.code_index].size()) {
        RGB c = hl.colors[(size_t)l.code_index][src_off];
        if (c.r || c.g || c.b) fg = c;
      }
      if (x + cwid <= frame_x + frame_w - 1) scr.put(x, yy, cp, fg, lbg);
      x += cwid;
    }
  }
}

void DocView::draw_table(Screen& scr, int x0, int y0, int w, int h, const BlockLayout& bl) {
  (void)w; (void)h;
  const Block& b = doc_.blocks[(size_t)bl.block];
  // Luogu cute-table styles: "three" = booktabs (heavy top/bottom, thin header
  // rule, no verticals), "tuack" = booktabs plus thin verticals and, with
  // tuack=N, a heavy vertical rule after column N (1-based).
  const bool three = b.x().table_style == "three";
  const bool tuack = b.x().table_style == "tuack";
  const int heavy = tuack ? b.table_style_arg : 0;
  auto border_run = [&](int x, int yy, int n, uint32_t cp) {
    for (int k = 0; k < n; k++) scr.put(x + k, yy, cp, theme_.table_border, theme_.bg);
  };
  // merge marker of column c in the source row a border line touches:
  // which 0 = first row (top border), 1 = last row (bottom border),
  // 2 = first body row (the rule under the header)
  auto row_merge = [&](int which, int c) -> int {
    if (b.rows.empty() || c < 0) return 0;
    size_t r = 0;
    if (which == 1) r = b.rows.size() - 1;
    else if (which == 2) {
      while (r < b.rows.size() && !b.rows[r].empty() && b.rows[r][0].header) r++;
    }
    if (r >= b.rows.size() || c >= (int)b.rows[r].size()) return 0;
    return b.rows[r][(size_t)c].merge;
  };
  for (const Line& l : bl.lines) {
    if (l.kind != Line::Table || l.cells.empty()) continue;
    int yy = y0 + bl.row + l.row;
    // Quote bars and callout bands belong to the line, not to the table: a
    // table inside a blockquote keeps the bars like every other line (before
    // 0.3.27 Table lines skipped draw_line_chrome and the quote bar was
    // simply missing along the table).
    draw_line_chrome(scr, x0, yy, l);
    int lx = x0 + l.x;  // nested tables start further right
    int span = 1 + l.cells.back().x + l.cells.back().width + 1;  // border columns

    if (l.code_index == 4) {  // separator between two body rows
      int ri = l.img;
      if (ri < 0 || ri + 1 >= (int)b.rows.size()) continue;
      auto hor_open = [&](int r, int c) {  // vertical separator removed here
        while (r >= 0) {                   // "^|^" inherits from the row above
          const auto& rr = b.rows[(size_t)r];
          if (c + 1 >= (int)rr.size()) return false;
          if (rr[(size_t)c + 1].merge == 2 || rr[(size_t)c].merge == 3) return true;
          if (rr[(size_t)c + 1].merge == 1 && rr[(size_t)c].merge == 1) { r--; continue; }
          return false;
        }
        return false;
      };
      auto seg_open = [&](int c) {  // merged cell continues across the rule
        const auto& nr = b.rows[(size_t)ri + 1];
        if (c >= (int)nr.size()) return false;
        if (nr[(size_t)c].merge == 1) return true;
        int a = c;  // a "<" cell rides on its group's anchor column
        while (a > 0 && nr[(size_t)a].merge == 2) a--;
        return nr[(size_t)a].merge == 1;
      };
      auto junc = [&](bool up, bool down, bool left, bool right) -> uint32_t {
        if (up && down) return right ? (left ? 0x253Cu : 0x251Cu) : (left ? 0x2524u : 0x2502u);
        if (!up && !down)
          return right ? (left ? 0x2500u : 0x2576u) : (left ? 0x2574u : (uint32_t)' ');
        if (up) return right ? (left ? 0x2534u : 0x2514u) : (left ? 0x2518u : 0x2575u);
        return right ? (left ? 0x252Cu : 0x250Cu) : (left ? 0x2510u : 0x2577u);
      };
      if (!three) {  // three-line booktabs keeps the separator empty
        scr.put(lx, yy, seg_open(0) ? 0x2502 : 0x251C, theme_.table_border, theme_.bg);
        for (size_t ci = 0; ci < l.cells.size(); ci++) {
          const TCell& tc = l.cells[ci];
          for (int k = 0; k < tc.width; k++)
            scr.put(lx + 1 + tc.x + k, yy,
                    seg_open((int)ci) ? (uint32_t)' ' : (uint32_t)0x2500,
                    theme_.table_border, theme_.bg);
          uint32_t jch;
          if (tuack && heavy > 0 && (int)ci + 1 == heavy)
            jch = (!seg_open((int)ci) && !seg_open((int)ci + 1)) ? 0x253Fu : 0x2503u;
          else
            jch = junc(!hor_open(ri, (int)ci), !hor_open(ri + 1, (int)ci),
                       !seg_open((int)ci), !seg_open((int)ci + 1));
          scr.put(lx + 1 + tc.x + tc.width, yy, jch, theme_.table_border, theme_.bg);
        }
        scr.put(lx + 1 + l.cells.back().x + l.cells.back().width, yy,
                seg_open((int)l.cells.size() - 1) ? 0x2502 : 0x2524, theme_.table_border,
                theme_.bg);
      }
      // centred content of an even merged span rides this separator line
      for (size_t ci = 0; ci < l.cells.size(); ci++) {
        const TCell& tc = l.cells[ci];
        if (tc.text.empty()) continue;
        int gw = tc.width;
        bool open_before =
            ci > 0 && (tc.merge == 2 || l.cells[ci - 1].merge == 3 || l.cells[ci - 1].hinherit);
        if (!open_before) {
          size_t cj = ci + 1;
          while (cj < l.cells.size() &&
                 (l.cells[cj].merge == 2 || l.cells[cj - 1].merge == 3 ||
                  l.cells[cj - 1].hinherit)) {
            gw = l.cells[cj].x + l.cells[cj].width - tc.x;
            cj++;
          }
        }
        int tw = str_width(tc.text);
        int pad = gw - tw;
        int off = std::max(0, pad / 2);
        if (pad < 0) off = 0;
        int x = lx + 1 + tc.x;
        RGB fg = tc.header ? theme_.table_header_fg : theme_.fg;
        scr.put_str(x + off, yy, tc.text, fg, theme_.bg, tc.header ? A_BOLD : 0);
        if (!tc.pieces.empty())
          place_cell_math(&scr, x + off, gw, yy, tc, std::max(1, cell_w()),
                          std::max(1, cell_h()), 0, theme_.bg);
      }
      continue;
    }
    if (l.code_index == 0 || l.code_index == 2 || l.code_index == 3) {  // border / header rule
      if (three || tuack) {
        uint32_t cp = l.code_index == 3 ? 0x2500 : 0x2501;  // ─ under the header, ━ top/bottom
        border_run(lx, yy, span, cp);
        continue;
      }
      int which = l.code_index == 0 ? 0 : l.code_index == 2 ? 1 : 2;
      uint32_t l_c, m_c, r_c;
      if (l.code_index == 0)      { l_c = 0x250C; m_c = 0x252C; r_c = 0x2510; }
      else if (l.code_index == 2) { l_c = 0x2514; m_c = 0x2534; r_c = 0x2518; }
      else                        { l_c = 0x251C; m_c = 0x253C; r_c = 0x2524; }
      scr.put(lx, yy, l_c, theme_.table_border, theme_.bg);
      for (size_t ci = 0; ci < l.cells.size(); ci++) {
        const TCell& tc = l.cells[ci];
        // a "^" cell in the row below continues through the header rule
        bool through = which == 2 && row_merge(2, (int)ci) == 1;
        border_run(lx + 1 + tc.x, yy, tc.width, through ? (uint32_t)' ' : (uint32_t)0x2500);
        // "<"/">" merges remove the junction between two columns
        bool open = row_merge(which, (int)ci + 1) == 2 || row_merge(which, (int)ci) == 3;
        scr.put(lx + 1 + tc.x + tc.width, yy, open ? 0x2500 : m_c, theme_.table_border,
                theme_.bg);
      }
      scr.put(lx + 1 + l.cells.back().x + l.cells.back().width, yy, r_c, theme_.table_border,
              theme_.bg);
      continue;
    }

    // content row: pass 1 paints separators and backgrounds, pass 2 the text
    // and formulas - a merged cell's centred content spans the member columns
    // and must not be overwritten by their background fill
    for (size_t ci = 0; ci < l.cells.size(); ci++) {
      const TCell& tc = l.cells[ci];
      int x = lx + 1 + tc.x;
      RGB border = theme_.table_border;
      RGB fg = tc.header ? theme_.table_header_fg : theme_.fg;
      RGB bg = (tc.header && !theme_.flat_bg) ? theme_.table_header_bg : theme_.bg;
      (void)fg;
      bool open_left = tc.merge == 2 ||
                       (ci > 0 && (l.cells[ci - 1].merge == 3 || l.cells[ci - 1].hinherit));
      uint32_t sep = three ? (uint32_t)' '
                   : (tuack && heavy > 0 && (int)ci == heavy) ? 0x2503
                                                              : 0x2502;
      scr.put(x - 1, yy, open_left ? (uint32_t)' ' : sep, border, theme_.bg);
      for (int k = 0; k < tc.width; k++) scr.put(x + k, yy, ' ', fg, bg);
    }
    for (size_t ci = 0; ci < l.cells.size(); ci++) {
      const TCell& tc = l.cells[ci];
      int x = lx + 1 + tc.x;
      RGB fg = tc.header ? theme_.table_header_fg : theme_.fg;
      RGB bg = (tc.header && !theme_.flat_bg) ? theme_.table_header_bg : theme_.bg;
      // horizontal merge group ("<"/">"): the content sits in the middle of
      // the whole merged rectangle, not of the origin column alone
      int gw = tc.width;
      bool open_before =
          ci > 0 && (tc.merge == 2 || l.cells[ci - 1].merge == 3 || l.cells[ci - 1].hinherit);
      if (!open_before) {
        size_t cj = ci + 1;
        while (cj < l.cells.size() &&
               (l.cells[cj].merge == 2 || l.cells[cj - 1].merge == 3 ||
                l.cells[cj - 1].hinherit)) {
          gw = l.cells[cj].x + l.cells[cj].width - tc.x;
          cj++;
        }
      }
      int tw = str_width(tc.text);
      int pad = gw - tw;
      int off;
      if (gw > tc.width) off = std::max(0, pad / 2);
      else off = tc.align == Align::Right ? pad : (tc.align == Align::Center ? pad / 2 : 0);
      if (pad < 0) off = 0;
      scr.put_str(x + off, yy, tc.text, fg, bg, tc.header ? A_BOLD : 0);
      // formulas in this cell are drawn as bitmaps over their transcription
      if (!tc.pieces.empty())
        place_cell_math(&scr, x + off, gw, yy, tc, std::max(1, cell_w()),
                        std::max(1, cell_h()), 0, bg);
    }
    // right edge of the box
    int rx = lx + 1 + l.cells.back().x + l.cells.back().width;
    bool open_right = l.cells.back().merge == 3;
    uint32_t sep = three ? (uint32_t)' '
                 : (tuack && heavy > 0 && (int)l.cells.size() == heavy) ? 0x2503
                                                                        : 0x2502;
    scr.put(rx, yy, open_right ? (uint32_t)' ' : sep, theme_.table_border, theme_.bg);
  }
}

// Turns an estimated (pending) maths asset into the real one on first sight.
// Returns the asset to draw and records whether the layout needs refreshing.
std::shared_ptr<DocView::ImageAsset> DocView::resolve_asset(const ImageAsset& a) {
  if (!a.pending || !math_) return nullptr;
  auto real = asset_for_math(a.source, a.is_display, a.max_w, a.max_h, false, true);
  if (!real || real->failed) return nullptr;
  if (real->cols != a.cols || real->rows != a.rows ||
      std::abs(real->baseline_px - a.baseline_px) > 1.0) {
    layout_dirty_ = true;
    dirty_blocks_.push_back(drawing_block_);
  }
  return real;
}

void DocView::draw(Screen& scr, int x0, int y0, int w, int h, int scroll_row) {
  ensure_rows(scroll_row + h);   // progressive layout: what this frame shows
  refresh_stale(scroll_row, h);  // blocks still in the previous theme's colours
  if (getenv("MDT_DEBUG_LAYOUT")) {
    for (auto& bl : layout_) {
      int imgs = 0;
      for (auto& l : bl.lines) { for (auto& r : l.runs) if (r.img >= 0) imgs++; }
      fprintf(stderr, "block %d row=%d rows=%d lines=%zu runs_with_img=%d type=%d\n",
              bl.block, bl.row, bl.rows, bl.lines.size(), imgs, (int)doc_.blocks[bl.block].type);
      if (getenv("MDT_DEBUG_LINES"))
        for (size_t k = 0; k < bl.lines.size(); k++) {
          const Line& dl = bl.lines[k];
          std::string dt;
          for (auto& dr : dl.runs) dt += "[" + std::to_string(dr.x) + ":" + dr.text + "]";
          fprintf(stderr, "  line %zu kind=%d row=%d bar=%d x=%d cells=%zu %s\n", k, (int)dl.kind,
                  dl.row, (dl.bars.empty() ? -1 : dl.bars[0]), dl.x, dl.cells.size(), dt.c_str());
        }
    }
    for (size_t i = 0; i < assets_.size(); i++)
      fprintf(stderr, "asset %zu %s %dx%d px cols=%d rows=%d baseline=%.1f\n", i,
              assets_[i]->source.substr(0, 24).c_str(), assets_[i]->px_w, assets_[i]->px_h,
              assets_[i]->cols, assets_[i]->rows, assets_[i]->baseline_px);
  }
  images_.clear();
  big_texts_.clear();
  prop_texts_.clear();
  clip_y0_ = y0;
  clip_y1_ = y0 + h;
  cell_assets_.clear();  // rebuilt with the frame (see place_cell_math)
  scr.fill_rect(x0, y0, w, h, theme_.bg);
  int chh = std::max(1, cell_h());
  int chw = std::max(1, cell_w());
  // Start at the first block on screen instead of walking 200,000 of them.
  int first_bi = std::max(0, block_at_row(scroll_row));
  if ((size_t)first_bi >= layout_.size() || layout_[(size_t)first_bi].block != first_bi) first_bi = 0;
  // an empty block keeps one row without moving the next one down: both
  // start on the same row, and the earlier one still counts as on screen
  while (first_bi > 0 && layout_[(size_t)first_bi - 1].row + layout_[(size_t)first_bi - 1].rows > scroll_row)
    first_bi--;
  for (size_t li = (size_t)first_bi; li < layout_.size(); li++) {
    const BlockLayout& bl = layout_[li];
    if (bl.row + bl.rows <= scroll_row) continue;
    if (bl.row >= scroll_row + h) break;
    const Block& b = doc_.blocks[(size_t)bl.block];
    drawing_block_ = bl.block;  // resolve_asset() notes which block needs a new layout

    // Tables can also be nested inside list items and quotes, so the decision
    // follows the lines, not the block type.  A block may hold both table lines
    // and ordinary ones (a list item with a table in it), hence no `continue`.
    for (const Line& l : bl.lines)
      if (l.kind == Line::Table) { draw_table(scr, x0, y0 - scroll_row, w, h, bl); break; }
    if (b.type == Block::CodeBlock) {
      draw_code_block(scr, x0, y0 - scroll_row, w, h, bl);
      continue;
    }
    for (const Line& l : bl.lines) {
      int row = bl.row + l.row;
      // A line may span several rows (a picture, a multi-row formula): cull it
      // only once its LAST row is above the viewport, otherwise scrolling the
      // top of a picture out of view made the whole picture disappear.
      int span = std::max(1, l.rows);
      if (row + span <= scroll_row) continue;
      if (row >= scroll_row + h) break;
      int sy = y0 + row - scroll_row;
      draw_line(scr, x0, sy, w, l, sy);
      // graphics for this line
      if (l.kind == Line::Image && l.img >= 0) {
        // No `row < scroll_row` skip here: a picture whose top rows scrolled
        // off is still (partially) visible and gets clipped below.
        auto a = assets_[(size_t)l.img];
        if (a->pending) {
          auto real = resolve_asset(*a);
          if (!real) continue;
          assets_[(size_t)l.img] = real;
          a = real;
        }
        if (getenv("MDT_DEBUG_SVG"))
          fprintf(stderr, "[mdt] line image row=%d sy=%d px=%dx%d cols=%d rows=%d pending=%d src=%.50s\n",
                  row, sy, a->px_w, a->px_h, a->cols, a->rows, a->pending ? 1 : 0,
                  a->source.c_str());
        // A block image may hang over either edge of the viewport.  The
        // visible part is sent as its own (cached, grid-aligned) bitmap, so
        // the picture is cut by the window edge instead of disappearing or
        // being pinned to the top row.
        int clip = 0, vis = a->px_h;
        int sy2 = sy;
        if (sy < 0) {
          clip = -sy * chh;
          if (clip >= a->px_h) continue;      // wholly above the top
          vis -= clip;
          sy2 = 0;
        }
        int vis_rows = std::min(a->rows, h - sy2);
        if (vis_rows <= 0) continue;          // wholly below the fold
        if (vis_rows * chh < vis) vis = vis_rows * chh;
        // Kitty can crop at placement time (source rectangle), so the full
        // bitmap is transmitted ONCE and edge cuts cost nothing; every other
        // protocol still gets a cached sub-bitmap per cut.
        bool kitty_src = term_ && term_->caps.gfx == GfxProto::Kitty && (clip || vis != a->px_h);
        if ((clip || vis != a->px_h) && !kitty_src) a = sub_variant(*a, clip, vis);
        PlacedImage im;
        im.x = x0 + opt_.content_margin + std::max(0, (content_w_ - a->cols) / 2);
        im.y = sy2;
        im.cols = 0;  // native pixels
        im.rows = 0;
        im.px_w = a->px_w;
        im.px_h = a->px_h;
        im.png = &a->png;
        im.rgba = &a->rgba;
        if (kitty_src) { im.src_x = 0; im.src_y = clip; im.src_w = a->px_w; im.src_h = vis; }
        if (term_ && term_->caps.gfx == GfxProto::Sixel) {
          im.cols = a->cols;
          im.rows = a->rows;
        }
        if (l.band) { im.comp_bg = l.band_bg; im.has_comp_bg = true; }
        images_.push_back(im);
      }
      if (l.kind == Line::Text) {
        // Inline graphics start at the top of the line's reserved rows: the
        // bitmap canvas is baked so that its own ink sits where the text
        // baseline wants it (round-11 bake), and the layout reserves as many
        // rows as the bitmap spans (Line::rows), so nothing is drawn over.
        for (const Run& r : l.runs) {
          if (r.img < 0 || r.img >= (int)assets_.size()) continue;
          auto a = assets_[(size_t)r.img];
          if (a->pending) {
            auto real = resolve_asset(*a);
            if (!real) continue;
            assets_[(size_t)r.img] = real;
            a = real;
          }
          // The canvas top IS the placement boundary: one row for ordinary
          // inline formulas, as many rows as the bitmap spans for tall ones
          // (aligned blocks, matrices, inline pictures), which the layout
          // reserved for this line.
          int grow = row;
          int sub = 0;
          int screen_y = y0 + grow - scroll_row;  // top cell of the image
          // Whether the bitmap is visible is decided in PIXELS: a one-cell
          // image whose anchor is the row above the viewport is still almost
          // completely on screen (the old cell-based test threw it away and
          // drew a placeholder box instead).
          if (getenv("MDT_DEBUG_SVG"))
            fprintf(stderr, "[mdt] place img row=%d x=%d y0=%d grow=%d sub=%d rows=%d px=%dx%d\n",
                    row, x0 + r.x, y0, grow, sub, a->rows, a->px_w, a->px_h);
          int top_px_screen = screen_y * chh + sub;
          if (top_px_screen >= h * chh) continue;                    // below the fold
          if (top_px_screen + a->px_h <= 0) {                        // above the top
            scr.put_str(x0 + r.x, sy, "\u25a1", theme_.muted, theme_.bg);
            continue;
          }
          bool kitty_src = term_ && term_->caps.gfx == GfxProto::Kitty;
          int src_y = 0, src_h = a->px_h;
          if (top_px_screen < 0) {
            // cut off what the viewport top hides and show the rest
            int clip = -top_px_screen;
            if (kitty_src) { src_y = clip; src_h -= clip; }
            else a = sub_variant(*a, clip, a->px_h - clip);
            screen_y = 0;
            sub = 0;
          }
          int avail_rows = kitty_src ? (src_h + chh - 1) / chh : a->rows;
          int vis_rows = std::min(avail_rows, h - screen_y);            // cut at the bottom
          if (vis_rows <= 0) continue;
          if (kitty_src) {
            if (vis_rows * chh < src_h) src_h = vis_rows * chh;
          } else if (vis_rows * chh < a->px_h) {
            a = sub_variant(*a, 0, vis_rows * chh);
          }
          PlacedImage im;
          im.x = x0 + r.x;
          im.y = screen_y;
          im.sub_y = sub;
          im.px_w = a->px_w;
          im.px_h = a->px_h;
          im.png = &a->png;
          im.rgba = &a->rgba;
          // The bitmap is exactly cols x rows cells big (see asset_for_math), so
          // telling the terminal how many cells it spans makes it draw the
          // image 1:1 instead of rescaling it (which is what made formulas look
          // soft - a formula used to be squeezed into a single cell).
          im.cols = a->cols;
          im.rows = kitty_src ? src_h / chh : a->rows;
          im.sub_x = 0;
          im.sub_y = sub;
          if (r.px >= 0) {   // proportional line: the exact pixel column
            int px = (r.px + 32) >> 6;
            im.x = x0 + px / chw;
            im.sub_x = px % chw;
          }
          if (kitty_src && (src_y > 0 || src_h < a->px_h)) {
            im.src_x = 0; im.src_y = src_y; im.src_w = a->px_w; im.src_h = src_h;
          }
          if (l.band) { im.comp_bg = l.band_bg; im.has_comp_bg = true; }
          images_.push_back(im);
        }
      }
    }
  }
  drawing_block_ = -1;
}

}  // namespace mdt
