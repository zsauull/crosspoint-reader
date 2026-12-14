#pragma once

#include <cstdint>

// Pixel art for the Tinta home theme (original mascot, CrossPoint fork).
namespace tinta {

struct Sprite {
  uint8_t w;
  uint8_t h;
  const char* px;  // row-major, one char per pixel: . K D L W
};

enum Pose : uint8_t { SENTADA, LEYENDO, SALUDANDO, DORMIDA, ACOSTADA, SORPRENDIDA, ASOMADA, POSE_COUNT };
enum MenuArt : uint8_t { ARCHIVOS, RECIENTES, TRANSFERIR, SINCRONIZAR, AJUSTES, MENU_ART_COUNT };

extern const Sprite POSES[POSE_COUNT];
extern const Sprite TILES[MENU_ART_COUNT];  // selected menu entry: Tinta playing with the icon
extern const Sprite ICONS[MENU_ART_COUNT];  // unselected menu entry: icon only

}  // namespace tinta
