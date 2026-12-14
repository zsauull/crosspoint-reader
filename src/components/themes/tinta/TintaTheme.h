#pragma once

#include <cstdint>
#include <string>

#include "components/themes/lyra/LyraTheme.h"

class GfxRenderer;

// Tinta: a bookshelf home with an original pixel-art Siamese cat as the selector.
// Every other screen keeps Lyra styling; only the home is redrawn.
namespace TintaMetrics {
constexpr ThemeMetrics values = [] {
  ThemeMetrics v = LyraMetrics::values;
  v.homeCoverHeight = 168;
  // Shelf + book info. The menu row is anchored to the bottom by drawButtonMenu.
  v.homeCoverTileHeight = 560;
  // Every recent book goes on the shelf: the 4 newest face out, the rest show their spine.
  v.homeRecentBooksCount = 10;
  v.homeMenuTopOffset = 0;
  return v;
}();
}  // namespace TintaMetrics

class TintaTheme : public LyraTheme {
 public:
  void drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                           const int selectorIndex, bool& coverRendered, bool& coverBufferStored, bool& bufferRestored,
                           std::function<bool()> storeCoverBuffer, int progress) const override;
  void drawButtonMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int selectedIndex,
                      const std::function<std::string(int index)>& buttonLabel,
                      const std::function<UIIcon(int index)>& rowIcon) const override;
  int homeCoverThumbHeight(const GfxRenderer& renderer) const override;
  bool homeShelfNavigation() const override { return true; }

 private:
  // Home screen state that survives between redraws (the theme object outlives each HomeActivity).
  mutable int shelfIndex = 0;          // book the shelf shows as selected, also while the menu has focus
  mutable int lastPoseSelector = -1;   // selection the current pose was drawn for
  mutable uint8_t pose = 0;            // current Tinta pose
  mutable uint32_t coverSeed = 1;      // regenerated each time the home is entered
  mutable std::string progressPath;    // book whose progress is cached below
  mutable int progressValue = -1;
};
