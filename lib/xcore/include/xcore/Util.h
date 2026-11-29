// Small portable helpers: note names, CRC32, URL encoding.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace xcore {

inline constexpr size_t kMaxNoteNameLen = 60;

// Turns typed text into a safe file name (without extension): keeps letters,
// digits, spaces and a few punctuation marks, drops everything else (path
// separators, control characters, non-ASCII), collapses runs of spaces, and trims
// leading/trailing spaces and dots. Returns "" if nothing usable remains.
std::string sanitizeNoteName(const std::string& raw);

// Incremental CRC-32 (IEEE). Start with crc = 0.
uint32_t crc32Update(uint32_t crc, const void* data, size_t len);

// application/x-www-form-urlencoded encoding of a value.
std::string urlEncode(const std::string& value);

// Case-insensitive ASCII comparison for sorting note names; ties break by bytes.
bool nameLess(const std::string& a, const std::string& b);

}  // namespace xcore
