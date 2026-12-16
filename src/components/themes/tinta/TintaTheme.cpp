#include "TintaTheme.h"

#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <esp_random.h>

#include <algorithm>
#include <array>
#include <climits>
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

namespace {

// ---------------------------------------------------------------- layout
// Pixel art is drawn at 2.5x on Home (each art pixel is 2 or 3 screen pixels wide),
// and at 3x on the sleep screen.
constexpr int kArtNum = 5;  // scale = kArtNum / kArtDen
constexpr int kArtDen = 2;
constexpr int kGap = 6;           // around the face-out book
constexpr int kSpineGap = 2;      // between two spines
constexpr int kShadow = 4;        // flat shadow offset of face-out books
constexpr int kBoxSide = 12;      // shelf box inset from the content edge
constexpr int kBoxTop = 4;        // shelf box gap under the header
constexpr int kBoxH = 412;        // shelf box height; books stand on its bottom edge
constexpr int kBoxBorder = 4;
constexpr int kItemInset = 8;     // first book's distance from the box's inner edge
constexpr int kBoardH = 14;
constexpr int kCatOverlap = 2;    // the cat sits slightly into the book top
constexpr int kTabTop = 4;        // side tabs and section label, from the box's inner top
constexpr int kArrowGap = 10;     // simple variant: arrow tip to the selected book's top
constexpr int kMenuDot = 10;      // simple variant: dot under the selected menu icon
constexpr int kMenuIcon = 28 * kArtNum / kArtDen;  // 70
constexpr int kMenuLabelH = 24;
constexpr int kMenuBlockH = 2 + 6 + kMenuIcon + 4 + kMenuLabelH + 4;
constexpr int kMaxShelf = 18;
constexpr int kSleepArtScale = 4;  // the sleeping cat on the sleep screen
constexpr int kSleepTop = 16;      // sleep screen shelf box top
constexpr int kSleepInkTop = 38;   // sleep art: the big "z" starts this far below the sprite top
constexpr int kSleepInfoH = 118;   // board + title + author + progress under the sleep cover

int scaled(const int v, const int num, const int den) { return v * num / den; }

// ---------------------------------------------------------------- drawing helpers
// CrossInk's renderer has no general clip, so the few primitives that can overflow
// (the abstract cover art) clamp themselves to this rectangle.
struct Clip {
  int l = INT_MIN / 2, t = INT_MIN / 2, r = INT_MAX / 2, b = INT_MAX / 2;
};
Clip gClip;

struct ClipScope {
  Clip saved;
  ClipScope(const int x, const int y, const int w, const int h) : saved(gClip) {
    gClip.l = std::max(saved.l, x);
    gClip.t = std::max(saved.t, y);
    gClip.r = std::min(saved.r, x + w);
    gClip.b = std::min(saved.b, y + h);
  }
  ~ClipScope() { gClip = saved; }
  ClipScope(const ClipScope&) = delete;
  ClipScope& operator=(const ClipScope&) = delete;
};

// One rectangle in any of the four inks, clamped to gClip.
void fillBox(const GfxRenderer& r, int x, int y, int w, int h, const Color c) {
  const int x1 = std::min(x + w, gClip.r), y1 = std::min(y + h, gClip.b);
  x = std::max(x, gClip.l);
  y = std::max(y, gClip.t);
  w = x1 - x;
  h = y1 - y;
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

Color inkOf(const char c) {
  switch (c) {
    case 'K':
      return Color::Black;
    case 'W':
      return Color::White;
    case 'L':
      return Color::LightGray;
    case 'D':
      return Color::DarkGray;
    default:
      return Color::Clear;
  }
}

// Sprites keep flat inks. Art pixel i covers screen [i*num/den, (i+1)*num/den); runs are merged.
void drawSprite(const GfxRenderer& r, const tinta::Sprite& s, const int x0, const int y0, const int num,
                const int den) {
  for (int y = 0; y < s.h; ++y) {
    const char* row = s.px + y * s.w;
    const int sy0 = y0 + scaled(y, num, den);
    const int sy1 = y0 + scaled(y + 1, num, den);
    int x = 0;
    while (x < s.w) {
      const char c = row[x];
      int run = 1;
      while (x + run < s.w && row[x + run] == c) ++run;
      const Color ink = inkOf(c);
      if (ink != Color::Clear) {
        const int sx0 = x0 + scaled(x, num, den);
        const int sx1 = x0 + scaled(x + run, num, den);
        fillBox(r, sx0, sy0, sx1 - sx0, sy1 - sy0, ink);
      }
      x += run;
    }
  }
}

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

bool endsWithEllipsis(const std::string& s) {
  static const char kEllipsis[] = "\xE2\x80\xA6";
  return s.size() >= 3 && s.compare(s.size() - 3, 3, kEllipsis) == 0;
}

// ASCII plus the Latin-1 letters (á é í ó ú ñ ü …), enough for Spanish names.
std::string upperLatin(std::string s) {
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

// First letter of the first two words of the author ("Juan Villoro" -> "JV").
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
      out += upperLatin(author.substr(i, len));
      ++letters;
    }
    atWordStart = false;
  }
  return out;
}

void drawCentered(const GfxRenderer& r, const int fontId, const int cx, const int y, const std::string& text,
                  const bool black, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  const int w = r.getTextWidth(fontId, text.c_str(), style);
  r.drawText(fontId, cx - w / 2, y, text.c_str(), black, style);
}

// ---------------------------------------------------------------- abstract invented covers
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
      fillBox(r, x0, y, x1 - x0, 1, ink);
    }
  }
}

// Thick polyline: a square pen walked along each segment.
void strokeCurve(const GfxRenderer& r, const Curve& c, const int width, const Color ink) {
  for (int i = 0; i + 1 < c.n; ++i) {
    int x0 = static_cast<int>(std::lround(c.p[i].x)), y0 = static_cast<int>(std::lround(c.p[i].y));
    const int x1 = static_cast<int>(std::lround(c.p[i + 1].x)), y1 = static_cast<int>(std::lround(c.p[i + 1].y));
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 512; ++guard) {
      fillBox(r, x0 - width / 2, y0 - width / 2, width, width, ink);
      if (x0 == x1 && y0 == y1) break;
      const int e2 = 2 * err;
      if (e2 >= dy) {
        err += dy;
        x0 += sx;
      }
      if (e2 <= dx) {
        err += dx;
        y0 += sy;
      }
    }
  }
}

void fillDisc(const GfxRenderer& r, const float cx, const float cy, const float rad, const Color ink) {
  const int ri = static_cast<int>(std::ceil(rad));
  for (int dy = -ri; dy <= ri; ++dy) {
    const float h = rad * rad - static_cast<float>(dy * dy);
    if (h < 0) continue;
    const int half = static_cast<int>(std::lround(std::sqrt(h)));
    fillBox(r, static_cast<int>(std::lround(cx)) - half, static_cast<int>(std::lround(cy)) + dy, 2 * half + 1, 1, ink);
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

// Organic blobs, one flowing stroke, an optional loop and loose dots, in an 80x44 box.
void drawAbstractArt(const GfxRenderer& r, Rng& rng, const Palette& pal, const int ox, const int oy) {
  const float fx = static_cast<float>(ox), fy = static_cast<float>(oy);
  blob(r, rng, fx, fy, rng.range(20, 60), rng.range(14, 30), rng.range(8, 13), pal.accent);
  if (rng.unit() < 0.6f) blob(r, rng, fx, fy, rng.range(12, 68), rng.range(9, 35), rng.range(3.5f, 6.5f), pal.fg);

  const int n = 4 + rng.below(3);
  std::array<Pt, 6> line{};
  for (int i = 0; i < n; ++i) {
    line[i] = {fx + 4 + static_cast<float>(i) * (72.0f / static_cast<float>(n - 1)), fy + rng.range(7, 37)};
  }
  Curve stroke;
  sampleCurve(line.data(), n, false, 8, stroke);
  strokeCurve(r, stroke, 1 + rng.below(3), pal.fg);

  if (rng.unit() < 0.5f) {
    const float cx = rng.range(18, 62), cy = rng.range(12, 32), rad = rng.range(5, 8);
    std::array<Pt, 5> loop{};
    for (int i = 0; i < 5; ++i) {
      const float a = static_cast<float>(i) / 5.0f * 6.2831853f;
      loop[i] = {fx + cx + std::cos(a) * rad * rng.range(0.7f, 1.3f),
                 fy + cy + std::sin(a) * rad * rng.range(0.7f, 1.3f)};
    }
    Curve c;
    sampleCurve(loop.data(), 5, true, 8, c);
    c.add(c.p[0]);
    strokeCurve(r, c, 1, pal.fg);
  }

  const int dots = 3 + rng.below(6);
  for (int i = 0; i < dots; ++i) {
    fillDisc(r, fx + rng.range(6, 74), fy + rng.range(5, 39), rng.range(0.8f, 2.2f), pal.fg);
  }
}

// A face-out book with an invented cover: author, title and abstract art.
void drawGenericCover(const GfxRenderer& r, const int x, const int y, const int w, const int h,
                      const RecentBook& book, const uint32_t seed) {
  Rng rng{seed == 0 ? 1u : seed};
  const Palette& pal = kPalettes[rng.below(static_cast<int>(kPalettes.size()))];
  const bool fgBlack = pal.fg == Color::Black;

  fillBox(r, x, y, w, h, pal.bg);
  r.drawRect(x, y, w, h, 2, true);
  r.drawRect(x + 7, y + 7, w - 14, h - 14, 1, fgBlack);

  constexpr int artH = 44;
  const int titleBottom = y + h - 9 - artH - 4;
  // Text never sits on a dithered gray: gray covers get a white label.
  const bool grayCover = pal.bg == Color::LightGray || pal.bg == Color::DarkGray;
  const bool textBlack = grayCover ? true : fgBlack;
  const int innerW = w - (grayCover ? 30 : 22);
  if (grayCover) {
    r.fillRect(x + 11, y + 10, w - 22, titleBottom - y - 8, false);
    r.drawRect(x + 11, y + 10, w - 22, titleBottom - y - 8, 1, true);
  }
  const int cx = x + w / 2;
  int ty = y + 13;
  if (!book.author.empty()) {
    // Surname only, in capitals, like a spine label.
    const size_t cut = book.author.find_last_of(' ');
    const std::string surname = cut == std::string::npos ? book.author : book.author.substr(cut + 1);
    const std::string author = r.truncatedText(SMALL_FONT_ID, upperLatin(surname).c_str(), innerW);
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
    const int maxLines = std::max(1, std::min(c.lines, (titleBottom - ty) / std::max(1, lineH)));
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

  const ClipScope clip(x + 8, y + 8, w - 16, h - 16);
  drawAbstractArt(r, rng, pal, x + (w - 80) / 2, y + h - 9 - artH);
}

// Draws a BMP thumbnail centered in the box; returns false when it can't be read.
bool drawThumb(const GfxRenderer& r, const std::string& path, const int x, const int y, const int w, const int h) {
  if (path.empty()) return false;
  FsFile file;
  if (!Storage.openFileForRead("HOME", path, file)) return false;
  bool drawn = false;
  {
    Bitmap bitmap(file);
    if (bitmap.parseHeaders() == BmpReaderError::Ok && bitmap.getWidth() > 0 && bitmap.getHeight() > 0) {
      const int bw = std::min(w, bitmap.getWidth());
      const int bh = std::min(h, bitmap.getHeight());
      drawn = r.drawBitmap(bitmap, x + (w - bw) / 2, y + (h - bh) / 2, w, h);
    }
  }
  file.close();
  return drawn;
}

// One of the newest books: its real cover, generated by Home at this exact size.
bool drawRealCover(const GfxRenderer& r, const int x, const int y, const int w, const int h, const RecentBook& book) {
  if (book.coverBmpPath.empty()) return false;
  const std::string thumbPath = UITheme::getCoverThumbPath(book.coverBmpPath, w - 4, h - 4);
  r.fillRect(x, y, w, h, false);
  if (!drawThumb(r, thumbPath, x + 2, y + 2, w - 4, h - 4)) return false;
  r.drawRect(x, y, w, h, 2, true);
  return true;
}

// ---------------------------------------------------------------- shelf items
struct Item {
  int w = 0;
  int h = 0;
  bool cover = false;  // face out (only the selected book)
  bool real = false;   // try the real cover thumbnail before inventing one
  uint8_t style = 0;
  std::string text;  // spine title, one line
};

// Spines are as thin as one line of title allows, so as many books as possible fit.
void layoutSpine(const GfxRenderer& r, const RecentBook& book, Item& it) {
  const uint32_t h = hashText(book.path.empty() ? book.title : book.path);
  it.h = 184 + static_cast<int>(h % 5) * 9;  // 184..220, room for the title
  it.style = static_cast<uint8_t>((h >> 8) % 4);
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  it.w = lineH + 8 + static_cast<int>((h >> 4) % 3) * 2;  // a little variety between books
  const bool hasInitials = !book.author.empty();
  const int avail = std::max(20, it.h - 12 - (hasInitials ? lineH + 10 : 10));
  it.text = r.truncatedText(SMALL_FONT_ID, book.title.empty() ? "?" : book.title.c_str(), avail);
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
  // Reads bottom to top and ends near the top of the spine.
  const int startY = y + 12 + r.getTextWidth(SMALL_FONT_ID, it.text.c_str());
  r.drawTextRotated90CW(SMALL_FONT_ID, x + (it.w - lineH) / 2, startY, it.text.c_str(), textBlack);
  const std::string ini = initialsOf(book.author);
  if (!ini.empty() && r.getTextWidth(SMALL_FONT_ID, ini.c_str()) <= it.w - 4) {
    drawCentered(r, SMALL_FONT_ID, x + it.w / 2, bottom - lineH - 9, ini, textBlack);
  }
}

// ---------------------------------------------------------------- shelf chrome
// Side-button hint glued to the box edge: "◀ Previous" on the left, "Next ▶" on the right.
// Returns its width.
int drawSideTab(const GfxRenderer& r, const int edgeX, const int y, const bool left, const char* label) {
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  const int textW = r.getTextWidth(SMALL_FONT_ID, label);
  constexpr int tri = 6;
  const int w = 10 + tri + 6 + textW + 10;
  const int h = lineH + 6;
  const int bx = left ? edgeX : edgeX - w;
  r.fillRect(bx, y, w, h, false);
  // Border on three sides; the side touching the box edge is open.
  r.fillRect(bx, y, w, 2, true);
  r.fillRect(bx, y + h - 2, w, 2, true);
  r.fillRect(left ? bx + w - 2 : bx, y, 2, h, true);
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
  return w;
}

// "RECENT  LIBRARY" between the side tabs, the selected book's section in a black pill.
// Falls back to the active word alone when both don't fit in `maxW`.
void drawSectionTabs(const GfxRenderer& r, const int cx, const int y, const int maxW, const bool hasLibrary,
                     const bool recentActive) {
  constexpr int pad = 8;
  constexpr int gap = 10;
  const auto style = EpdFontFamily::BOLD;
  const char* words[2] = {tr(STR_TINTA_RECENT), tr(STR_TINTA_LIBRARY)};
  const int active = recentActive ? 0 : 1;
  int widths[2] = {r.getTextWidth(SMALL_FONT_ID, words[0], style) + 2 * pad,
                   r.getTextWidth(SMALL_FONT_ID, words[1], style) + 2 * pad};
  bool show[2] = {true, hasLibrary};
  if (!hasLibrary || widths[0] + gap + widths[1] > maxW) show[1 - active] = false;
  if (widths[active] > maxW) return;
  const int total = (show[0] ? widths[0] : 0) + (show[0] && show[1] ? gap : 0) + (show[1] ? widths[1] : 0);
  const int h = r.getLineHeight(SMALL_FONT_ID) + 6;
  int x = cx - total / 2;
  for (int i = 0; i < 2; ++i) {
    if (!show[i]) continue;
    const bool on = i == active;
    if (on) r.fillRoundedRect(x, y, widths[i], h, h / 2, Color::Black);
    r.drawText(SMALL_FONT_ID, x + pad, y + 3, words[i], !on, style);
    x += widths[i] + gap;
  }
}

void drawDot(const GfxRenderer& r, const int cx, const int cy, const int d, const bool filled) {
  if (filled) {
    r.fillRoundedRect(cx - d / 2, cy - d / 2, d, d, d / 2, Color::Black);
  } else {
    r.drawRoundedRect(cx - d / 2, cy - d / 2, d, d, 2, d / 2, true);
  }
}

// Small downward arrow whose tip is at (cx, tipY): a 3 px stem over a 13 px head.
void drawPointer(const GfxRenderer& r, const int cx, const int tipY) {
  constexpr int headW = 13;
  constexpr int headH = 7;
  constexpr int stemW = 3;
  constexpr int stemH = 8;
  r.fillRect(cx - stemW / 2, tipY - headH - stemH, stemW, stemH + 1, true);
  const int xs[3] = {cx - headW / 2, cx + headW / 2, cx};
  const int ys[3] = {tipY - headH, tipY - headH, tipY};
  r.fillPolygon(xs, ys, 3, true);
}

void drawBoard(const GfxRenderer& r, const int x, const int y, const int w) {
  r.fillRectDither(x, y, w, 4, Color::DarkGray);
  r.fillRect(x, y + 4, w, kBoardH - 4, true);
}

// Progress row: bar plus "Read 45%" / "Finished" / "Not started".
void drawProgressRow(const GfxRenderer& r, const int x, const int y, const int w, const float progressPercent) {
  if (progressPercent < 0.0f) return;
  const int pct = std::clamp(static_cast<int>(progressPercent + 0.5f), 0, 100);
  char label[48];
  if (pct >= 100) {
    snprintf(label, sizeof(label), "%s", tr(STR_TINTA_FINISHED));
  } else if (pct == 0) {
    snprintf(label, sizeof(label), "%s", tr(STR_TINTA_NOT_STARTED));
  } else {
    snprintf(label, sizeof(label), tr(STR_TINTA_READ_PERCENT_FORMAT), pct);
  }
  const int labelW = r.getTextWidth(UI_10_FONT_ID, label, EpdFontFamily::BOLD);
  const int barW = std::max(40, w - labelW - 12);
  const int lineH = r.getLineHeight(UI_10_FONT_ID);
  const int barY = y + (lineH - 10) / 2;
  r.drawRoundedRect(x, barY, barW, 10, 2, 5, true);
  const int fill = (barW - 4) * pct / 100;
  if (fill > 0) r.fillRect(x + 2, barY + 2, fill, 6, true);
  r.drawText(UI_10_FONT_ID, x + w - labelW, y, label, true, EpdFontFamily::BOLD);
}

}  // namespace

// ---------------------------------------------------------------- Home shelf
void TintaTheme::drawRecentBookCover(GfxRenderer& renderer, const Rect rect, const std::vector<RecentBook>& recentBooks,
                                     const int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                     bool& /*bufferRestored*/, const std::function<bool()>& /*storeCoverBuffer*/,
                                     const BookReadingStats* /*stats*/, const float progressPercent,
                                     const GlobalReadingStats* /*globalStats*/,
                                     const char* /*currentChapterTitle*/) const {
  const GfxRenderer& r = renderer;
  // The shelf scrolls and the selected book turns face out, so the whole tile is redrawn every
  // time (no cover snapshot). coverRendered doubles as "first draw of this Home visit".
  const int n = std::min(static_cast<int>(recentBooks.size()), kMaxShelf);
  const bool onShelf = n > 0 && selectorIndex >= 0 && selectorIndex < n;
  if (!coverRendered) {
    coverSeed = esp_random() | 1u;
    coverRendered = true;
    if (!onShelf) shelfIndex = 0;
    windowStart = 0;
    lastPoseSelector = -1;
  }
  coverBufferStored = false;
  if (onShelf) shelfIndex = selectorIndex;
  if (shelfIndex >= n || shelfIndex < 0) shelfIndex = 0;

  // New pose each time the selected book changes, never the same one twice in a row.
  if (n == 0) {
    pose = tinta::DORMIDA;
  } else if (onShelf && selectorIndex != lastPoseSelector) {
    uint8_t next = static_cast<uint8_t>(esp_random() % tinta::POSE_COUNT);
    if (next == pose) next = static_cast<uint8_t>((pose + 1 + esp_random() % (tinta::POSE_COUNT - 1)) % tinta::POSE_COUNT);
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

  // Shelf items: only the selected book faces out, every other book shows its spine.
  std::array<Item, kMaxShelf> items;
  for (int i = 0; i < n; ++i) {
    Item& it = items[i];
    it.real = true;  // real cover when its thumbnail exists, invented otherwise
    it.cover = i == shelfIndex;
    if (it.cover) {
      it.w = kSelCoverW;
      it.h = kSelCoverH;
    } else {
      layoutSpine(r, recentBooks[i], it);
    }
  }
  // The row runs past both ends of the box and is clipped at its frame, like a shelf that keeps
  // going; only the selected book must be fully in view.
  struct Placement {
    std::array<int, kMaxShelf> x{};
    int first = 0;      // first drawn book (may be cut by the left edge)
    int last = -1;      // last drawn book (may be cut by the right edge)
    int lastFull = -1;  // last book fully in view
    bool selectedShown = false;
  };
  const int viewL = itemsX;
  const int viewR = itemsX + viewW;
  const int frameR = innerX + innerW;
  const auto needOf = [](const Item& it) { return it.w + (it.cover ? kShadow : 0); };
  // Spines stand almost touching; the face-out book keeps some air around it.
  const auto gapAfter = [&](const int i) {
    return (items[i].cover || (i + 1 < n && items[i + 1].cover)) ? kGap : kSpineGap;
  };
  const auto place = [&](const int start, const int startX, Placement& p) {
    p = Placement{};
    p.first = start;
    int x = startX;
    for (int i = start; i < n && x < frameR; ++i) {
      const int need = needOf(items[i]);
      p.x[i] = x;
      p.last = i;
      if (x + need <= viewR) {
        p.lastFull = i;
        if (i == shelfIndex) p.selectedShown = true;
      }
      x += need + gapAfter(i);
    }
    // Earlier books fill in leftwards, up to the frame.
    int right = startX;
    for (int i = start - 1; i >= 0 && right > innerX; --i) {
      right -= gapAfter(i);
      p.x[i] = right - needOf(items[i]);
      p.first = i;
      right = p.x[i];
    }
  };
  // Once the shelf has scrolled, the previous book peeks in on the left.
  constexpr int kPeek = 20;
  const auto startXFor = [&](const int start) { return viewL + (start > 0 ? kPeek : 0); };

  r.drawRoundedRect(boxX, boxY, boxW, kBoxH + kBoxBorder, kBoxBorder, 8, true, true, false, false, true);

  int selCenter = innerX + innerW / 2;  // where Tinta (or the selector dot) goes
  int selTop = bottom;
  if (n > 0) {
    // Keep the selection in view, then pull earlier books in while nothing leaves the right side.
    Placement pl;
    windowStart = std::clamp(windowStart, 0, n - 1);
    if (shelfIndex < windowStart) windowStart = shelfIndex;
    place(windowStart, startXFor(windowStart), pl);
    while (!pl.selectedShown && windowStart < shelfIndex) {
      ++windowStart;
      place(windowStart, startXFor(windowStart), pl);
    }
    while (windowStart > 0) {
      Placement trial;
      place(windowStart - 1, startXFor(windowStart - 1), trial);
      if (!trial.selectedShown || trial.lastFull < pl.lastFull) break;
      --windowStart;
      pl = trial;
    }
    // At the end of the shelf, slide the row right so it still reaches the right edge.
    if (windowStart > 0 && pl.lastFull == n - 1) {
      const int slack = viewR - (pl.x[n - 1] + needOf(items[n - 1]));
      if (slack > 0) place(windowStart, startXFor(windowStart) + slack, pl);
    }

    renderer.beginTextClip(innerX, innerY, innerW, bottom - innerY);
    for (int i = pl.first; i <= pl.last; ++i) {
      const Item& it = items[i];
      if (it.cover) {
        const int y = bottom - it.h;
        r.fillRectDither(pl.x[i] + kShadow, y + kShadow, it.w, it.h - kShadow, Color::DarkGray);
        if (!(it.real && drawRealCover(r, pl.x[i], y, it.w, it.h, recentBooks[i]))) {
          drawGenericCover(r, pl.x[i], y, it.w, it.h, recentBooks[i], coverSeed ^ hashText(recentBooks[i].path));
        }
      } else {
        drawSpine(r, pl.x[i], bottom, it, recentBooks[i]);
      }
    }
    renderer.endTextClip();
    selCenter = pl.x[shelfIndex] + items[shelfIndex].w / 2;
    selTop = bottom - items[shelfIndex].h;

    // Top row: side-button tabs in the corners, the selected book's section between them.
    const int tabY = innerY + kTabTop;
    int tabsW = 0;
    if (n > 1) {
      tabsW = std::max(drawSideTab(r, innerX, tabY, true, tr(STR_TINTA_PREVIOUS)),
                       drawSideTab(r, frameR, tabY, false, tr(STR_TINTA_NEXT)));
    }
    drawSectionTabs(r, innerX + innerW / 2, tabY, innerW - 2 * (tabsW + 10), n > kRecentSection,
                    shelfIndex < kRecentSection);
  } else {
    const int textY = innerY + 70;
    drawCentered(r, UI_12_FONT_ID, innerX + innerW / 2, textY, tr(STR_TINTA_EMPTY), true, EpdFontFamily::BOLD);
    drawCentered(r, UI_10_FONT_ID, innerX + innerW / 2, textY + r.getLineHeight(UI_12_FONT_ID) + 4,
                 tr(STR_TINTA_EMPTY_HINT), true);
  }

  // Tinta sits on the selected book (the simple variant points at it with an arrow); while the
  // menu has focus the marker is down there instead.
  if (plain) {
    if (onShelf) drawPointer(r, selCenter, selTop - kArrowGap);
  } else if (onShelf || n == 0) {
    const tinta::Sprite& s = tinta::POSES_V9[pose % tinta::POSE_COUNT];
    const int catW = scaled(s.w, kArtNum, kArtDen);
    const int catH = scaled(s.h, kArtNum, kArtDen);
    const int catX = std::max(innerX, std::min(selCenter - catW / 2, innerX + innerW - catW));
    drawSprite(r, s, catX, selTop + kCatOverlap - catH, kArtNum, kArtDen);
  }

  drawBoard(r, rect.x + 6, bottom, rect.width - 12);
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
      drawDot(r, x + pitch / 2, cy, current ? 12 : 8, current || i < kRecentSection);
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
  if (!sub.empty()) sub += " \xC2\xB7 ";
  sub += shelfIndex < kRecentSection ? tr(STR_TINTA_KIND_RECENT) : tr(STR_TINTA_KIND_LIBRARY);
  r.drawText(UI_10_FONT_ID, textX, y, r.truncatedText(UI_10_FONT_ID, sub.c_str(), textW).c_str(), true);
  y += r.getLineHeight(UI_10_FONT_ID) + 4;
  drawProgressRow(r, textX, y, textW, progressPercent);
}

// ---------------------------------------------------------------- menu row
void TintaTheme::drawButtonMenu(GfxRenderer& renderer, const Rect rect, const int buttonCount, const int selectedIndex,
                                const std::function<const char*(int index)>& buttonLabel,
                                const std::function<UIIcon(int index)>& rowIcon) const {
  const GfxRenderer& r = renderer;
  if (buttonCount <= 0) return;
  const int top = std::max(rect.y, rect.y + rect.height - kMenuBlockH);
  r.fillRect(rect.x, top, rect.width, 2, true);

  const int colW = (rect.width - 12) / buttonCount;
  const int iconY = top + 2 + 6;
  const int lineH = r.getLineHeight(SMALL_FONT_ID);
  for (int i = 0; i < buttonCount; ++i) {
    tinta::MenuArt art = tinta::SINCRONIZAR;
    switch (rowIcon ? rowIcon(i) : UIIcon::Book) {
      case UIIcon::Folder:
        art = tinta::ARCHIVOS;
        break;
      case UIIcon::Library:
      case UIIcon::Recent:
        art = tinta::BIBLIOTECA;
        break;
      case UIIcon::Transfer:
        art = tinta::TRANSFERIR;
        break;
      case UIIcon::Settings:
        art = tinta::AJUSTES;
        break;
      case UIIcon::Chart:
        art = tinta::ESTADISTICAS;
        break;
      case UIIcon::BookmarkIcon:
        art = tinta::MARCADORES;
        break;
      default:
        break;
    }
    const bool selected = i == selectedIndex;
    const int cx = rect.x + 6 + colW * i + colW / 2;
    if (plain) {
      // Same icon either way; a dot between the icon and its label marks the selection.
      drawSprite(r, tinta::ICONS[art], cx - kMenuIcon / 2, iconY, kArtNum, kArtDen);
      if (selected) drawDot(r, cx, iconY + kMenuIcon - 6, kMenuDot, true);
    } else {
      drawSprite(r, selected ? tinta::TILES_V9[art] : tinta::ICONS[art], cx - kMenuIcon / 2, iconY, kArtNum, kArtDen);
    }
  }

  // Only the selected entry is named (seven names don't fit under the icons), in a pill.
  if (selectedIndex >= 0 && selectedIndex < buttonCount && buttonLabel) {
    const char* label = buttonLabel(selectedIndex);
    if (label != nullptr && label[0] != '\0') {
      const std::string text = r.truncatedText(SMALL_FONT_ID, label, rect.width - 40, EpdFontFamily::BOLD);
      const int textW = r.getTextWidth(SMALL_FONT_ID, text.c_str(), EpdFontFamily::BOLD);
      const int pillW = textW + 18;
      const int cx = rect.x + 6 + colW * selectedIndex + colW / 2;
      const int pillX = std::clamp(cx - pillW / 2, rect.x + 4, rect.x + rect.width - 4 - pillW);
      const int pillY = iconY + kMenuIcon + 4;
      r.fillRoundedRect(pillX, pillY, pillW, kMenuLabelH, kMenuLabelH / 2, Color::Black);
      r.drawText(SMALL_FONT_ID, pillX + 9, pillY + (kMenuLabelH - lineH) / 2, text.c_str(), false,
                 EpdFontFamily::BOLD);
    }
  }
}

// ---------------------------------------------------------------- sleep screen
Rect TintaTheme::getSleepCoverRect(const GfxRenderer& renderer, const bool plain) {
  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getScreenHeight();
  // As tall as the screen allows: Tinta (and her "Zz") on top, title/author/progress underneath.
  // The art's highest ink is the big "z", kSleepInkTop below the top of the sprite.
  const int coverY = plain ? kSleepTop + kBoxBorder + 12
                           : kSleepTop + kBoxBorder + 8 - kSleepInkTop + 42 * kSleepArtScale - kCatOverlap;
  int h = std::max(0, screenH - coverY - kSleepInfoH);
  int w = h * 2 / 3;
  const int maxW = std::max(0, screenW - 2 * 48);
  if (w > maxW) {
    w = maxW;
    h = w * 3 / 2;
  }
  return Rect{(screenW - w) / 2, coverY, w, h};
}

void TintaTheme::drawSleepScreen(const GfxRenderer& renderer, const RecentBook& book, const std::string& coverPath,
                                 const float progressPercent) const {
  const GfxRenderer& r = renderer;
  r.clearScreen(0xFF);
  const int screenW = r.getScreenWidth();
  const Rect cover = getSleepCoverRect(r, plain);

  // Box and board, like the Home shelf.
  const int boxX = kBoxSide;
  const int boxW = screenW - 2 * kBoxSide;
  const int boxY = kSleepTop;
  const int bottom = cover.y + cover.height;
  r.drawRoundedRect(boxX, boxY, boxW, bottom - boxY + kBoxBorder, kBoxBorder, 8, true, true, false, false, true);

  // The last book, face out.
  fillBox(r, cover.x + kShadow, cover.y + kShadow, cover.width, cover.height - kShadow, Color::DarkGray);
  r.fillRect(cover.x, cover.y, cover.width, cover.height, false);
  if (drawThumb(r, coverPath, cover.x + 2, cover.y + 2, cover.width - 4, cover.height - 4)) {
    r.drawRect(cover.x, cover.y, cover.width, cover.height, 2, true);
  } else {
    drawGenericCover(r, cover.x, cover.y, cover.width, cover.height, book, hashText(book.path));
  }

  // Tinta asleep on top of it, with a big "Zz" (the simple variant shows the cover alone).
  if (!plain) {
    const tinta::Sprite& s = tinta::POSES_V9[tinta::DORMIDA];
    const int catW = s.w * kSleepArtScale;
    const int catH = s.h * kSleepArtScale;
    const int catX = cover.x + (cover.width - catW) / 2;
    const int catY = cover.y + kCatOverlap - catH;
    drawSprite(r, s, catX, catY, kSleepArtScale, 1);
    const int zX = std::min(catX + catW * 3 / 4, screenW - kBoxSide - 60);
    r.drawText(UI_12_FONT_ID, zX, catY + kSleepInkTop + 18, "Z", true, EpdFontFamily::BOLD);
    r.drawText(UI_12_FONT_ID, zX + 22, catY + kSleepInkTop, "z", true, EpdFontFamily::BOLD);
  }

  drawBoard(r, 6, bottom, screenW - 12);

  // Title, author and progress under the shelf.
  int y = bottom + kBoardH + 10;
  const int textX = 24;
  const int textW = screenW - 48;
  // One title line keeps the cover as big as possible.
  const std::string title =
      r.truncatedText(UI_12_FONT_ID, book.title.empty() ? "?" : book.title.c_str(), textW, EpdFontFamily::BOLD);
  drawCentered(r, UI_12_FONT_ID, screenW / 2, y, title, true, EpdFontFamily::BOLD);
  y += r.getLineHeight(UI_12_FONT_ID);
  if (!book.author.empty()) {
    drawCentered(r, UI_10_FONT_ID, screenW / 2, y, r.truncatedText(UI_10_FONT_ID, book.author.c_str(), textW), true);
    y += r.getLineHeight(UI_10_FONT_ID) + 6;
  }
  drawProgressRow(r, textX, y, textW, progressPercent);
}
