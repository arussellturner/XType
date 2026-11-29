// Gap buffer holding one note as UTF-8 bytes, stored in fixed-size blocks.
//
// The ESP32-C3's heap is small and fragments once Wi-Fi has run, so the text is
// never one large allocation: it lives in 4 KB blocks that are taken as the note
// grows. Logically it is still a single gap buffer; offsets are byte offsets
// into the text. An insert that would exceed the size limit, or for which no
// further block can be had, is refused (returns false) and changes nothing.
#pragma once
#include <cstddef>
#include <cstdint>

namespace xcore {

class TextBuffer {
 public:
  static constexpr size_t kBlockSize = 4096;
  static constexpr size_t kMaxBlocks = 16;  // 64 KB
  static constexpr size_t kMaxCapacity = kBlockSize * kMaxBlocks;

  // Asked before each new block is allocated; return false to refuse (used on
  // the device to keep a reserve of free heap).
  using GrowGuard = bool (*)();

  TextBuffer() = default;
  ~TextBuffer();
  TextBuffer(const TextBuffer&) = delete;
  TextBuffer& operator=(const TextBuffer&) = delete;

  // Empties the buffer and sets the largest size the text may reach (clamped to
  // kMaxCapacity). No memory is taken until text is inserted. False if capacity is 0.
  bool allocate(size_t capacity);
  // Frees every block; the buffer is unusable (capacity 0) until allocate().
  void release();
  void setGrowGuard(GrowGuard guard) { guard_ = guard; }

  size_t size() const { return size_; }
  size_t capacity() const { return capacity_; }
  bool empty() const { return size_ == 0; }

  // Byte at logical offset i (i < size()).
  char at(size_t i) const {
    const size_t p = i < gapStart_ ? i : i + (gapEnd_ - gapStart_);
    return blocks_[p / kBlockSize][p % kBlockSize];
  }

  // Inserts len bytes at offset pos (pos <= size()). False if it does not fit.
  bool insert(size_t pos, const char* text, size_t len);
  // Removes len bytes starting at pos; the range is clamped to the text.
  void erase(size_t pos, size_t len);
  // Empties the text but keeps the blocks for reuse.
  void clear();

  // Copies up to len bytes starting at pos into out; returns the count copied.
  size_t copy(size_t pos, size_t len, char* out) const;

  // The longest contiguous run of text starting at pos; len is 0 at the end.
  // Walk the whole text with: for (pos = 0; (s = span(pos)).len; pos += s.len).
  struct Span {
    const char* data;
    size_t len;
  };
  Span span(size_t pos) const;

  // Bumps on every modification; lets callers detect unsaved changes cheaply.
  uint32_t revision() const { return revision_; }

 private:
  size_t physCapacity() const { return blockCount_ * kBlockSize; }
  size_t gapLen() const { return gapEnd_ - gapStart_; }
  char* ptr(size_t phys) const { return blocks_[phys / kBlockSize] + phys % kBlockSize; }
  bool grow();
  void moveBytes(size_t dst, size_t src, size_t n);
  void moveGap(size_t pos);

  char* blocks_[kMaxBlocks] = {};
  size_t blockCount_ = 0;
  size_t capacity_ = 0;
  size_t size_ = 0;
  size_t gapStart_ = 0;  // physical offsets; text is [0, gapStart) + [gapEnd, physCapacity)
  size_t gapEnd_ = 0;
  uint32_t revision_ = 0;
  GrowGuard guard_ = nullptr;
};

}  // namespace xcore
