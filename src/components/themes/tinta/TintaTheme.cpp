#include "TintaTheme.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <esp_random.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "TintaSprites.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/BookProgress.h"

namespace {

// ---------------------------------------------------------------- layout
constexpr int kPx = 3;               // one sprite pixel = 3x3 screen pixels
constexpr int kCoverW = 112;        // face-out book
constexpr int kCoverH = 168;
constexpr int kGap = 6;              // between books
constexpr int kShadow = 4;           // flat shadow offset
constexpr int kRecentCovers = 4;    // newest books shown with their real cover
constexpr int kMaxShelf = 10;       // RecentBooksStore keeps 10
constexpr int kBoxSide = 12;        // shelf box inset from the content edge
constexpr int kBoxTop = 8;          // shelf box gap under the header
constexpr int kBoxH = 388;          // shelf box height, books stand on its bottom edge
constexpr int kBoxBorder = 4;
constexpr int kItemInset = 8;       // first book's distance from the box's inner edge
constexpr int kBoardH = 14;
constexpr int kCatW = 48 * kPx;
constexpr int kCatH = 42 * kPx;
constexpr int kCatOverlap = 2;      // the cat sits slightly into the book top
constexpr int kMenuIcon = 28 * kPx;  // 84
constexpr int kMenuLabelH = 22;
constexpr int kMenuBlockH = 2 + 6 + kMenuIcon + 4 + kMenuLabelH + 4;

// ---------------------------------------------------------------- small helpers
struct Rng {
  uint32_t s;
  uint32_t next() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }
  float unit() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }
  float range(const float a, const float b) { return a + unit() * (b - a); }
  int below(const int n) { return n <= 0 ? 0 : static_cast<int>(next() % static_cast<uint32_t>(n)); }
};

uint32_t hashText(const std::string& text) {
  uint32_t h = 2166136261u;
  for (const unsigned char c : text) {
    h ^= c;
    h *= 16777619u;
  }
  return h == 0 ? 1 : h;
}

// One horizontal run in any of the four inks.
void fillSpan(const GfxRenderer& r, const int x, const int y, const int w, const int h, const Color c) {
  if (w <= 0 || h <= 0) return;
  switch (c) {
    case Color::Black:
      r.fillRect(x, y, w, h, true);
      break;
    case Color::White:
      r.fillRect(x, y, w, h, false);
      break;
    case Color::LightGray:
    case Color::DarkGray:
      r.fillRectDither(x, y, w, h, c);
      break;
    default:
      break;
  }
}

// Sprites keep flat inks: each pixel becomes a 3x3 block, runs are merged.
void drawSprite(const GfxRenderer& r, const tinta::Sprite& s, const int x0, const int y0) {
  for (int y = 0; y < s.h; ++y) {
    const char* row = s.px + y * s.w;
    int x = 0;
    while (x < s.w) {
      const char c = row[x];
      int run = 1;
      while (x + run < s.w && row[x + run] == c) ++run;
      const int sx = x0 + x * kPx;
      const int sy = y0 + y * kPx;
      switch (c) {
        case 'K':
          fillSpan(r, sx, sy, run * kPx, kPx, Color::Black);
          break;
        case 'W':
          fillSpan(r, sx, sy, run * kPx, kPx, Color::White);
          break;
        case 'L':
          fillSpan(r, sx, sy, run * kPx, kPx, Color::LightGray);
          break;
        case 'D':
          fillSpan(r, sx, sy, run * kPx, kPx, Color::DarkGray);
          break;
        default:
          break;
      }
      x += run;
    }
  }
}

// Clip helpers: drawing calls honor the renderer clip; nest by intersecting.
struct ClipScope {
  const GfxRenderer& r;
  std::array<int, 4> saved;
  ClipScope(const GfxRenderer& renderer, const int x, const int y, const int w, const int h)
      : r(renderer), saved(renderer.getClipRect()) {
    const int left = std::max(x, saved[0]);
    const int top = std::max(y, saved[1]);
    const int right = std::min(x + w, saved[0] + saved[2]);
    const int bottom = std::min(y + h, saved[1] + saved[3]);
    r.setClipRect(left, top, std::max(0, right - left), std::max(0, bottom - top));
  }
  ~ClipScope() { r.setClipRect(saved[0], saved[1], saved[2], saved[3]); }
  ClipScope(const ClipScope&) = delete;
  ClipScope& operator=(const ClipScope&) = delete;
};

bool endsWithEllipsis(const std::string& s) {
  static const char kEllipsis[] = "\xE2\x80\xA6";
  return s.size() >= 3 && s.compare(s.size() - 3, 3, kEllipsis) == 0;
}

// ASCII plus the Latin-1 letters (á é í ó ú ñ ü …), enough for Spanish names.
std::string upperAscii(std::string s) {
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c >= 'a' && c <= 'z') {
      s[i] = static_cast<char>(c - 'a' + 'A');
    } else if (c == 0xC3 && i + 1 < s.size()) {
      const unsigned char n = static_cast<unsigned char>(s[i + 1]);
      if (n >= 0xA0 && n <= 0xBE && n != 0xB7) s[i + 1] = static_cast<char>(n - 0x20);
      ++i;
    }
  }
  return s;
}

// First letter of the first two words of the author ("Juan Villoro" -> "JV"); multi-byte letters stay whole.
std::string initialsOf(const std::string& author) {
  std::string out;
  int letters = 0;
  bool atWordStart = true;
  for (size_t i = 0; i < author.size() && letters < 2; ++i) {
    const unsigned char c = static_cast<unsigned char>(author[i]);
    if (c == ' ' || c == '.' || c == ',' || c == '-') {
      atWordStart = true;
      continue;
    }
    if (atWordStart && (c & 0xC0) != 0x80) {
      size_t len = 1;
      if (c >= 0xF0) {
        len = 4;
      } else if (c >= 0xE0) {
        len = 3;
      } else if (c >= 0xC0) {
        len = 2;
      }
      out += upperAscii(author.substr(i, len));
      ++letters;
    }
    atWordStart = false;
  }
  return out;
}

// ---------------------------------------------------------------- abstract generic covers
struct Pt {
  float x;
  float y;
};

constexpr int kMaxCurve = 72;

struct Curve {
  std::array<Pt, kMaxCurve> p{};
  int n = 0;
  void add(const Pt q) {
    if (n < kMaxCurve) p[n++] = q;
  }
};

// Catmull-Rom spline through the control points, sampled per segment.
void sampleCurve(const Pt* pts, const int m, const bool closed, const int steps, Curve& out) {
  if (m < 2) return;
  const auto at = [&](const int i) {
    if (closed) return pts[((i % m) + m) % m];
    return pts[std::max(0, std::min(m - 1, i))];
  };
  const int segs = closed ? m : m - 1;
  for (int i = 0; i < segs; ++i) {
    const Pt p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
    for (int k = 0; k < steps; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(steps);
      const float t2 = t * t, t3 = t2 * t;
      out.add({0.5f * (2 * p1.x + (-p0.x + p2.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 +
                       (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3),
               0.5f * (2 * p1.y + (-p0.y + p2.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 +
                       (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3)});
    }
  }
  if (!closed) out.add(pts[m - 1]);
}

// Even-odd scanline fill, any ink.
void fillCurve(const GfxRenderer& r, const Curve& c, const Color ink) {
  if (c.n < 3) return;
  float minY = c.p[0].y, maxY = c.p[0].y;
  for (int i = 1; i < c.n; ++i) {
    minY = std::min(minY, c.p[i].y);
    maxY = std::max(maxY, c.p[i].y);
  }
  for (int y = static_cast<int>(std::floor(minY)); y <= static_cast<int>(std::ceil(maxY)); ++y) {
    const float sy = static_cast<float>(y) + 0.5f;
    std::array<float, kMaxCurve> xs{};
    int k = 0;
    for (int i = 0, j = c.n - 1; i < c.n; j = i++) {
      const Pt a = c.p[i], b = c.p[j];
      if ((a.y <= sy) != (b.y <= sy) && k < kMaxCurve) {
        xs[k++] = b.x + (sy - b.y) * (a.x - b.x) / (a.y - b.y);
      }
    }
    std::sort(xs.begin(), xs.begin() + k);
    for (int s = 0; s + 1 < k; s += 2) {
      const int x0 = static_cast<int>(std::lround(xs[s]));
      const int x1 = static_cast<int>(std::lround(xs[s + 1]));
      fillSpan(r, x0, y, x1 - x0, 1, ink);
    }
  }
}

void strokeCurve(const GfxRenderer& r, const Curve& c, const int width, const bool black) {
  for (int i = 0; i + 1 < c.n; ++i) {
    r.drawLine(static_cast<int>(std::lround(c.p[i].x)), static_cast<int>(std::lround(c.p[i].y)),
               static_cast<int>(std::lround(c.p[i + 1].x)), static_cast<int>(std::lround(c.p[i + 1].y)), width, black);
  }
}

void fillDisc(const GfxRenderer& r, const float cx, const float cy, const float rad, const Color ink) {
  const int ri = static_cast<int>(std::ceil(rad));
  for (int dy = -ri; dy <= ri; ++dy) {
    const float h = rad * rad - static_cast<float>(dy * dy);
    if (h < 0) continue;
    const int half = static_cast<int>(std::lround(std::sqrt(h)));
    fillSpan(r, static_cast<int>(std::lround(cx)) - half, static_cast<int>(std::lround(cy)) + dy, 2 * half + 1, 1, ink);
  }
}

struct Palette {
  Color bg;
  Color fg;  // always black or white: strokes and text
  Color accent;
};
constexpr std::array<Palette, 4> kPalettes = {{{Color::White, Color::Black, Color::LightGray},
                                              {Color::Black, Color::White, Color::DarkGray},
                                              {Color::LightGray, Color::Black, Color::White},
                                              {Color::DarkGray, Color::White, Color::LightGray}}};

void blob(const GfxRenderer& r, Rng& rng, const float ox, const float oy, const float cx, const float cy,
          const float rad, const Color ink) {
  const int n = 6 + rng.below(3);
  std::array<Pt, 8> pts{};
  for (int i = 0; i < n; ++i) {
    const float a = static_cast<float>(i) / static_cast<float>(n) * 6.2831853f + rng.range(-0.25f, 0.25f);
    const float rr = rad * rng.range(0.6f, 1.25f);
    pts[i] = {ox + cx + std::cos(a) * rr * 1.35f, oy + cy + std::sin(a) * rr};
  }
  Curve c;
  sampleCurve(pts.data(), n, true, 8, c);
  fillCurve(r, c, ink);
}

// Organic blobs, one flowing stroke, an optional loop and loose dots in an 80x44 box.
void drawAbstractArt(const GfxRenderer& r, Rng& rng, const Palette& pal, const int ox, const int oy) {
  const float fx = static_cast<float>(ox), fy = static_cast<float>(oy);
  const bool fgBlack = pal.fg == Color::Black;
  blob(r, rng, fx, fy, rng.range(20, 60), rng.range(14, 30), rng.range(8, 13), pal.accent);
  if (rng.unit() < 0.6f) blob(r, rng, fx, fy, rng.range(12, 68), rng.range(9, 35), rng.range(3.5f, 6.5f), pal.fg);

  const int n = 4 + rng.below(3);
  std::array<Pt, 6> line{};
  for (int i = 0; i < n; ++i) {
    line[i] = {fx + 4 + static_cast<float>(i) * (72.0f / static_cast<float>(n - 1)), fy + rng.range(7, 37)};
  }
  Curve stroke;
  sampleCurve(line.data(), n, false, 8, stroke);
  strokeCurve(r, stroke, 1 + rng.below(3), fgBlack);

  if (rng.unit() < 0.5f) {
    const float cx = rng.range(18, 62), cy = rng.range(12, 32), rad = rng.range(5, 8);
    std::array<Pt, 5> loop{};
    for (int i = 0; i < 5; ++i) {
      const float a = static_cast<float>(i) / 5.0f * 6.2831853f;
      loop[i] = {fx + cx + std::cos(a) * rad * rng.range(0.7f, 1.3f), fy + cy + std::sin(a) * rad * rng.range(0.7f, 1.3f)};
    }
    Curve c;
    sampleCurve(loop.data(), 5, true, 8, c);
    c.add(c.p[0]);
    strokeCurve(r, c, 1, fgBlack);
  }

  const int dots = 3 + rng.below(6);
  for (int i = 0; i < dots; ++i) {
    fillDisc(r, fx + rng.range(6, 74), fy + rng.range(5, 39), rng.range(0.8f, 2.2f), pal.fg);
  }
}

// Text helpers ---------------------------------------------------------
void drawCentered(const GfxRenderer& r, const int fontId, const int cx, const int y, const std::string& text,
                  const bool black, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  const int w = r.getTextWidth(fontId, text.c_str(), style);
  r.drawText(fontId, cx - w / 2, y, text.c_str(), black, style);
}

// A face-out book with an invented cover: title, author and abstract art, new every visit.
void drawGenericCover(const GfxRenderer& r, const int x, const int y, const RecentBook& book, const uint32_t seed) {
  Rng rng{seed == 0 ? 1u : seed};
  const Palette& pal = kPalettes[rng.below(static_cast<int>(kPalettes.size()))];
  const bool fgBlack = pal.fg == Color::Black;

  fillSpan(r, x, y, kCoverW, kCoverH, pal.bg);
  r.drawRect(x, y, kCoverW, kCoverH, 2, true);
  r.drawRect(x + 7, y + 7, kCoverW - 14, kCoverH - 14, 1, fgBlack);

  constexpr int artH = 44;
  const int titleBottom = y + kCoverH - 9 - artH - 4;
  // Text never sits on a dithered gray: gray covers get a white label for author and title.
  const bool grayCover = pal.bg == Color::LightGray || pal.bg == Color::DarkGray;
  const bool textBlack = grayCover ? true : fgBlack;
  const int innerW = kCoverW - (grayCover ? 30 : 22);
  if (grayCover) {
    r.fillRect(x + 11, y + 10, kCoverW - 22, titleBottom - y - 8, false);
    r.drawRect(x + 11, y + 10, kCoverW - 22, titleBottom - y - 8, 1, true);
  }
  const int cx = x + kCoverW / 2;
  int ty = y + 13;
  if (!book.author.empty()) {
    // Surname only, in capitals, like a spine label.
    const size_t cut = book.author.find_last_of(' ');
    const std::string surname = cut == std::string::npos ? book.author : book.author.substr(cut + 1);
    const std::string author = r.truncatedText(SMALL_FONT_ID, upperAscii(surname).c_str(), innerW);
    drawCentered(r, SMALL_FONT_ID, cx, ty, author, textBlack);
  }
  ty += r.getLineHeight(SMALL_FONT_ID) + 2;

  // Shrink the type with the title's length: big and bold when short, up to 4 small lines, then "…".
  struct Choice {
    int font;
    int lines;
    EpdFontFamily::Style style;
  };
  const std::array<Choice, 3> choices = {{{UI_12_FONT_ID, 2, EpdFontFamily::BOLD},
                                          {UI_10_FONT_ID, 3, EpdFontFamily::BOLD},
                                          {SMALL_FONT_ID, 4, EpdFontFamily::REGULAR}}};
  const char* title = book.title.empty() ? "?" : book.title.c_str();
  std::vector<std::string> lines;
  Choice used = choices[2];
  for (const Choice& c : choices) {
    const int lineH = r.getLineHeight(c.font);
    const int maxLines = std::max(1, std::min(c.lines, (titleBottom - ty) / lineH));
    lines = r.wrappedText(c.font, title, innerW, maxLines, c.style);
    used = c;
    if (!lines.empty() && !endsWithEllipsis(lines.back())) break;
  }
  const int lineH = r.getLineHeight(used.font);
  int ly = ty + std::max(0, (titleBottom - ty - lineH * static_cast<int>(lines.size())) / 2);
  for (const auto& l : lines) {
    drawCentered(r, used.font, cx, ly, l, textBlack, used.style);
    ly += lineH;
  }

  {
    const ClipScope clip(r, x + 8, y + 8, kCoverW - 16, kCoverH - 16);
    drawAbstractArt(r, rng, pal, x + (kCoverW - 80) / 2, y + kCoverH - 9 - artH);
  }
}

// The newest books: their real cover thumbnail (generated by HomeActivity).
bool drawRealCover(const GfxRenderer& r, const int x, const int y, const RecentBook& book, const int thumbHeight) {
  if (book.coverBmpPath.empty()) return false;
  const std::string thumbPath = UITheme::getCoverThumbPath(book.coverBmpPath, thumbHeight);
  bool drawn = false;
  HalFile file;
  if (Storage.openFileForRead("HOME", thumbPath, file)) {
    Bitmap bitmap(file);
    if (bitmap.parseHeaders() == BmpReaderError::Ok) {
      r.fillRect(x, y, kCoverW, kCoverH, false);
      drawn = BaseTheme::drawCoverThumbFill(r, bitmap, Rect{x + 2, y + 2, kCoverW - 4, kCoverH - 4});
    }
    file.close();
  }
  if (drawn) r.drawRect(x, y, kCoverW, kCoverH, 2, true);
  return drawn;
}

// ---------------------------------------------------------------- spines
struct Item {
  int x = 0;  // offset along the shelf
  int w = 0;
  int h = 0;
  bool cover = false;
  bool real = false;  // one of the newest books, shows its own cover
  uint8_t style = 0;
  uint8_t lines = 1;
  std::array<std::string, 2> text;
};

void layoutSpine(const GfxRenderer& r, const RecentBook& book, Item& it) {
  const uint32_t h = hashText(book.path.empty() ? book.title : book.path);
  it.h = 128 + static_cast<int>(h % 5) * 9;               // 128..164
  const int baseW = 30 + static_cast<int>((h >> 4) % 3) * 3;  // 30..36
  it.style = static_cast<uint8_t>((h >> 8) % 4);
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  const bool hasInitials = !book.author.empty();
  const int avail = std::max(20, it.h - 12 - (hasInitials ? lineH + 10 : 10));
  const char* title = book.title.empty() ? "?" : book.title.c_str();
  auto wrapped = r.wrappedText(SMALL_FONT_ID, title, avail, 2);
  if (wrapped.empty()) wrapped.emplace_back(title);
  it.lines = static_cast<uint8_t>(std::min<size_t>(2, wrapped.size()));
  it.text[0] = wrapped[0];
  it.text[1] = it.lines > 1 ? wrapped[1] : std::string();
  it.w = std::max(baseW, it.lines * lineH + 10);
}

void drawSpine(const GfxRenderer& r, const int x, const int bottom, const Item& it, const RecentBook& book) {
  const int y = bottom - it.h;
  bool textBlack = true;
  switch (it.style) {
    case 0:
      r.fillRect(x, y, it.w, it.h, false);
      r.drawRect(x, y, it.w, it.h, 2, true);
      break;
    case 1:
      r.fillRect(x, y, it.w, it.h, true);
      textBlack = false;
      break;
    case 2:
      r.fillRectDither(x, y, it.w, it.h, Color::LightGray);
      r.drawRect(x, y, it.w, it.h, 2, true);
      break;
    default:
      r.fillRect(x, y, it.w, it.h, false);
      r.drawRect(x, y, it.w, it.h, 2, true);
      r.fillRect(x, y + 5, it.w, 3, true);
      r.fillRect(x, bottom - 8, it.w, 3, true);
      break;
  }
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  int longest = 0;
  for (int i = 0; i < it.lines; ++i) {
    longest = std::max(longest, r.getTextWidth(SMALL_FONT_ID, it.text[i].c_str()));
  }
  // Reads bottom to top; every line starts at the same height and ends near the top.
  const int startY = y + 12 + longest;
  const int textX = x + (it.w - it.lines * lineH) / 2;
  for (int i = 0; i < it.lines; ++i) {
    r.drawTextRotated90CW(SMALL_FONT_ID, textX + i * lineH, startY, it.text[i].c_str(), textBlack);
  }
  const std::string ini = initialsOf(book.author);
  if (!ini.empty() && r.getTextWidth(SMALL_FONT_ID, ini.c_str()) <= it.w - 4) {
    drawCentered(r, SMALL_FONT_ID, x + it.w / 2, bottom - lineH - 9, ini, textBlack);
  }
}

// ---------------------------------------------------------------- shelf chrome
void drawSideTab(const GfxRenderer& r, const int x, const int y, const bool left, const char* label) {
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  const int textW = r.getTextWidth(SMALL_FONT_ID, label);
  constexpr int tri = 6;
  const int w = 10 + tri + 6 + textW + 10;
  const int h = lineH + 6;
  const int bx = left ? x : x - w;
  r.fillRect(bx, y, w, h, false);
  r.drawRoundedRect(bx - (left ? 12 : 0), y, w + 12, h, 2, 12, !left, left, !left, left, true);
  const int midY = y + h / 2;
  if (left) {
    const int xs[3] = {bx + 8, bx + 8 + tri, bx + 8 + tri};
    const int ys[3] = {midY, midY - tri, midY + tri};
    r.fillPolygon(xs, ys, 3, true);
    r.drawText(SMALL_FONT_ID, bx + 8 + tri + 6, y + 3, label, true);
  } else {
    r.drawText(SMALL_FONT_ID, bx + 10, y + 3, label, true);
    const int tx = bx + 10 + textW + 6;
    const int xs[3] = {tx + tri, tx, tx};
    const int ys[3] = {midY, midY - tri, midY + tri};
    r.fillPolygon(xs, ys, 3, true);
  }
}

void drawDot(const GfxRenderer& r, const int cx, const int cy, const int d, const bool filled) {
  if (filled) {
    r.fillRoundedRect(cx - d / 2, cy - d / 2, d, d, d / 2, Color::Black);
  } else {
    r.drawRoundedRect(cx - d / 2, cy - d / 2, d, d, 2, d / 2, true);
  }
}

}  // namespace

// ---------------------------------------------------------------- theme
int TintaTheme::homeCoverThumbHeight(const GfxRenderer&) const {
  // Thumbs cover a (0.6*h, h) box; ask for one wide enough to fill the cover slot, crop the height.
  return std::max(TintaMetrics::values.homeCoverHeight, (kCoverW - 4) * 5 / 3 + 2);
}

void TintaTheme::drawRecentBookCover(GfxRenderer& renderer, const Rect rect, const std::vector<RecentBook>& recentBooks,
                                     const int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                     bool& /*bufferRestored*/, std::function<bool()> /*storeCoverBuffer*/,
                                     const int progress) const {
  const GfxRenderer& r = renderer;
  // The shelf scrolls and the selected book turns face-out, so the whole tile is redrawn every time
  // (no cover snapshot). coverRendered doubles as "first draw of this home visit": new generic covers.
  if (!coverRendered) {
    coverSeed = esp_random() | 1u;
    coverRendered = true;
    shelfIndex = 0;
    lastPoseSelector = -1;
    progressPath.clear();  // progress may have moved since the last visit
  }
  coverBufferStored = false;

  const int n = std::min(static_cast<int>(recentBooks.size()), kMaxShelf);
  const bool onShelf = n > 0 && selectorIndex >= 0 && selectorIndex < n;
  if (onShelf) shelfIndex = selectorIndex;
  if (shelfIndex >= n || shelfIndex < 0) shelfIndex = 0;

  // New pose each time the selected book changes, never the same one twice in a row.
  if (n == 0) {
    pose = tinta::DORMIDA;
  } else if (onShelf && selectorIndex != lastPoseSelector) {
    uint8_t next = static_cast<uint8_t>(esp_random() % tinta::POSE_COUNT);
    if (lastPoseSelector >= 0 && next == pose) {
      next = static_cast<uint8_t>((pose + 1 + esp_random() % (tinta::POSE_COUNT - 1)) % tinta::POSE_COUNT);
    }
    pose = next;
    lastPoseSelector = selectorIndex;
  } else if (!onShelf) {
    lastPoseSelector = -1;  // coming back to the shelf deals a new pose
  }

  // Box geometry.
  const int boxX = rect.x + kBoxSide;
  const int boxW = rect.width - 2 * kBoxSide;
  const int boxY = rect.y + kBoxTop;
  const int innerX = boxX + kBoxBorder;
  const int innerW = boxW - 2 * kBoxBorder;
  const int innerY = boxY + kBoxBorder;
  const int bottom = boxY + kBoxH;  // books stand here
  const int itemsX = innerX + kItemInset;
  const int viewW = innerW - 2 * kItemInset;
  const int thumbHeight = homeCoverThumbHeight(renderer);

  // Lay out the shelf: newest books face out, the rest are spines, the selected one turns to face out.
  std::array<Item, kMaxShelf> items;
  int cursor = 0;
  for (int i = 0; i < n; ++i) {
    Item& it = items[i];
    it.real = i < kRecentCovers;
    it.cover = it.real || i == shelfIndex;
    if (it.cover) {
      it.w = kCoverW;
      it.h = kCoverH;
    } else {
      layoutSpine(r, recentBooks[i], it);
    }
    it.x = cursor;
    cursor += it.w + kGap;
  }
  const int total = std::max(0, cursor - kGap);

  r.drawRoundedRect(boxX, boxY, boxW, kBoxH + kBoxBorder, kBoxBorder, 8, true, true, false, false, true);

  int shift = 0;
  int catCenter = innerX + innerW / 2;
  int catBottom = bottom + kCatOverlap;
  {
    const ClipScope clip(r, innerX, innerY, innerW, bottom - innerY);
    if (n > 0) {
      const Item& sel = items[shelfIndex];
      const int center = sel.x + sel.w / 2;
      shift = std::max(0, std::min(center - viewW / 2, total - viewW));
      catCenter = itemsX + center - shift;
      catBottom = bottom - sel.h + kCatOverlap;

      const int lineH = r.getLineHeight(SMALL_FONT_ID);
      const int labelY = innerY + 56;
      r.drawText(SMALL_FONT_ID, itemsX - shift, labelY, "RECIENTES", true, EpdFontFamily::BOLD);
      if (n > kRecentCovers) {
        const int libX = std::max(itemsX, itemsX + items[kRecentCovers].x - shift);
        const int recentEnd = itemsX - shift + r.getTextWidth(SMALL_FONT_ID, "RECIENTES") + 12;
        r.drawText(SMALL_FONT_ID, std::max(libX, recentEnd), labelY, "BIBLIOTECA", true, EpdFontFamily::BOLD);
      }
      (void)lineH;

      for (int i = 0; i < n; ++i) {
        const Item& it = items[i];
        const int x = itemsX + it.x - shift;
        if (x > innerX + innerW || x + it.w + kShadow < innerX) continue;
        if (it.cover) {
          const int y = bottom - kCoverH;
          r.fillRectDither(x + kShadow, y + kShadow, kCoverW, kCoverH, Color::DarkGray);
          if (!(it.real && drawRealCover(r, x, y, recentBooks[i], thumbHeight))) {
            drawGenericCover(r, x, y, recentBooks[i], coverSeed ^ hashText(recentBooks[i].path));
          }
        } else {
          drawSpine(r, x, bottom, it, recentBooks[i]);
        }
      }
    } else {
      const int textY = innerY + 70;
      drawCentered(r, UI_12_FONT_ID, innerX + innerW / 2, textY, "Tu librero está vacío", true, EpdFontFamily::BOLD);
      drawCentered(r, UI_10_FONT_ID, innerX + innerW / 2, textY + r.getLineHeight(UI_12_FONT_ID) + 4,
                   "Abre un libro desde Archivos", true);
    }

    // Tinta sits on the selected book; while the menu has focus she is down there instead.
    if (onShelf || n == 0) {
      const int catX = std::max(innerX, std::min(catCenter - kCatW / 2, innerX + innerW - kCatW));
      drawSprite(r, tinta::POSES[pose % tinta::POSE_COUNT], catX, catBottom - kCatH);
    }

    // Side buttons: previous / next.
    if (n > 1) {
      drawSideTab(r, innerX, innerY + 14, true, "Anterior");
      drawSideTab(r, innerX + innerW, innerY + 14, false, "Siguiente");
    }
  }

  // The shelf board.
  const int boardX = rect.x + 6;
  const int boardW = rect.width - 12;
  r.fillRectDither(boardX, bottom, boardW, 4, Color::DarkGray);
  r.fillRect(boardX, bottom + 4, boardW, kBoardH - 4, true);
  if (n == 0) return;

  // Position dots and counter.
  int y = bottom + kBoardH + 8;
  {
    char counter[32];
    snprintf(counter, sizeof(counter), "%d / %d", shelfIndex + 1, n);
    constexpr int pitch = 14;
    const int counterW = r.getTextWidth(UI_10_FONT_ID, counter, EpdFontFamily::BOLD);
    const int rowW = n * pitch + 8 + counterW;
    int x = rect.x + (rect.width - rowW) / 2;
    const int cy = y + 12;
    for (int i = 0; i < n; ++i) {
      const bool current = i == shelfIndex;
      drawDot(r, x + pitch / 2, cy, current ? 12 : 8, current || i < kRecentCovers);
      x += pitch;
    }
    r.drawText(UI_10_FONT_ID, x + 8, cy - r.getLineHeight(UI_10_FONT_ID) / 2, counter, true, EpdFontFamily::BOLD);
    y += 26;
  }

  // Selected book: title (2 lines max), author, progress.
  const RecentBook& book = recentBooks[shelfIndex];
  const int textX = rect.x + 24;
  const int textW = rect.width - 48;
  const auto titleLines =
      r.wrappedText(UI_12_FONT_ID, book.title.empty() ? "?" : book.title.c_str(), textW, 2, EpdFontFamily::BOLD);
  for (const auto& line : titleLines) {
    r.drawText(UI_12_FONT_ID, textX, y, line.c_str(), true, EpdFontFamily::BOLD);
    y += r.getLineHeight(UI_12_FONT_ID);
  }
  std::string sub = book.author;
  sub += sub.empty() ? "" : " · ";
  sub += shelfIndex < kRecentCovers ? "reciente" : "biblioteca";
  r.drawText(UI_10_FONT_ID, textX, y, r.truncatedText(UI_10_FONT_ID, sub.c_str(), textW).c_str(), true);
  y += r.getLineHeight(UI_10_FONT_ID) + 4;

  if (progressPath != book.path) {
    progressPath = book.path;
    progressValue = (shelfIndex == 0 && progress >= 0) ? progress : loadBookProgress(book.path);
  }
  if (progressValue >= 0) {
    char label[24];
    if (progressValue >= 100) {
      snprintf(label, sizeof(label), "Terminado");
    } else if (progressValue == 0) {
      snprintf(label, sizeof(label), "Sin empezar");
    } else {
      snprintf(label, sizeof(label), "Leído %d%%", progressValue);
    }
    const int labelW = r.getTextWidth(UI_10_FONT_ID, label, EpdFontFamily::BOLD);
    const int barW = std::max(40, textW - labelW - 12);
    const int lineH = r.getLineHeight(UI_10_FONT_ID);
    const int barY = y + (lineH - 10) / 2;
    r.drawRoundedRect(textX, barY, barW, 10, 2, 5, true);
    const int fill = (barW - 4) * std::min(100, progressValue) / 100;
    if (fill > 0) r.fillRect(textX + 2, barY + 2, fill, 6, true);
    r.drawText(UI_10_FONT_ID, textX + textW - labelW, y, label, true, EpdFontFamily::BOLD);
  }
}

void TintaTheme::drawButtonMenu(GfxRenderer& renderer, const Rect rect, const int buttonCount, const int selectedIndex,
                                const std::function<std::string(int index)>& buttonLabel,
                                const std::function<UIIcon(int index)>& rowIcon) const {
  (void)buttonLabel;  // labels are short, fixed Spanish names that fit under the icons
  const GfxRenderer& r = renderer;
  if (buttonCount <= 0) return;
  const int hints = UITheme::getInstance().getMetrics().buttonHintsHeight;
  const int top = std::max(rect.y, r.getScreenHeight() - hints - kMenuBlockH);
  r.fillRect(rect.x, top, rect.width, 2, true);

  const int colW = (rect.width - 12) / buttonCount;
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  for (int i = 0; i < buttonCount; ++i) {
    const UIIcon icon = rowIcon ? rowIcon(i) : UIIcon::None;
    tinta::MenuArt art = tinta::SINCRONIZAR;
    const char* label = "Extras";
    switch (icon) {
      case UIIcon::Folder:
        art = tinta::ARCHIVOS;
        label = "Archivos";
        break;
      case UIIcon::Library:
      case UIIcon::Recent:
        art = tinta::RECIENTES;
        label = "Biblioteca";
        break;
      case UIIcon::Transfer:
        art = tinta::TRANSFERIR;
        label = "Transferir";
        break;
      case UIIcon::Settings:
        art = tinta::AJUSTES;
        label = "Ajustes";
        break;
      case UIIcon::Book:
        label = "Catálogo";
        break;
      default:
        break;
    }
    const bool selected = i == selectedIndex;
    const int cx = rect.x + 6 + colW * i + colW / 2;
    const int iconY = top + 2 + 6;
    drawSprite(r, selected ? tinta::TILES[art] : tinta::ICONS[art], cx - kMenuIcon / 2, iconY);

    const std::string text = r.truncatedText(SMALL_FONT_ID, label, colW - 14, EpdFontFamily::BOLD);
    const int textW = r.getTextWidth(SMALL_FONT_ID, text.c_str(), EpdFontFamily::BOLD);
    const int pillW = textW + 14;
    const int pillY = iconY + kMenuIcon + 4;
    if (selected) r.fillRoundedRect(cx - pillW / 2, pillY, pillW, kMenuLabelH, kMenuLabelH / 2, Color::Black);
    r.drawText(SMALL_FONT_ID, cx - textW / 2, pillY + (kMenuLabelH - lineH) / 2, text.c_str(), !selected,
               EpdFontFamily::BOLD);
  }
}
