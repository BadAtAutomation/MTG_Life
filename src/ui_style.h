#pragma once
// Colors and sizes shared by the screen code.
#include <stdint.h>

#include "game.h"

namespace ui {

constexpr uint32_t WHITE = 0xFFFFFFu;
constexpr uint32_t BLACK = 0x000000u;
constexpr uint32_t GREY = 0x303030u;
constexpr uint32_t YELLOW = 0xFFD040u;
constexpr uint32_t RED = 0xFF6060u;

constexpr uint32_t PLAYER_COLORS[game::MAX_PLAYERS] = {
    0x8C2A2Au, 0x1F4E8Cu, 0x1F6B3Au, 0x6A2F85u, 0x8A5A12u, 0x146C72u};

// The button along the bottom of many screens.
constexpr int FOOT_Y = 202, FOOT_H = 32;

}  // namespace ui
