#include "framerepair/Retime.h"
#include "nuke/MotionAlignNuke.h"
#include <DDImage/Knobs.h>
#include <DDImage/PlanarIop.h>
#include <climits>
#include <cstring>
namespace shiftloom::ma::nuke {
std::filesystem::path retimeWorker();
}
namespace {
using namespace DD::Image;
namespace mn = shiftloom::ma::nuke;
namespace fr = shiftloom::fr;
const char *modes[] = {"Speed", "Source frame", "Repair", nullptr};
const char *interpolators[] = {"RIFE", "GIMM-VFI", "BiM-VFI", nullptr};
class Retime final : public PlanarIop {
  int mode = 0, first = 1, last = 100;
  // 0 RIFE, 1 GIMM-VFI, 2 BiM-VFI; 0 keeps scripts saved before this knob on RIFE.
  int interpolator = 0;
  bool limit = false;
  double speed = 1, pivot = 1, source = 1, left = 0, right = 0, interpolation = -1;
  // Older scripts have no mapped-time expression. Preserve their original
  // instantaneous speed calculation instead of changing previously rendered shots.
  double mappedTime = -1.e20;
  struct Pair {
    double a, b, t;
  };
  Pair pair() const {
    double f = outputContext().frame();
    if (mode == 2 && f > left && f < right) {
      if (interpolation >= 100) return {right, right, 0};
      return {left, right, interpolation < 0 ? (f - left) / (right - left) : interpolation / 100};
    }
    double s = mode == 1 ? source : mode == 2 ? f :
               mappedTime == -1.e20 ? pivot + (f - pivot) * speed : mappedTime;
    // A key line (or the animated Source frame that Analyse writes) can land a hair off a whole
    // frame. Such a frame must stay the untouched original; never re-interpolate it.
    if ((mode == 1 || (mode == 0 && mappedTime != -1.e20)) && std::abs(s - std::round(s)) < 1.e-3)
      s = std::round(s);
    return {std::floor(s), std::ceil(s), s - std::floor(s)};
  }

public:
  Retime(Node *n) : PlanarIop(n) {}
  const char *Class() const override { return "ShiftloomRetime"; }
  const char *node_help() const override {
    return "RIFE CUDA. Animate Source frame for absolute time remapping. Speed "
           "accumulates from Pivot on new nodes. Repair interpolates between the two good "
           "boundary frames. Interpolator selects RIFE, GIMM-VFI or BiM-VFI.";
  }
  int minimum_inputs() const override { return 1; }
  int maximum_inputs() const override { return 1; }
  void knobs(Knob_Callback f) override {
    Enumeration_knob(f, &mode, modes, "mode", "Mode");
    SetFlags(f, Knob::EARLY_STORE);
    auto add = [&](double *v, const char *id, const char *title) {
      Double_knob(f, v, id, title);
      SetFlags(f, Knob::EARLY_STORE);
    };
    add(&speed, "speed", "Speed");
    SetRange(f, -4, 4);
    add(&pivot, "pivot", "Pivot");
    ClearFlags(f, Knob::SLIDER);
    add(&mappedTime, "mappedTime", "Mapped frame");
    SetFlags(f, Knob::READ_ONLY);
    ClearFlags(f, Knob::SLIDER);
    add(&source, "sourceFrame", "Source frame");
    ClearFlags(f, Knob::SLIDER);
    add(&left, "before", "Good frame before");
    ClearFlags(f, Knob::SLIDER);
    add(&right, "after", "Good frame after");
    ClearFlags(f, Knob::SLIDER);
    add(&interpolation, "repairPercent", "Interpolation (%)");
    SetRange(f, -1, 100);
    Tooltip(f, "-1 = Auto. 0 uses Before, 100 uses After. Animate to adjust individual repairs.");
    Bool_knob(f, &limit, "useRange", "Set output range");
    Int_knob(f, &first, "first", "First");
    Int_knob(f, &last, "last", "Last");
    Enumeration_knob(f, &interpolator, interpolators, "interpolator", "Interpolator");
    SetFlags(f, Knob::NO_ANIMATION | Knob::EARLY_STORE);
  }
  int knob_changed(Knob *k) override {
    if (k && (k == &Knob::showPanel || k->is("mode") || k->is("useRange"))) {
      auto *choice = knob("mode"), *range = knob("useRange");
      if (choice && range && knob("last")) {
        int current = int(choice->get_value());
        knob("speed")->visible(current == 0);
        knob("pivot")->visible(current == 0);
        knob("mappedTime")->visible(current == 0 && knob("mappedTime")->hasExpression());
        knob("sourceFrame")->visible(current == 1);
        knob("before")->visible(current == 2);
        knob("after")->visible(current == 2);
        knob("repairPercent")->visible(current == 2);
        knob("first")->visible(range->get_value() != 0);
        knob("last")->visible(range->get_value() != 0);
      }
    }
    return PlanarIop::knob_changed(k);
  }
  void append(Hash &h) override {
    PlanarIop::append(h);
    h.append(outputContext().frame());
    enableVaryingOutputHash();
  }
  int split_input(int) const override { return pair().t > 0 ? 2 : 1; }
  const OutputContext &inputContext(int, int off,
                                    OutputContext &ctx) const override {
    ctx = outputContext();
    auto p = pair();
    double at = off ? p.b : p.a;
    if (at >= INT_MIN && at <= INT_MAX)
      ctx.setFrame(at);
    return ctx;
  }
  const OutputContext *inputUIContext(int, OutputContext &) const override {
    return &outputContext();
  }
  void _validate(bool real) override {
    copy_info();
    if (limit) {
      if (last < first) {
        error("Invalid retime output range");
        return;
      }
      info_.setFrameRange(first, last);
    }
    auto p = pair();
    set_out_channels(Mask_None);
    if (!(p.a >= INT_MIN && p.b <= INT_MAX && p.a == floor(p.a) &&
          p.b == floor(p.b))) {
      error("Invalid Source frame");
      return;
    }
    if (p.t > 0) {
      if (inputs() != 2 || !input(1)) {
        error("Missing second RIFE input");
        return;
      }
      input(1)->validate(real);
      set_out_channels(Mask_RGBA);
    }
  }
  bool renderFullPlanes() const override { return true; }
  bool useStripes() const override { return false; }
  void getRequests(const Box &box, const ChannelSet &channels, int count,
                   RequestOutput &requests) const override {
    requests.request(&input0(), box, channels, count);
    if (inputs() != 2)
      return;
    for (int i = 0; i < 2; ++i) {
      auto *op = input(i);
      if (op)
        requests.request(op, op->info(), ChannelSet(Mask_RGBA), count);
    }
  }
  void renderStripe(ImagePlane &plane) override {
    try {
      if (Thread::OnMainThread() || inputs() != 2)
        throw std::runtime_error("RIFE requires two frames on a render thread");
      auto cancel = [this] { return aborted() || cancelled(); };
      auto p = pair();
      int w = input0().format().width(), h = input0().format().height();
      mn::PixelReservation memory;
      memory.reserve(128ULL * w * h);
      auto read = [&](int i, double at) {
        std::vector<float> rgba;
        auto meta = mn::repairInput(*input(i), static_cast<int>(at), {1, 1}, w,
                                    h, rgba, cancel);
        fr::Image image(w, h);
        for (int y = 0; y < h; y++)
          std::memcpy(image.data.data() + size_t(h - 1 - y) * w,
                      rgba.data() + size_t(y) * w * 4, size_t(w) * 16);
        if (meta.channels != "RGBA")
          for (auto &px : image.data)
            px[3] = 1;
        return image;
      };
      const fr::Model model = interpolator == 1   ? fr::Model::Gimm
                              : interpolator == 2 ? fr::Model::Bim
                                                  : fr::Model::Rife;
      auto picture = fr::retime(read(0, p.a), read(1, p.b), p.t,
                                mn::retimeWorker(), cancel, model);
      if (!plane.writable())
        throw std::runtime_error("Cannot allocate RIFE plane");
      const auto &b = plane.bounds();
      for (int y = b.y(); y < b.t(); y++) {
        if (cancel())
          return;
        for (int x = b.x(); x < b.r(); x++) {
          const std::array<float, 4> black{};
          auto &px = x >= 0 && y >= 0 && x < w && y < h
                         ? picture.data[size_t(h - 1 - y) * w + x]
                         : black;
          for (auto c : {Chan_Red, Chan_Green, Chan_Blue, Chan_Alpha})
            if (plane.channels() & c)
              plane.writableAt(x, y, plane.chanNo(c)) = px[c - Chan_Red];
        }
      }
    } catch (const std::exception &e) {
      if (!aborted())
        error("%s", e.what());
    } catch (...) {
      if (!aborted())
        error("RIFE render interrupted");
    }
  }
};
Op *create(Node *n) { return new Retime(n); }
const Op::Description description("ShiftloomRetime", create);
} // namespace
