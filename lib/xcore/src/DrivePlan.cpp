#include "xcore/DrivePlan.h"

#include <cstring>

namespace xcore {

namespace {

// The planes are worked on up to four bytes (32 pixels) at a time. Which pixel
// a bit stands for does not matter, only that it is the same bit in the target
// and in every plane.
inline uint32_t load(const uint8_t* p, int n) {
  uint32_t v = 0;
  memcpy(&v, p, static_cast<size_t>(n));
  return v;
}

inline void store(uint8_t* p, int n, uint32_t v) { memcpy(p, &v, static_cast<size_t>(n)); }

inline int popcount(uint32_t v) { return __builtin_popcount(v); }

inline int clampFrames(int frames) {
  return frames < 1 ? 1 : (frames > DrivePlanner::kMaxFrames ? DrivePlanner::kMaxFrames : frames);
}

}  // namespace

void DrivePlanner::begin(uint8_t* target, uint8_t* planes, uint8_t* rowState, int stride, int rows) {
  target_ = target;
  planes_ = planes;
  rowActive_ = reinterpret_cast<uint16_t*>(rowState);
  rowFresh_ = rowState + static_cast<size_t>(rows) * 2;
  stride_ = stride;
  rows_ = rows;
  bytes_ = static_cast<size_t>(stride) * static_cast<size_t>(rows);
  memset(planes_, 0, planeBytes(stride, rows));
  memset(rowState, 0, rowStateBytes(rows));
  activePixels_ = 0;
  actR0_ = 0;
  actR1_ = -1;
  staleR1_ = -1;
  turn_ = 0;
  takingTurns_ = false;
}

void DrivePlanner::reset(const uint8_t* shown) {
  if (!ready()) return;
  if (shown && shown != target_) memcpy(target_, shown, bytes_);
  // The planes are all zero whenever nothing is pending, so the common case
  // (a refresh with nothing on its way) costs nothing here.
  if (activePixels_ != 0) {
    for (int r = actR0_; r <= actR1_; ++r) {
      if (rowActive_[r] == 0) continue;
      for (int i = 0; i < kPlanes; ++i) memset(plane(i) + static_cast<size_t>(r) * stride_, 0, static_cast<size_t>(stride_));
      rowActive_[r] = 0;
    }
    activePixels_ = 0;
  }
  memset(rowFresh_, 0, static_cast<size_t>(rows_));
  actR0_ = 0;
  actR1_ = -1;
  staleR1_ = -1;
  takingTurns_ = false;
}

uint32_t DrivePlanner::merge(const uint8_t* fb, const DriveConfig& cfg, int r0, int r1) {
  if (!ready() || !fb) return 0;
  if (r0 < 0) r0 = 0;
  if (r1 >= rows_) r1 = rows_ - 1;
  const int budget = clampFrames(cfg.frames);
  uint32_t changedTotal = 0;
  takingTurns_ = false;
  for (int row = r0; row <= r1; ++row) {
    const size_t rowOff = static_cast<size_t>(row) * stride_;
    const uint8_t* now = fb + rowOff;
    uint8_t* was = target_ + rowOff;
    if (memcmp(now, was, static_cast<size_t>(stride_)) == 0) continue;
    int c0 = 0;
    while (now[c0] == was[c0]) ++c0;
    int c1 = stride_ - 1;
    while (now[c1] == was[c1]) --c1;
    int delta = 0;
    for (int c = c0; c <= c1; c += 4) {
      const int n = c1 - c + 1 < 4 ? c1 - c + 1 : 4;
      const uint32_t next = load(now + c, n);
      const uint32_t changed = next ^ load(was + c, n);
      if (!changed) continue;
      const size_t off = rowOff + static_cast<size_t>(c);
      uint32_t p[kPlanes];
      uint32_t active = 0;
      for (int i = 0; i < kPlanes; ++i) {
        p[i] = load(plane(i) + off, n);
        active |= p[i];
      }
      // Pixels at rest get the whole budget.
      const uint32_t settled = changed & ~active;
      for (int i = 0; i < kPlanes; ++i) {
        p[i] = ((budget >> i) & 1) ? (p[i] | settled) : (p[i] & ~settled);
      }
      // Pixels turned back on their way: `left` frames short of where they were
      // going, so that far (and a margin) from where they are now sent back to.
      uint32_t flight = changed & active;
      while (flight) {
        const uint32_t bit = flight & (0u - flight);
        flight ^= bit;
        int left = 0;
        for (int i = 0; i < kPlanes; ++i) {
          if (p[i] & bit) left |= 1 << i;
        }
        int need = (left < budget ? budget - left : 0) + cfg.reverseMargin;
        // Never none at all: a pixel whose target changed stays in a scan, which
        // is what gets the new target to the controller.
        if (need < 1) need = 1;
        if (need > budget) need = budget;
        for (int i = 0; i < kPlanes; ++i) p[i] = (p[i] & ~bit) | (((need >> i) & 1) ? bit : 0u);
      }
      uint32_t nowActive = 0;
      for (int i = 0; i < kPlanes; ++i) {
        store(plane(i) + off, n, p[i]);
        nowActive |= p[i];
      }
      store(was + c, n, next);
      delta += popcount(nowActive) - popcount(active);
      changedTotal += static_cast<uint32_t>(popcount(changed));
    }
    rowActive_[row] = static_cast<uint16_t>(rowActive_[row] + delta);
    activePixels_ = static_cast<uint32_t>(static_cast<int32_t>(activePixels_) + delta);
    rowFresh_[row] = 1;
    if (actR1_ < actR0_) {
      actR0_ = actR1_ = row;
    } else {
      if (row < actR0_) actR0_ = row;
      if (row > actR1_) actR1_ = row;
    }
  }
  return changedTotal;
}

// The first and last byte column of a row that holds a pixel with budget left.
void DrivePlanner::rowExtent(int row, int* c0, int* c1) const {
  const size_t rowOff = static_cast<size_t>(row) * stride_;
  const uint8_t* p0 = plane(0) + rowOff;
  const uint8_t* p1 = plane(1) + rowOff;
  const uint8_t* p2 = plane(2) + rowOff;
  const uint8_t* p3 = plane(3) + rowOff;
  int a = 0;
  while (a < stride_ && !(p0[a] | p1[a] | p2[a] | p3[a])) ++a;
  int b = stride_ - 1;
  while (b > a && !(p0[b] | p1[b] | p2[b] | p3[b])) --b;
  *c0 = a;
  *c1 = b;
}

bool DrivePlanner::plan(const DriveConfig& cfg, DriveScan* out, bool wantWhole) {
  if (!ready() || activePixels_ == 0) return false;
  while (actR0_ <= actR1_ && rowActive_[actR0_] == 0) ++actR0_;
  while (actR1_ >= actR0_ && rowActive_[actR1_] == 0) --actR1_;
  if (actR1_ < actR0_) return false;

  // Bands of rows with something to drive, parted by runs of rows with nothing.
  struct Band {
    int r0, r1;
  };
  Band bands[kMaxBands];
  int n = 0;
  int last = -1;
  for (int r = actR0_; r <= actR1_; ++r) {
    if (rowActive_[r] == 0) continue;
    if (n == 0 || (r - last > static_cast<int>(cfg.bandGapRows) + 1 && n < kMaxBands)) {
      bands[n].r0 = r;
      ++n;
    }
    bands[n - 1].r1 = r;
    last = r;
  }

  auto box = [&](int r0, int r1, int* c0, int* c1) {
    int lo = stride_, hi = -1;
    for (int r = r0; r <= r1; ++r) {
      if (rowActive_[r] == 0) continue;
      int a = 0, b = 0;
      rowExtent(r, &a, &b);
      if (a < lo) lo = a;
      if (b > hi) hi = b;
    }
    *c0 = lo;
    *c1 = hi;
  };

  DriveScan s;
  s.bands = n;
  s.r0 = bands[0].r0;
  s.r1 = bands[n - 1].r1;
  box(s.r0, s.r1, &s.c0, &s.c1);
  // One window around everything if that is small; otherwise a band at a time.
  const bool whole = wantWhole || n == 1 || s.bytes() <= cfg.unionBytes;
  if (!whole) {
    takingTurns_ = true;
    const Band& b = bands[turn_ % static_cast<unsigned>(n)];
    s.r0 = b.r0;
    s.r1 = b.r1;
    box(s.r0, s.r1, &s.c0, &s.c1);
  }

  int minLeft = kMaxFrames, maxLeft = 0;
  for (int r = s.r0; r <= s.r1; ++r) {
    if (rowFresh_[r]) s.sendNew = true;
    if (rowActive_[r] == 0) continue;
    s.pixels += rowActive_[r];
    const size_t rowOff = static_cast<size_t>(r) * stride_;
    for (int c = s.c0; c <= s.c1; c += 4) {
      const int w = s.c1 - c + 1 < 4 ? s.c1 - c + 1 : 4;
      const size_t off = rowOff + static_cast<size_t>(c);
      uint32_t p[kPlanes];
      uint32_t active = 0;
      for (int i = 0; i < kPlanes; ++i) {
        p[i] = load(plane(i) + off, w);
        active |= p[i];
      }
      if (!active) continue;
      // The largest and smallest counter among these pixels, a bit at a time
      // from the top: keep the pixels that have (do not have) the bit, if any.
      uint32_t hi = active, lo = active;
      int most = 0, least = 0;
      for (int i = kPlanes - 1; i >= 0; --i) {
        if (hi & p[i]) {
          hi &= p[i];
          most |= 1 << i;
        }
        if (lo & ~p[i]) {
          lo &= ~p[i];
        } else {
          least |= 1 << i;
        }
      }
      if (most > maxLeft) maxLeft = most;
      if (least < minLeft) minLeft = least;
    }
  }

  // A scan with a change that has not been driven yet is kept short, so that
  // the change shows soon; the scans after it finish the job. With several
  // bands taking turns there is no such hurry to be had: each is finished in
  // as few scans as it can be, the last of them included.
  int cap = clampFrames(cfg.maxFrames);
  if (s.sendNew && !takingTurns_ && cfg.firstFrames > 0 && cfg.firstFrames < cap) cap = cfg.firstFrames;
  int frames = maxLeft < cap ? maxLeft : cap;
  if (frames > minLeft + cfg.overdrive) frames = minLeft + cfg.overdrive;
  s.frames = static_cast<uint8_t>(frames < 1 ? 1 : frames);
  *out = s;
  return true;
}

void DrivePlanner::oldRow(int row, int c0, int n, uint8_t* out) const {
  const size_t off = static_cast<size_t>(row) * stride_ + static_cast<size_t>(c0);
  const uint8_t* t = target_ + off;
  const uint8_t* p0 = plane(0) + off;
  const uint8_t* p1 = plane(1) + off;
  const uint8_t* p2 = plane(2) + off;
  const uint8_t* p3 = plane(3) + off;
  for (int i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(t[i] ^ (p0[i] | p1[i] | p2[i] | p3[i]));
}

void DrivePlanner::complete(const DriveScan& scan) {
  if (!ready() || scan.frames == 0) return;
  // Counter minus frames, stopping at zero, for every pixel of the window at
  // once: add (16 - frames) across the bit planes; a pixel that had at least
  // `frames` left carries out of the top, and the rest go to zero.
  const unsigned k = 16u - static_cast<unsigned>(clampFrames(scan.frames));
  for (int r = scan.r0; r <= scan.r1; ++r) {
    rowFresh_[r] = 0;
    if (rowActive_[r] == 0) continue;
    const size_t rowOff = static_cast<size_t>(r) * stride_;
    int delta = 0;
    for (int c = scan.c0; c <= scan.c1; c += 4) {
      const int w = scan.c1 - c + 1 < 4 ? scan.c1 - c + 1 : 4;
      const size_t off = rowOff + static_cast<size_t>(c);
      uint32_t p[kPlanes];
      uint32_t active = 0;
      for (int i = 0; i < kPlanes; ++i) {
        p[i] = load(plane(i) + off, w);
        active |= p[i];
      }
      if (!active) continue;
      uint32_t carry = 0;
      for (int i = 0; i < kPlanes; ++i) {
        const uint32_t a = p[i];
        if ((k >> i) & 1u) {
          p[i] = ~(a ^ carry);
          carry = a | carry;
        } else {
          p[i] = a ^ carry;
          carry = a & carry;
        }
      }
      uint32_t nowActive = 0;
      for (int i = 0; i < kPlanes; ++i) {
        p[i] &= carry;
        store(plane(i) + off, w, p[i]);
        nowActive |= p[i];
      }
      delta += popcount(nowActive) - popcount(active);
    }
    rowActive_[r] = static_cast<uint16_t>(rowActive_[r] + delta);
    activePixels_ = static_cast<uint32_t>(static_cast<int32_t>(activePixels_) + delta);
  }
  if (staleR1_ < 0) {
    staleR0_ = scan.r0;
    staleR1_ = scan.r1;
    staleC0_ = scan.c0;
    staleC1_ = scan.c1;
  } else {
    if (scan.r0 < staleR0_) staleR0_ = scan.r0;
    if (scan.r1 > staleR1_) staleR1_ = scan.r1;
    if (scan.c0 < staleC0_) staleC0_ = scan.c0;
    if (scan.c1 > staleC1_) staleC1_ = scan.c1;
  }
  ++turn_;
  if (activePixels_ == 0) takingTurns_ = false;
}

bool DrivePlanner::oldStale(int* r0, int* r1, int* c0, int* c1) const {
  if (staleR1_ < 0) return false;
  *r0 = staleR0_;
  *r1 = staleR1_;
  *c0 = staleC0_;
  *c1 = staleC1_;
  return true;
}

void DrivePlanner::takeoverOldRow(int row, int c0, int n, const uint8_t* fb, uint8_t* out) const {
  const size_t off = static_cast<size_t>(row) * stride_ + static_cast<size_t>(c0);
  const uint8_t* t = target_ + off;
  const uint8_t* f = fb + off;
  const uint8_t* p0 = plane(0) + off;
  const uint8_t* p1 = plane(1) + off;
  const uint8_t* p2 = plane(2) + off;
  const uint8_t* p3 = plane(3) + off;
  for (int i = 0; i < n; ++i) {
    const uint8_t active = static_cast<uint8_t>(p0[i] | p1[i] | p2[i] | p3[i]);
    out[i] = static_cast<uint8_t>((t[i] & ~active) | (~f[i] & active));
  }
}

int DrivePlanner::framesLeft(int x, int y) const {
  if (!ready() || x < 0 || y < 0 || y >= rows_ || x >= stride_ * 8) return 0;
  const size_t off = static_cast<size_t>(y) * stride_ + static_cast<size_t>(x / 8);
  const uint8_t bit = static_cast<uint8_t>(0x80u >> (x % 8));
  int left = 0;
  for (int i = 0; i < kPlanes; ++i) {
    if (plane(i)[off] & bit) left |= 1 << i;
  }
  return left;
}

}  // namespace xcore
