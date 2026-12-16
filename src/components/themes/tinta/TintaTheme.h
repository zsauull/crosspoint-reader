#pragma once

#include <cstdint>
#include <string>

#include "components/themes/lyra/LyraCarouselTheme.h"

class GfxRenderer;
struct RecentBook;

// Tinta: a bookshelf Home with an original pixel-art Siamese cat as the selector.
// Every other screen keeps the Lyra Carousel styling it inherits.
namespace TintaMetrics {
constexpr ThemeMetrics makeValues() {
  ThemeMetrics v = LyraCarouselMetrics::values;
  v.homeTopPadding = 56;
  v.homeCoverHeight = 270;
  // Shelf + book info; the menu row is anchored to the bottom by drawButtonMenu.
  v.homeCoverTileHeight = 580;
  // Every recent book goes on the shelf: the newest face out, the rest show their spine.
  v.homeRecentBooksCount = 18;  // upper bound; Settings > Display picks how many
  v.homeMenuTopOffset = 0;
  return v;
}

constexpr ThemeMetrics values = makeValues();
}  // namespace TintaMetrics

class TintaTheme : public LyraCarouselTheme {
 public:
  // plain = "Tinta Simple": the same shelf and menus with a dot as the selector instead of the cat.
  explicit TintaTheme(bool plain = false) : plain(plain) {}

  // Only the selected book faces out; every other book shows its spine.
  // kSelCoverH is capped by the tallest cat pose fitting under the side tabs.
  static constexpr int kSelCoverW = 180;
  static constexpr int kSelCoverH = 270;
  // Real cover thumbnails fill the book inside its 2 px frame, at exact size (no rescaling).
  static constexpr int kSelThumbW = kSelCoverW - 4;
  static constexpr int kSelThumbH = kSelCoverH - 4;
  // Every book turns out its real cover when selected (an invented one if it has none).
  // The 4 newest form the "Recent" section of the shelf, the rest the "Library" section.
  static constexpr int kRecentSection = 4;

  // Where the sleep screen puts the last book's cover (thumbnail is generated at this size).
  static Rect getSleepCoverRect(const GfxRenderer& renderer, bool plain);

  void drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                           int selectorIndex, bool& coverRendered, bool& coverBufferStored, bool& bufferRestored,
                           const std::function<bool()>& storeCoverBuffer, const BookReadingStats* stats = nullptr,
                           float progressPercent = -1.0f, const GlobalReadingStats* globalStats = nullptr,
                           const char* currentChapterTitle = nullptr) const override;
  void drawButtonMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int selectedIndex,
                      const std::function<const char*(int index)>& buttonLabel,
                      const std::function<UIIcon(int index)>& rowIcon) const override;

  // Sleep screen: the last book face out on the shelf with Tinta asleep on top.
  // coverPath is the prepared thumbnail (may be empty: an invented cover is drawn).
  void drawSleepScreen(const GfxRenderer& renderer, const RecentBook& book, const std::string& coverPath,
                       float progressPercent) const;

 private:
  const bool plain;
  // Home state that survives redraws (the theme object outlives each Home visit).
  mutable int shelfIndex = 0;         // book shown as selected, also while the menu has focus
  mutable int windowStart = 0;        // first shelf item on screen
  mutable int lastPoseSelector = -1;  // selection the current pose was dealt for
  mutable uint8_t pose = 0;           // current Tinta pose
  mutable uint32_t coverSeed = 1;     // invented covers change on every Home visit
};
