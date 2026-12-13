// The app's routing arithmetic (src/comp/nodes_core.rs): P + (S - P) * c for
// straight/no-alpha pictures, P + (S * a - P) * c for premultiplied ones, the
// original alpha kept bit-for-bit.
#include "framerepair/FrameRepair.h"
#include "framerepair/Raster.h"

namespace shiftloom::fr {

Image restoreAlpha(const Frame& original, const Image& solved, float blend) {
  const Image& p = original.image;
  if (solved.empty() || solved.data.size() != static_cast<std::size_t>(solved.width) * solved.height)
    throw Error(ErrorKind::Input, "the saved repair picture is empty or incomplete");
  Image resized;
  const Image* synth = &solved;
  if (solved.width != p.width || solved.height != p.height) {
    resized = raster::resample(solved, p.width, p.height);
    synth = &resized;
  }
  Image out = p;
  const bool associated = original.alpha == AlphaState::Premultiplied;
  for (std::size_t i = 0; i < out.data.size(); ++i) {
    const auto& pb = p.data[i];
    for (int k = 0; k < 3; ++k) {
      const float s = associated ? synth->data[i][k] * pb[3] : synth->data[i][k];
      out.data[i][k] = pb[k] + (s - pb[k]) * blend;
    }
  }
  return out;
}

}  // namespace shiftloom::fr
