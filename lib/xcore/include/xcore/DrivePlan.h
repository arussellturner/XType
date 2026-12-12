// Per-pixel drive budgets for quick e-paper updates.
//
// A panel controller drives every pixel of an update for the same time, and an
// update has to finish before the next can start: a key typed while one is
// running waits for all of it. This keeps the bookkeeping in software instead
// (the approach of PaperBoy and InkBoy): every pixel that changes is given a
// budget of drive frames, and the panel is then driven in short scans. Each
// scan drives the pixels that still have budget left, for a few frames, and
// leaves all the others alone; what changed in the meantime joins the next
// scan. So a change starts to show within one short scan, and the scans carry
// on, in the gaps between keystrokes, until every pixel has had its budget.
//
// The planner knows nothing about the controller. It is handed frames, and
// answers with scans: a window, a number of frames, and the "old image" plane
// to send for it. The controller is set up to drive a pixel towards its value
// in the new image only where the old image differs from it, so the old plane
// sent is simply the target with the pixels to drive inverted.
//
// Framebuffers are 1 bit per pixel, bit 1 = white, MSB first, `stride` bytes a
// row, like the canvas.
#pragma once
#include <cstddef>
#include <cstdint>

namespace xcore {

struct DriveConfig {
  // Frames of drive that take a settled pixel all the way to the other colour.
  // 1..DrivePlanner::kMaxFrames.
  uint8_t frames = 12;
  // The longest scan that carries a change not yet driven at all: a short first
  // scan puts a change on the screen sooner (lighter, to begin with). 0: no
  // limit other than maxFrames, which gives one scan per change.
  uint8_t firstFrames = 4;
  // The longest scan of any kind.
  uint8_t maxFrames = 15;
  // A scan drives all its pixels for the same time. This is how many frames
  // more than its budget a pixel may be given so that the scan can also finish
  // pixels with more left; without it two changes a scan apart would need a
  // scan each to finish.
  uint8_t overdrive = 4;
  // Extra frames for a pixel turned back before it arrived. It is driven back
  // for as long as it was driven out, and this much more. (The counter of a
  // pixel is then never less than what it still needs, and never more than
  // this much over.)
  uint8_t reverseMargin = 2;
  // Rows with nothing to drive that still join two changes into one band.
  uint16_t bandGapRows = 8;
  // Several bands go out as one window when the box around all of them is no
  // larger than this (in bytes of one plane); otherwise a band at a time, each
  // finished in as few scans as maxFrames allows.
  uint32_t unionBytes = 4096;
};

struct DriveScan {
  int r0 = 0, r1 = -1;  // rows, inclusive
  int c0 = 0, c1 = -1;  // byte columns, inclusive
  uint8_t frames = 0;   // frames to drive the window's pixels for
  bool sendNew = false; // the target changed in these rows since they were last scanned
  int bands = 0;        // bands waiting, this one included
  uint32_t pixels = 0;  // pixels this scan drives
  int cols() const { return c1 - c0 + 1; }
  int rows() const { return r1 - r0 + 1; }
  uint32_t bytes() const { return static_cast<uint32_t>(cols()) * static_cast<uint32_t>(rows()); }
};

class DrivePlanner {
 public:
  static constexpr int kPlanes = 4;                       // bits of the per-pixel counter
  static constexpr int kMaxFrames = (1 << kPlanes) - 1;   // the largest budget
  static constexpr int kMaxBands = 8;

  // Bytes the caller provides at `planes`: kPlanes bit planes of the counter.
  static size_t planeBytes(int stride, int rows) {
    return static_cast<size_t>(kPlanes) * static_cast<size_t>(stride) * static_cast<size_t>(rows);
  }
  // Bytes the caller provides at `rowState`: per-row bookkeeping.
  static size_t rowStateBytes(int rows) { return static_cast<size_t>(rows) * 3; }

  // `target` (stride * rows bytes) is the frame the panel shows or is being
  // driven to; the caller may read it. All three blocks must outlive the
  // planner, and are the caller's to free.
  void begin(uint8_t* target, uint8_t* planes, uint8_t* rowState, int stride, int rows);
  bool ready() const { return target_ != nullptr; }

  // The panel shows exactly `shown` and nothing is on its way: after a refresh
  // that did not go through the planner. `shown` may be the target itself.
  void reset(const uint8_t* shown);

  // Takes `fb` as the new target. Pixels of rows r0..r1 (inclusive) that differ
  // from the current target are given their budget. Returns how many changed.
  uint32_t merge(const uint8_t* fb, const DriveConfig& cfg, int r0, int r1);

  // Pixels with budget left.
  uint32_t pendingPixels() const { return activePixels_; }
  bool pending() const { return activePixels_ != 0; }

  // The next scan to run; false when there is nothing left to drive. With
  // `whole` the scan takes in every pixel with budget left, however far apart:
  // for a refresh that is to drive the whole panel rather than a window.
  bool plan(const DriveConfig& cfg, DriveScan* out, bool whole = false);
  // The old-image plane to send before a scan: `n` bytes of one row from byte
  // column c0. The target, with the pixels that have budget left inverted.
  void oldRow(int row, int c0, int n, uint8_t* out) const;
  // The scan was delivered: its pixels have had `scan.frames` frames. (A scan
  // that failed is simply not completed, and costs no budget.)
  void complete(const DriveScan& scan);

  // The box around every window whose old plane has been sent since
  // oldSynced(): there the controller's old image is not the target. Once
  // nothing is pending the caller writes the target into it and calls
  // oldSynced(), so that the next refresh of any kind starts from the truth.
  bool oldStale(int* r0, int* r1, int* c0, int* c1) const;
  void oldSynced() { staleR1_ = -1; }

  // For a refresh that takes over while pixels are still on their way (a page
  // turn with the panel's own waveform): the old-image row to give it, `n`
  // bytes from byte column c0. Pixels on their way read as the opposite of
  // their value in `fb`, so that the waveform drives them in full; all others
  // as what the panel shows.
  void takeoverOldRow(int row, int c0, int n, const uint8_t* fb, uint8_t* out) const;

  const uint8_t* target() const { return target_; }
  int stride() const { return stride_; }
  int rows() const { return rows_; }
  // Frames left for one pixel (tests and diagnostics).
  int framesLeft(int x, int y) const;

 private:
  uint8_t* plane(int i) const { return planes_ + static_cast<size_t>(i) * bytes_; }
  void rowExtent(int row, int* c0, int* c1) const;

  uint8_t* target_ = nullptr;
  uint8_t* planes_ = nullptr;
  uint16_t* rowActive_ = nullptr;  // pixels with budget left, per row
  uint8_t* rowFresh_ = nullptr;    // the row's target changed since it was last scanned
  int stride_ = 0;
  int rows_ = 0;
  size_t bytes_ = 0;
  uint32_t activePixels_ = 0;
  int actR0_ = 0, actR1_ = -1;  // rows that may hold active pixels
  int staleR0_ = 0, staleR1_ = -1, staleC0_ = 0, staleC1_ = -1;
  unsigned turn_ = 0;  // which band goes next when they go one at a time
  bool takingTurns_ = false;  // bands have been going one at a time since the last change
};

}  // namespace xcore
