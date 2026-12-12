#include "xcore/Font.h"

#include <cstring>

namespace xcore {

namespace {
constexpr uint32_t kReplacement = 0xFFFD;
}

const Glyph& Font::glyph(uint32_t cp) const {
  // Generated fonts start with the contiguous printable-ASCII block (checked in
  // tests/host), which makes the common case a direct index.
  if (cp >= 0x20 && cp <= 0x7E) {
    const Glyph& g = glyphs[cp - 0x20];
    if (g.codepoint == cp) return g;
  }
  int lo = 0;
  int hi = static_cast<int>(glyphCount) - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    const uint32_t c = glyphs[mid].codepoint;
    if (c == cp) return glyphs[mid];
    if (c < cp) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (cp != kReplacement) return glyph(kReplacement);
  return glyphs[glyphCount - 1];  // unreachable for generated fonts; keeps the contract "never null"
}

int Font::textWidth(const char* text, size_t len) const {
  int w = 0;
  size_t i = 0;
  while (i < len) w += advance(utf8Next(text, len, i));
  return w;
}

int Font::textWidth(const char* cstr) const { return textWidth(cstr, std::strlen(cstr)); }

size_t utf8Len(const char* text, size_t len, size_t i) {
  const auto b0 = static_cast<uint8_t>(text[i]);
  size_t n;
  if (b0 < 0x80) {
    return 1;
  } else if ((b0 & 0xE0) == 0xC0 && b0 >= 0xC2) {
    n = 2;
  } else if ((b0 & 0xF0) == 0xE0) {
    n = 3;
  } else if ((b0 & 0xF8) == 0xF0 && b0 <= 0xF4) {
    n = 4;
  } else {
    return 1;  // stray continuation byte or invalid lead
  }
  if (i + n > len) return 1;  // truncated sequence
  for (size_t k = 1; k < n; ++k) {
    if ((static_cast<uint8_t>(text[i + k]) & 0xC0) != 0x80) return 1;
  }
  return n;
}

uint32_t utf8Next(const char* text, size_t len, size_t& i) {
  const size_t n = utf8Len(text, len, i);
  const auto b0 = static_cast<uint8_t>(text[i]);
  uint32_t cp;
  if (n == 1) {
    cp = b0 < 0x80 ? b0 : kReplacement;
  } else if (n == 2) {
    cp = (b0 & 0x1Fu) << 6 | (static_cast<uint8_t>(text[i + 1]) & 0x3Fu);
  } else if (n == 3) {
    cp = (b0 & 0x0Fu) << 12 | (static_cast<uint8_t>(text[i + 1]) & 0x3Fu) << 6 |
         (static_cast<uint8_t>(text[i + 2]) & 0x3Fu);
  } else {
    cp = (b0 & 0x07u) << 18 | (static_cast<uint8_t>(text[i + 1]) & 0x3Fu) << 12 |
         (static_cast<uint8_t>(text[i + 2]) & 0x3Fu) << 6 | (static_cast<uint8_t>(text[i + 3]) & 0x3Fu);
  }
  i += n;
  return cp;
}

size_t utf8Put(uint32_t cp, char* out) {
  if (cp < 0x80) {
    out[0] = static_cast<char>(cp);
    return 1;
  }
  if (cp < 0x800) {
    out[0] = static_cast<char>(0xC0 | (cp >> 6));
    out[1] = static_cast<char>(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = static_cast<char>(0xE0 | (cp >> 12));
    out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[2] = static_cast<char>(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = static_cast<char>(0xF0 | (cp >> 18));
  out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
  out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
  out[3] = static_cast<char>(0x80 | (cp & 0x3F));
  return 4;
}

size_t utf8Prev(const char* text, size_t i) {
  // Step back over at most three continuation bytes, then confirm that the lead
  // found there really spans up to i; if not, the byte before i stands alone.
  size_t j = i - 1;
  int steps = 0;
  while (j > 0 && steps < 3 && (static_cast<uint8_t>(text[j]) & 0xC0) == 0x80) {
    --j;
    ++steps;
  }
  if (j + utf8Len(text, i, j) == i) return j;
  return i - 1;
}

}  // namespace xcore
