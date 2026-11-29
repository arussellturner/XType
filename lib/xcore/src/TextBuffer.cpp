#include "xcore/TextBuffer.h"

#include <cstdlib>
#include <cstring>

namespace xcore {

namespace {
size_t min3(size_t a, size_t b, size_t c) {
  const size_t m = a < b ? a : b;
  return m < c ? m : c;
}
}  // namespace

TextBuffer::~TextBuffer() { release(); }

bool TextBuffer::allocate(size_t capacity) {
  release();
  if (capacity == 0) return false;
  capacity_ = capacity > kMaxCapacity ? kMaxCapacity : capacity;
  return true;
}

void TextBuffer::release() {
  for (size_t i = 0; i < blockCount_; ++i) {
    std::free(blocks_[i]);
    blocks_[i] = nullptr;
  }
  blockCount_ = 0;
  capacity_ = size_ = gapStart_ = gapEnd_ = 0;
  ++revision_;
}

void TextBuffer::clear() {
  size_ = 0;
  gapStart_ = 0;
  gapEnd_ = physCapacity();
  ++revision_;
}

// Moves n bytes between physical offsets, block by block. Ranges may overlap.
void TextBuffer::moveBytes(size_t dst, size_t src, size_t n) {
  if (n == 0 || dst == src) return;
  if (dst < src) {
    while (n > 0) {
      const size_t chunk = min3(n, kBlockSize - src % kBlockSize, kBlockSize - dst % kBlockSize);
      std::memmove(ptr(dst), ptr(src), chunk);
      dst += chunk;
      src += chunk;
      n -= chunk;
    }
  } else {
    // Copy from the end so a source byte is read before it is overwritten.
    size_t dstEnd = dst + n;
    size_t srcEnd = src + n;
    while (n > 0) {
      const size_t chunk = min3(n, (srcEnd - 1) % kBlockSize + 1, (dstEnd - 1) % kBlockSize + 1);
      dstEnd -= chunk;
      srcEnd -= chunk;
      std::memmove(ptr(dstEnd), ptr(srcEnd), chunk);
      n -= chunk;
    }
  }
}

// Adds one block, widening the gap by kBlockSize.
bool TextBuffer::grow() {
  if (blockCount_ >= kMaxBlocks) return false;
  if (guard_ && !guard_()) return false;
  char* block = static_cast<char*>(std::malloc(kBlockSize));
  if (!block) return false;
  const size_t oldCap = physCapacity();
  blocks_[blockCount_++] = block;
  // The text after the gap moves up to stay at the end of the storage.
  moveBytes(gapEnd_ + kBlockSize, gapEnd_, oldCap - gapEnd_);
  gapEnd_ += kBlockSize;
  return true;
}

void TextBuffer::moveGap(size_t pos) {
  if (pos == gapStart_) return;
  if (pos < gapStart_) {
    const size_t n = gapStart_ - pos;
    moveBytes(gapEnd_ - n, pos, n);
    gapStart_ -= n;
    gapEnd_ -= n;
  } else {
    const size_t n = pos - gapStart_;
    moveBytes(gapStart_, gapEnd_, n);
    gapStart_ += n;
    gapEnd_ += n;
  }
}

bool TextBuffer::insert(size_t pos, const char* text, size_t len) {
  if (len == 0) return true;
  if (pos > size_ || len > capacity_ - size_) return false;
  while (gapLen() < len) {
    if (!grow()) return false;  // text unchanged; any blocks gained stay for later
  }
  moveGap(pos);
  size_t done = 0;
  while (done < len) {
    const size_t at = gapStart_ + done;
    const size_t chunk = kBlockSize - at % kBlockSize < len - done ? kBlockSize - at % kBlockSize : len - done;
    std::memcpy(ptr(at), text + done, chunk);
    done += chunk;
  }
  gapStart_ += len;
  size_ += len;
  ++revision_;
  return true;
}

void TextBuffer::erase(size_t pos, size_t len) {
  if (pos >= size_ || len == 0) return;
  if (len > size_ - pos) len = size_ - pos;
  moveGap(pos);
  gapEnd_ += len;
  size_ -= len;
  ++revision_;
}

TextBuffer::Span TextBuffer::span(size_t pos) const {
  if (pos >= size_) return {nullptr, 0};
  const bool beforeGap = pos < gapStart_;
  const size_t phys = beforeGap ? pos : pos + gapLen();
  const size_t toSectionEnd = beforeGap ? gapStart_ - pos : size_ - pos;
  const size_t toBlockEnd = kBlockSize - phys % kBlockSize;
  return {ptr(phys), toSectionEnd < toBlockEnd ? toSectionEnd : toBlockEnd};
}

size_t TextBuffer::copy(size_t pos, size_t len, char* out) const {
  if (pos >= size_) return 0;
  if (len > size_ - pos) len = size_ - pos;
  size_t done = 0;
  while (done < len) {
    const Span s = span(pos + done);
    const size_t chunk = s.len < len - done ? s.len : len - done;
    std::memcpy(out + done, s.data, chunk);
    done += chunk;
  }
  return len;
}

}  // namespace xcore
