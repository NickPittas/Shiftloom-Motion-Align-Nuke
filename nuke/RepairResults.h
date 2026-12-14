#pragma once
#include "nuke/RepairSource.h"
#include "store/ResultStore.h"
namespace shiftloom::ma::nuke {
std::string generateRepairs(RepairSource &, const fr::Requests &, fr::Engine, bool, const std::string &,
                            const std::string &, fr::Job &, std::string &);
}
namespace shiftloom::ma::nuke {
struct SavedRepairs {
  PixelReservation reservation;
  std::string text;
  store::Manifest manifest;
  const store::OutputRecord *lookup(double frame, int view) const;
};
std::shared_ptr<const SavedRepairs> savedRepairs(const std::string &text);
fr::Image repairedImage(PixelReservation &pixels, const SavedRepairs &, const store::OutputRecord &,
                        DD::Image::Iop *inputs[3], Rational, const std::function<bool()> &);
} // namespace shiftloom::ma::nuke
