#include "tokencard.h"

#include <Arduino.h>

namespace tokencard {
namespace {

constexpr int WHITE_DOT = 0, BLACK_DOT = 1;  // palette entries
constexpr int MARGIN = 14;

// Breaks text into lines that fit `width`, keeping the writer's line breaks.
// Returns the number of lines, up to `most`; lines are written into `out`.
int wrap(LGFX_Sprite& g, const String& text, int width, String* out, int most) {
    int lines = 0;
    int start = 0;
    while (start <= static_cast<int>(text.length()) && lines < most) {
        int end = text.indexOf('\n', start);
        if (end < 0) end = text.length();
        String paragraph = text.substring(start, end);
        start = end + 1;
        String line;
        int at = 0;
        if (paragraph.length() == 0) {
            out[lines++] = "";
            continue;
        }
        while (at < static_cast<int>(paragraph.length()) && lines < most) {
            int space = paragraph.indexOf(' ', at);
            if (space < 0) space = paragraph.length();
            const String word = paragraph.substring(at, space);
            const String tryLine = line.length() ? line + " " + word : word;
            if (line.length() && g.textWidth(tryLine) > width) {
                out[lines++] = line;
                line = word;
            } else {
                line = tryLine;
            }
            at = space + 1;
        }
        if (line.length() && lines < most) out[lines++] = line;
    }
    return lines;
}

// Shortens a line with ".." until it fits.
String fit(LGFX_Sprite& g, String s, int width) {
    if (g.textWidth(s) <= width) return s;
    while (s.length() > 2 && g.textWidth(s + "..") > width) s.remove(s.length() - 1);
    return s + "..";
}

void frame(LGFX_Sprite& g, int x, int y, int w, int h, int radius, int thickness) {
    for (int i = 0; i < thickness; i++) {
        g.drawRoundRect(x + i, y + i, w - 2 * i, h - 2 * i, radius, BLACK_DOT);
    }
}

constexpr int MAX_LINES = 40;

}  // namespace

bool render(LGFX_Sprite& card, const tokens::Entry& token) {
    card.setPsram(true);
    card.setColorDepth(1);
    if (!card.createSprite(WIDTH, HEIGHT)) return false;
    card.createPalette();
    card.setPaletteColor(WHITE_DOT, 255, 255, 255);
    card.setPaletteColor(BLACK_DOT, 0, 0, 0);
    card.fillScreen(WHITE_DOT);
    card.setTextDatum(lgfx::top_left);
    card.setTextColor(BLACK_DOT, WHITE_DOT);

    frame(card, 2, 2, WIDTH - 4, HEIGHT - 4, 22, 4);

    // Name: as large as fits on one line.
    const int inner = WIDTH - 2 * MARGIN;
    frame(card, MARGIN, 14, inner, 54, 10, 2);
    const lgfx::IFont* nameFonts[] = {&fonts::FreeSansBold18pt7b, &fonts::FreeSansBold12pt7b,
                                      &fonts::FreeSansBold9pt7b};
    String name = token.name;
    for (const lgfx::IFont* font : nameFonts) {
        card.setFont(font);
        if (card.textWidth(name) <= inner - 16 || font == nameFonts[2]) break;
    }
    name = fit(card, name, inner - 16);
    card.setTextDatum(lgfx::middle_center);
    card.drawString(name, WIDTH / 2, 41);

    // Type line.
    frame(card, MARGIN, 76, inner, 38, 8, 2);
    card.setFont(&fonts::FreeSans12pt7b);
    String type = token.type;
    if (card.textWidth(type) > inner - 16) card.setFont(&fonts::FreeSans9pt7b);
    card.drawString(fit(card, type, inner - 16), WIDTH / 2, 95);

    // Rules text, as large as the box allows.
    const int boxTop = 122, boxHeight = 322, pad = 10;
    frame(card, MARGIN, boxTop, inner, boxHeight, 8, 2);
    String text = token.text;
    if (!text.length()) text = "";
    // Mana symbols stay as written, like {T} and {2}.
    struct Size {
        const lgfx::IFont* font;
        int lineHeight;
    };
    const Size sizes[] = {{&fonts::FreeSans18pt7b, 34}, {&fonts::FreeSans12pt7b, 24},
                          {&fonts::FreeSans9pt7b, 18}};
    static String lines[MAX_LINES];
    int count = 0, chosen = 2;
    for (int s = 0; s < 3; s++) {
        card.setFont(sizes[s].font);
        count = wrap(card, text, inner - 2 * pad, lines, MAX_LINES);
        if (count * sizes[s].lineHeight <= boxHeight - 2 * pad) {
            chosen = s;
            break;
        }
    }
    card.setFont(sizes[chosen].font);
    card.setTextDatum(lgfx::top_left);
    const int usable = (boxHeight - 2 * pad) / sizes[chosen].lineHeight;
    for (int i = 0; i < count && i < usable; i++) {
        card.drawString(lines[i], MARGIN + pad, boxTop + pad + i * sizes[chosen].lineHeight);
    }

    // Bottom row: colour marks and the word TOKEN on the left, power and toughness on the right.
    const int rowTop = 452, rowHeight = 70;
    card.setTextDatum(lgfx::middle_center);
    int x = MARGIN + 22;
    card.setFont(&fonts::FreeSansBold12pt7b);
    for (const char* c = token.colors; *c; c++) {
        const char letter[2] = {*c, 0};
        card.fillCircle(x, rowTop + rowHeight / 2, 19, BLACK_DOT);
        card.setTextColor(WHITE_DOT, BLACK_DOT);
        card.drawString(letter, x, rowTop + rowHeight / 2 + 1);
        x += 44;
    }
    card.setTextColor(BLACK_DOT, WHITE_DOT);
    if (!token.colors[0]) x = MARGIN;
    card.setFont(&fonts::FreeSansBold12pt7b);
    card.setTextDatum(lgfx::middle_left);
    card.drawString("TOKEN", x - (token.colors[0] ? 14 : 0) + 8, rowTop + rowHeight / 2);

    if (token.power[0]) {
        frame(card, WIDTH - MARGIN - 112, rowTop + 6, 112, rowHeight - 12, 10, 3);
        card.setFont(&fonts::FreeSansBold18pt7b);
        card.setTextDatum(lgfx::middle_center);
        card.drawString(token.power, WIDTH - MARGIN - 56, rowTop + rowHeight / 2);
    }
    return true;
}

}  // namespace tokencard
