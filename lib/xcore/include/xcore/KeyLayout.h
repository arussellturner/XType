// Keyboard layouts: what each key types in each country's arrangement of the
// keys (US English, French AZERTY, German QWERTZ, ...).
//
// A keyboard only ever reports which key is down, by its place on the board;
// what that key types is decided here. The tables are generated from the
// layouts Windows ships (tools/layoutgen.py), which are what is printed on the
// keys of PC keyboards sold in each country.
#pragma once
#include <cstddef>
#include <cstdint>

namespace xcore {

// Rows of a layout's table: one for each character key. HID usages 0x04..0x38
// in order, then two keys only some keyboards have: the one beside the left
// Shift of ISO (European) keyboards, 0x64, and the extra one of Brazilian
// keyboards, 0x87.
inline constexpr int kLayoutKeyCount = 55;
// The row for a HID usage; -1 when it is not a character key.
int layoutKeyIndex(uint8_t usage);

// Columns of a layout's table: what is held along with the key.
enum KeyLevel : uint8_t {
  kLevelBase = 0,
  kLevelShift,
  kLevelCaps,       // Caps Lock on
  kLevelCapsShift,  // Caps Lock on, and Shift
  kLevelAltGr,      // AltGr (Right Alt)
  kLevelAltGrShift,
};
inline constexpr int kKeyLevels = 6;

struct KeyLayout {
  const char* id;    // kept in the settings file: "us", "fr", ...
  const char* name;  // shown in the menu
  // What each key types at each level: a Unicode code point; 0 for nothing; or
  // a dead key (isDeadKey), which types nothing itself and puts its accent on
  // the letter typed next.
  const uint16_t (*keys)[kKeyLevels];
  // The layout has an AltGr level: Right Alt is then a third level beside
  // Shift, and not an Alt key.
  bool altGr;
};

struct DeadCombo {
  uint16_t dead;
  uint16_t base;
  uint16_t result;
};

int keyLayoutCount();
// Layout 0 is US English, the default. Out of range gives layout 0.
const KeyLayout& keyLayout(int index);
// -1 when there is no layout of that id.
int keyLayoutIndex(const char* id);

inline constexpr uint16_t kDeadKeyFirst = 0xE000;  // dead keys are written as this plus their number
inline bool isDeadKey(uint16_t cell) { return cell >= kDeadKeyFirst && cell < kDeadKeyFirst + 0x100; }
// What a dead key types when no letter takes its accent: the accent on its
// own ("^"). 0 when it has nothing to type.
uint16_t deadKeySpacing(uint16_t dead);
// What a dead key and the character typed after it make ("^" then "e": "ê");
// 0 when that character takes no such accent.
uint16_t deadKeyCompose(uint16_t dead, uint16_t base);

// The plain letters an accented Latin letter is written with where only plain
// letters are kept (the names of notes): "e" for "é", "ss" for "ß". Writes up
// to two characters to out and returns how many; ASCII is returned as it is,
// and 0 for a character that has no plain form.
size_t asciiFold(uint32_t cp, char out[2]);

}  // namespace xcore
