#pragma once
// Draws a token as a plain, generic card for the label printer: black on white,
// as wide as the paper allows. 384 dots is 48 mm at the printer's 203 dots per inch.
#include <LovyanGFX.hpp>

#include "tokens.h"

namespace tokencard {

constexpr int WIDTH = 384;
constexpr int HEIGHT = 536;  // a card's 63 x 88 mm shape at that width
constexpr int ROW_BYTES = WIDTH / 8;

// Makes `card` a WIDTH x HEIGHT one-bit picture where a set bit is a black dot,
// ready to send to the printer. Returns false if there isn't enough memory.
bool render(LGFX_Sprite& card, const tokens::Entry& token);

}  // namespace tokencard
