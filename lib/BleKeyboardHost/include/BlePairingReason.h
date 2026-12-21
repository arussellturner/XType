// XType addition: why a pairing failed, in a few plain words for the screen.
//
// `err` is the NimBLE host's error for the security procedure: a host code
// (7 not connected, 13 timed out), 0x200 + a controller (HCI) code, 0x400 + a
// Security Manager code of ours, or 0x500 + one the keyboard sent. The words
// are written to follow "Could not pair with <name>: ", and the number is kept
// where the words do not settle what happened, so a report of it can be traced.
//
// No Bluetooth headers are needed here, so the host tests can call it.
#pragma once
#include <cstddef>
#include <cstdio>

namespace freeink {

inline void pairingFailureReason(int err, bool codeShown, char* out, size_t outLen) {
  if (!out || outLen == 0) return;
  const bool ours = err >= 0x400 && err < 0x500;
  const bool theirs = err >= 0x500 && err < 0x600;
  const int sm = (ours || theirs) ? (err & 0xFF) : 0;
  // 1 passkey entry failed, 4 confirm value mismatch, 11 DHKey check failed,
  // 12 numeric comparison failed: what a wrong code comes to.
  if (codeShown && (sm == 0x01 || sm == 0x04 || sm == 0x0B || sm == 0x0C)) {
    snprintf(out, outLen, "the code typed did not match");
  } else if (err == 13) {  // the Security Manager gives a pairing 30 seconds
    snprintf(out, outLen, codeShown ? "the code was not typed in time" : "pairing timed out");
  } else if (theirs) {
    snprintf(out, outLen, "the keyboard refused to pair (%d)", err);
  } else if (err == 7 || (err >= 0x200 && err < 0x300)) {
    snprintf(out, outLen, "the keyboard disconnected (%d)", err);
  } else {
    snprintf(out, outLen, "pairing failed (%d)", err);
  }
}

}  // namespace freeink
