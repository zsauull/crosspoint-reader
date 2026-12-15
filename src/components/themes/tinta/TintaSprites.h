#pragma once

#include <cstdint>

// Pixel art for the Tinta home themes (original mascot): the Ronda 9 cat and the menu icons.
namespace tinta {

struct Sprite {
  uint8_t w;
  uint8_t h;
  const char* px;  // row-major, one char per pixel: . K D L W
};

enum Pose : uint8_t { SENTADA, LEYENDO, SALUDANDO, DORMIDA, ACOSTADA, SORPRENDIDA, ASOMADA, POSE_COUNT };
enum MenuArt : uint8_t { ARCHIVOS, BIBLIOTECA, TRANSFERIR, SINCRONIZAR, AJUSTES, ESTADISTICAS, MARCADORES, MENU_ART_COUNT };

extern const Sprite POSES_V9[POSE_COUNT];
extern const Sprite TILES_V9[MENU_ART_COUNT];   // selected menu entry: Tinta playing with the icon
extern const Sprite ICONS[MENU_ART_COUNT];      // unselected menu entry: icon only

}  // namespace tinta
