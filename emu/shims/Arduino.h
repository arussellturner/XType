// Arduino compatibility shim for compiling XType firmware into WebAssembly.
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

class String : public std::string {
 public:
  String() = default;
  String(const char* s) : std::string(s ? s : "") {}
  String(const std::string& s) : std::string(s) {}
  bool isEmpty() const { return empty(); }
};

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);

inline size_t emu_strlcpy(char* dst, const char* src, size_t size) {
  if (!src) {
    if (size > 0 && dst) dst[0] = '\0';
    return 0;
  }
  const size_t n = std::strlen(src);
  if (size > 0 && dst) {
    const size_t copy = n < size - 1 ? n : size - 1;
    std::memcpy(dst, src, copy);
    dst[copy] = '\0';
  }
  return n;
}
#ifndef strlcpy
#define strlcpy emu_strlcpy
#endif

struct EmuSerial {
  void print(const char* s) const;
  void println(const char* s = "") const;
  int printf(const char* fmt, ...) const;
};
extern EmuSerial Serial;

inline uint32_t uxTaskGetStackHighWaterMark(void*) { return 65536; }
