#pragma once
// Checking and converting deck data. Needs only ArduinoJson.
//
// A stored deck looks like:
//   {"name":"...","commanders":["..."],"source":"paste","url":"https://...",
//    "count":100,"cards":[[1,"Sol Ring"], ...]}
#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

namespace decks {

constexpr int MAX_ENTRIES = 300;  // different cards in one deck
constexpr size_t MAX_NAME = 80;
constexpr size_t MAX_URL = 200;

inline void copyText(char* out, size_t space, const char* in) {
    size_t n = 0;
    for (; in && *in && n + 1 < space; in++) {
        if (static_cast<unsigned char>(*in) >= 32) out[n++] = *in;
    }
    // Don't leave half of a multi-byte character at the end.
    if (in && *in) {
        while (n && (static_cast<unsigned char>(out[n - 1]) & 0xC0) == 0x80) n--;
        if (n && (static_cast<unsigned char>(out[n - 1]) & 0x80)) n--;
    }
    out[n] = 0;
}

// The short name shown on the board: the first commander up to its comma,
// otherwise the deck's name. Only plain characters the screen font has.
inline void shortLabel(JsonObjectConst deck, char* out, size_t space) {
    const char* text = deck["commanders"][0] | "";
    if (!*text) text = deck["name"] | "";
    size_t n = 0;
    for (; *text && *text != ',' && n + 1 < space; text++) {
        const unsigned char c = *text;
        if (c >= 32 && c <= 126 && c != '"' && c != '\\') out[n++] = c;
        else if ((c & 0xC0) == 0xC0) out[n++] = '?';  // one mark per odd character
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

// Copies the allowed fields of an untrusted deck into `out`. Returns nullptr on
// success, otherwise what was wrong.
inline const char* clean(JsonObjectConst in, JsonDocument& out) {
    char text[MAX_URL + 1];
    out.clear();
    copyText(text, MAX_NAME, in["name"] | "");
    if (!text[0]) return "The deck needs a name";
    out["name"] = text;
    JsonArray commanders = out["commanders"].to<JsonArray>();
    for (JsonVariantConst c : in["commanders"].as<JsonArrayConst>()) {
        copyText(text, MAX_NAME, c | "");
        if (text[0] && commanders.size() < 2) commanders.add(text);
    }
    copyText(text, 24, in["source"] | "manual");
    out["source"] = text;
    copyText(text, sizeof(text), in["url"] | "");
    // Anything but a web address could run script when shown as a link.
    const bool web = !strncmp(text, "https://", 8) || !strncmp(text, "http://", 7);
    out["url"] = web ? text : "";
    JsonArray cards = out["cards"].to<JsonArray>();
    int total = 0;
    for (JsonVariantConst card : in["cards"].as<JsonArrayConst>()) {
        const int quantity = card[0] | 0;
        copyText(text, MAX_NAME, card[1] | "");
        if (quantity < 1 || quantity > 999 || !text[0]) continue;
        if (cards.size() >= MAX_ENTRIES) return "The deck list is too long";
        JsonArray entry = cards.add<JsonArray>();
        entry.add(quantity);
        entry.add(text);
        total += quantity;
    }
    out["count"] = total;
    return nullptr;
}

// Keeps only the parts of Archidekt's reply that are used, to save memory.
inline void archidektFilter(JsonDocument& filter) {
    filter["name"] = true;
    filter["categories"][0]["name"] = true;
    filter["categories"][0]["includedInDeck"] = true;
    filter["cards"][0]["quantity"] = true;
    filter["cards"][0]["categories"] = true;
    filter["cards"][0]["deletedAt"] = true;
    filter["cards"][0]["card"]["oracleCard"]["name"] = true;
}

// A card counts unless its first category is left out of the deck (such as a
// maybeboard). Cards in the "Commander" category are the commanders.
inline const char* fromArchidekt(JsonObjectConst in, const char* url, JsonDocument& out) {
    if (!in["cards"].is<JsonArrayConst>()) return "Archidekt sent no card list";
    JsonDocument draft;
    draft["name"] = in["name"] | "Archidekt deck";
    draft["source"] = "archidekt";
    draft["url"] = url;
    JsonArray commanders = draft["commanders"].to<JsonArray>();
    JsonArray cards = draft["cards"].to<JsonArray>();
    for (JsonObjectConst entry : in["cards"].as<JsonArrayConst>()) {
        const char* name = entry["card"]["oracleCard"]["name"] | "";
        if (!*name || !entry["deletedAt"].isNull()) continue;
        const char* first = entry["categories"][0] | "";
        bool included = true;
        for (JsonObjectConst category : in["categories"].as<JsonArrayConst>()) {
            if (!strcmp(category["name"] | "", first)) {
                included = category["includedInDeck"] | true;
            }
        }
        if (!included) continue;
        bool commander = false;
        for (JsonVariantConst c : entry["categories"].as<JsonArrayConst>()) {
            if (!strcmp(c | "", "Commander")) commander = true;
        }
        if (commander) commanders.add(name);
        JsonArray card = cards.add<JsonArray>();
        card.add(entry["quantity"] | 1);
        card.add(name);
    }
    if (!cards.size()) return "That deck has no cards";
    return clean(draft.as<JsonObjectConst>(), out);
}

// The deck number in an Archidekt link, or 0. Only digits are ever used to
// build the address that gets fetched.
inline long archidektId(const char* url) {
    const char* at = strstr(url, "archidekt.com/decks/");
    if (!at) at = strstr(url, "archidekt.com/api/decks/");
    if (!at) return 0;
    at = strstr(at, "decks/") + 6;
    long id = 0;
    int digits = 0;
    while (*at >= '0' && *at <= '9' && digits < 10) {
        id = id * 10 + (*at++ - '0');
        digits++;
    }
    if (*at && *at != '/' && *at != '?' && *at != '#') return 0;
    return id;
}

}  // namespace decks
