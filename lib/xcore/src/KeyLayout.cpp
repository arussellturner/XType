#include "xcore/KeyLayout.h"

#include <cstring>

namespace xcore {

// Generated tables (KeyLayoutData.cpp).
extern const KeyLayout kKeyLayouts[];
extern const int kKeyLayoutCount;
extern const uint16_t kDeadSpacing[];
extern const int kDeadKeyCount;
extern const DeadCombo kDeadCombos[];
extern const int kDeadComboCount;

int layoutKeyIndex(uint8_t usage) {
  if (usage >= 0x04 && usage <= 0x38) return usage - 0x04;
  if (usage == 0x64) return 0x38 - 0x04 + 1;
  if (usage == 0x87) return 0x38 - 0x04 + 2;
  return -1;
}

int keyLayoutCount() { return kKeyLayoutCount; }

const KeyLayout& keyLayout(int index) {
  return kKeyLayouts[(index >= 0 && index < kKeyLayoutCount) ? index : 0];
}

int keyLayoutIndex(const char* id) {
  if (!id) return -1;
  for (int i = 0; i < kKeyLayoutCount; ++i) {
    if (std::strcmp(kKeyLayouts[i].id, id) == 0) return i;
  }
  return -1;
}

uint16_t deadKeySpacing(uint16_t dead) {
  if (!isDeadKey(dead)) return 0;
  const int n = dead - kDeadKeyFirst;
  return n < kDeadKeyCount ? kDeadSpacing[n] : 0;
}

uint16_t deadKeyCompose(uint16_t dead, uint16_t base) {
  // Sorted by dead key, then by the letter.
  int lo = 0;
  int hi = kDeadComboCount - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    const DeadCombo& c = kDeadCombos[mid];
    if (c.dead == dead && c.base == base) return c.result;
    if (c.dead < dead || (c.dead == dead && c.base < base)) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return 0;
}

size_t asciiFold(uint32_t cp, char out[2]) {
  if (cp < 0x80) {
    out[0] = static_cast<char>(cp);
    return 1;
  }
  // Latin-1 letters, U+00C0..U+00FF; '?' marks the ones written with two
  // letters, ' ' the two signs among them.
  static const char kLatin1[] = "AAAAAA?CEEEEIIIIDNOOOOO OUUUUY??aaaaaa?ceeeeiiiidnooooo ouuuuy?y";
  // Latin Extended-A, U+0100..U+017F.
  static const char kExtA[] =
      "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi??JjKkkLlLlLlLlLlNnNnNnnNnOoOoOo??RrRrRrSsSsSsSsTtTtTt"
      "UuUuUuUuUuUuWwYyYZzZzZzs";
  static_assert(sizeof(kLatin1) == 64 + 1, "one entry for each of U+00C0..U+00FF");
  static_assert(sizeof(kExtA) == 128 + 1, "one entry for each of U+0100..U+017F");
  auto two = [&](const char* s) {
    out[0] = s[0];
    out[1] = s[1];
    return static_cast<size_t>(2);
  };
  char c = 0;
  if (cp >= 0xC0 && cp <= 0xFF) {
    switch (cp) {
      case 0xC6:
        return two("AE");
      case 0xDE:
        return two("Th");
      case 0xDF:
        return two("ss");
      case 0xE6:
        return two("ae");
      case 0xFE:
        return two("th");
      default:
        c = kLatin1[cp - 0xC0];
        break;
    }
  } else if (cp >= 0x100 && cp <= 0x17F) {
    switch (cp) {
      case 0x132:
        return two("IJ");
      case 0x133:
        return two("ij");
      case 0x152:
        return two("OE");
      case 0x153:
        return two("oe");
      default:
        c = kExtA[cp - 0x100];
        break;
    }
  } else if (cp >= 0x218 && cp <= 0x21B) {
    c = "SsTt"[cp - 0x218];  // Romanian S and T with comma below
  }
  if (c == 0 || c == ' ' || c == '?') return 0;
  out[0] = c;
  return 1;
}

}  // namespace xcore
