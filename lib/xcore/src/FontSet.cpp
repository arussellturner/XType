#include "xcore/Font.h"
#include "xcore/FontData.h"

namespace xcore {

namespace {
int g_family = 0;
}

int fontFamilyCount() { return kNumFamilies; }

const char* fontFamilyName(int family) {
  return kFamilyNames[family >= 0 && family < kNumFamilies ? family : 0];
}

void setFontFamily(int family) { g_family = family >= 0 && family < kNumFamilies ? family : 0; }

int fontFamily() { return g_family; }

const Font& face(Face f, int sizeIndex) {
  if (sizeIndex < 0) sizeIndex = 0;
  if (sizeIndex >= kNumSizes) sizeIndex = kNumSizes - 1;
  return *kFamilyFonts[g_family][static_cast<int>(f)][sizeIndex];
}

const Font& uiFace(int sizeIndex) {
  if (sizeIndex < 0) sizeIndex = 0;
  if (sizeIndex >= kNumUiSizes) sizeIndex = kNumUiSizes - 1;
  return *kUiFonts[g_family][sizeIndex];
}

const Font& monoFace(int bodySizeIndex) {
  if (bodySizeIndex < 0) bodySizeIndex = 0;
  if (bodySizeIndex >= kNumBodySizes) bodySizeIndex = kNumBodySizes - 1;
  return *kMonoFonts[bodySizeIndex];
}

}  // namespace xcore
