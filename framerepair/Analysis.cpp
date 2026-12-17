#include "bridge/ShiftloomEngine.h"
#include "framerepair/Ffmpeg.h"
#include "framerepair/Internal.h"
#include "framerepair/Memory.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <memory>

namespace shiftloom::fr {
namespace {
void require(bool ok, const char *message) {
  if (!ok)
    throw Error(ErrorKind::Input, message);
}

SlFrame view(const Image &image) {
  return {reinterpret_cast<const float *>(image.data.data()),
          image.data.size(),
          0,
          0,
          image.width,
          image.height,
          image.width,
          image.height,
          1};
}

// All borrowed buffers are consumed before return. No exception crosses the C
// boundary.
struct Call {
  Source &source;
  Job &job;
  Analysis &analysis;
  const GenerateOptions *options;
  Sink *sink;
  Summary *summary;
  RepairMemory& memory;
  std::uint32_t proxy;
  std::uint32_t widthSeen = 0, heightSeen = 0;
  Frame frame;
  std::vector<Image> results;
  std::vector<Digest> identities;
  std::vector<unsigned char> disposition;
  std::unique_ptr<RifeSession> session;
  std::exception_ptr failure;
  std::size_t completed = 0, expected = 0;
  bool solving = false;

  Call(Source &s, Job &j, Analysis &a, const GenerateOptions *o, Sink *k,
       Summary *m, std::uint32_t width, RepairMemory& budget)
      : source(s), job(j), analysis(a), options(o), sink(k), summary(m),
        memory(budget), proxy(width) {
    if (options) {
      identities.resize(a.count);
      disposition.resize(a.count);
    }
  }

  void check() {
    if (job.cancelled())
      throw Error(ErrorKind::Cancelled, "cancelled");
  }

  template <class F> static uint8_t guard(void *ctx, F action) noexcept {
    auto &c = *static_cast<Call *>(ctx);
    if (c.failure)
      return 1;
    try {
      return action(c);
    } catch (...) {
      c.failure = std::current_exception();
      return 1;
    }
  }

  void accept(std::uint32_t w, std::uint32_t h, std::uint64_t returned = 0,
              std::uint64_t extra = 0) const {
    memory.admit(w,h,proxy,solving,options && options->engine==Engine::Ffmpeg,returned,extra);
  }

  Frame acquire(std::size_t ordinal, std::uint64_t retainedSpan=0) {
    return source.read(
        ordinal, [this,retainedSpan](uint32_t w, uint32_t h, uint64_t storage) {
          if (!w || !h || uint64_t(w) * h > 16777216)
            throw Error(ErrorKind::Engine, "invalid Source receipt dimensions");
          if (widthSeen && (w != widthSeen || h != heightSeen))
            throw Error(ErrorKind::Sink,
                        "Source dimensions changed during Frame Repair");
          widthSeen = w;
          heightSeen = h;
          const auto accounted = 16ull * w * h;
          const auto extra = storage > accounted ? storage - accounted : 0;
          accept(w, h, retainedSpan, extra);
        });
  }

  static uint8_t read(void *ctx, uint64_t ordinal, SlFrame *out) {
    return guard(ctx, [&](Call &c) {
      c.check();
      require(ordinal < c.analysis.count, "invalid donor ordinal");
      try {
        c.frame = c.acquire(ordinal);
      } catch (const Error &e) {
        if (c.solving && e.kind() == ErrorKind::Input)
          return 2;
        throw;
      }
      const auto &f = c.frame;
      c.accept(f.image.width, f.image.height);
      require(f.image.data.size() ==
                  std::uint64_t(f.image.width) * f.image.height,
              "incomplete host frame");
      if (c.solving)
        c.identities.at(ordinal) = c.source.digest(ordinal, f);
      *out = view(f.image);
      out->alpha = static_cast<uint8_t>(f.alpha);
      out->formatW = f.placement.formatWidth;
      out->formatH = f.placement.formatHeight;
      out->x = f.placement.originX;
      out->y = f.placement.originY;
      return 0;
    });
  }

  void settle(std::size_t i) {
    require(disposition.at(i) == 1, "duplicate or unexpected repair result");
    disposition[i] = 2;
    job.progress("interpolating", ++completed, expected);
    check();
  }

  static uint8_t prepare(void *ctx) {
    return guard(ctx, [](Call &c) {
      c.check();
      c.solving = true;
      c.accept(c.widthSeen, c.heightSeen, 1);
      const auto engine = c.options->engine;
      auto cancel = [&c] { return c.job.cancelled(); };
      if (engine == Engine::Ffmpeg)
        ffmpeg::ready(cancel);
      else {
        RifeConfig rife = c.options->rife;
        rife.model = engine == Engine::GimmCuda ? Model::Gimm
                   : engine == Engine::BimCuda  ? Model::Bim
                                                : Model::Rife;
        c.session = RifeSession::open(
            rife, engine == Engine::RifeCpu ? Backend::Cpu : Backend::Cuda, cancel);
      }
      return 0;
    });
  }

  static uint8_t interpolate(void *ctx, const float *left, const float *right,
                             uint32_t w, uint32_t h, uint64_t span,
                             double phase) {
    return guard(ctx, [&](Call &c) {
      c.check();
      require(left && right && span >= 2 && span <= 65,
              "invalid interpolation request");
      c.accept(w, h, span - 1);
      Image a(w, h), b(w, h);
      std::memcpy(a.data.data(), left, a.data.size() * sizeof(a.data[0]));
      std::memcpy(b.data.data(), right, b.data.size() * sizeof(b.data[0]));
      auto cancel = [&c] { return c.job.cancelled(); };
      if (c.session)
        c.results.push_back(c.session->interpolate(a, b, phase, cancel));
      else
        c.results = ffmpeg::interpolateAnchors(a, b, span, cancel);
      require(c.results.size() == span - 1, "incomplete interpolation");
      return 0;
    });
  }

  static uint8_t stage(void *ctx, uint64_t i, uint64_t a, uint64_t b,
                       const SlFrame *pixels, float blend, float phase) {
    return guard(ctx, [&](Call &c) {
      c.check();
      require(a < i && i < b && b < c.analysis.count &&
                  c.disposition.at(i) == 1,
              "invalid repair mapping");
      // FFmpeg retains the span until its final delivery. Include it alongside
      // the actual padded target receipt, even when earlier deliveries succeeded.
      const auto target = c.acquire(i, c.session ? 1 : b-a-1);
      require(pixels && pixels->pixels && pixels->width == target.image.width &&
                  pixels->height == target.image.height &&
                  pixels->count ==
                      std::uint64_t(pixels->width) * pixels->height &&
                  pixels->count == target.image.data.size(),
              "the repair result does not match the target");
      SolvedFrame f;
      f.ordinal = i;
      f.donorA = a;
      f.donorB = b;
      f.engine = c.options->engine;
      f.placement = target.placement;
      f.blend = blend;
      f.phase = phase;
      f.targetDigest = c.source.digest(i, target);
      f.donorADigest = c.identities.at(a);
      f.donorBDigest = c.identities.at(b);
      f.image = Image(pixels->width, pixels->height);
      std::memcpy(f.image.data.data(), pixels->pixels,
                  pixels->count * sizeof(f.image.data[0]));
      for (auto &p : f.image.data) {
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) ||
            !std::isfinite(p[2]))
          throw Error(ErrorKind::Engine, "nonfinite interpolation result");
        p[3] = 1.0f;
      }
      c.check();
      c.sink->stage(f, c.job);
      c.summary->repaired.push_back(i);
      c.settle(i);
      return 0;
    });
  }
};
} // namespace

void detail::execute(Source &source, Job &job, const AnalyseOptions &opts,
                     Analysis &out, RepairMemory& memory, const Requests *requests,
                     const GenerateOptions *options, Sink *sink,
                     Summary *summary) {
  out.count = source.count();
  require(out.count && out.count <= 500001, "invalid frame count");
  const auto time = source.time();
  Call call(source, job, out, options, sink, summary, opts.analysisWidth, memory);
  std::vector<uint64_t> ordinals;
  if (requests) {
    ordinals.assign(requests->ordinals.begin(), requests->ordinals.end());
    call.expected = ordinals.size();
    for (auto i : ordinals) {
      require(i < out.count && !call.disposition[i], "invalid repair request");
      call.disposition[i] = 1;
    }
  }
  SlRepair input{};
  input.version = 1;
  input.size = sizeof(input);
  input.ctx = &call;
  input.first = time.first;
  input.numerator = time.numerator;
  input.denominator = time.denominator;
  input.revision = time.revision;
  input.count = out.count;
  input.requests = ordinals.data();
  input.length = ordinals.size();
  input.proxy = opts.analysisWidth;
  input.engine = (opts.engine == Engine::GimmCuda || opts.engine == Engine::BimCuda)
                     ? static_cast<uint8_t>(Engine::RifeCuda)  // Rust knows 0-2 only
                     : static_cast<uint8_t>(opts.engine);
  input.protect = options && options->protectCuts;
  input.cancel = [](void *ctx) {
    return Call::guard(ctx, [](Call &c) {
      c.check();
      return 0;
    });
  };
  input.progress = [](void *ctx, uint64_t i, uint64_t count) {
    return Call::guard(ctx, [&](Call &c) {
      c.job.progress("analysing", i, count);
      c.check();
      return 0;
    });
  };
  input.read = Call::read;
  input.release = [](void *ctx) {
    auto &c = *static_cast<Call *>(ctx);
    c.frame = Frame{};
    c.results.clear();
  };
  input.fits = [](void *ctx, uint32_t w, uint32_t h, uint64_t span) {
    return Call::guard(ctx, [&](Call &) {
      try {
        ffmpeg::checkedInterpolationSize(w, h, span);
      } catch (const Error &e) {
        if (e.kind() == ErrorKind::Engine)
          return 2;
        throw;
      }
      return 0;
    });
  };
  input.mark = [](void *ctx, uint8_t kind, uint64_t ordinal) {
    return Call::guard(ctx, [&](Call &c) {
      require(kind <= 2 && ordinal < c.analysis.count, "invalid detection");
      (kind == 0   ? c.analysis.cuts
       : kind == 1 ? c.analysis.duplicates
                   : c.analysis.automatic)
          .push_back(ordinal);
      return 0;
    });
  };
  input.run = [](void *ctx, const SlRun *r) {
    return Call::guard(ctx, [&](Call &c) {
      c.analysis.runs.push_back({r->anchor, r->start, r->end, r->next,
                                 r->retained, r->confidence, r->review,
                                 r->fits != 0, r->admitted != 0});
      return 0;
    });
  };
  input.prepare = Call::prepare;
  input.interpolate = Call::interpolate;
  input.result = [](void *ctx, uint64_t index, SlFrame *pixels) {
    return Call::guard(ctx, [&](Call &c) {
      *pixels = view(c.results.at(index));
      return 0;
    });
  };
  input.stage = Call::stage;
  input.blocked = [](void *ctx, uint64_t first, uint64_t end,
                     const uint8_t *reason, uint64_t length) {
    return Call::guard(ctx, [&](Call &c) {
      require(first < end && end <= c.analysis.count && reason && length && length <= 4096,
              "invalid unresolved repair range");
      for (auto i = first; i < end; ++i)
        c.settle(i);
      c.memory.retain(length + 1);
      c.summary->blocked.push_back(
          {first, end - 1,
           std::string(reinterpret_cast<const char *>(reason), length)});
      return 0;
    });
  };
  input.close = [](void *ctx) {
    return Call::guard(ctx, [](Call &c) {
      c.session->shutdownChecked([&c] { return c.job.cancelled(); });
      return 0;
    });
  };
  uint8_t error[2048]{};
  const auto failed = (options ? sl_fr_generate_v1 : sl_fr_analyse_v1)(
      &input, error, sizeof(error));
  if (call.failure)
    std::rethrow_exception(call.failure);
  if (failed) {
    const auto kind = failed == SlCancelled ? ErrorKind::Cancelled
                     : failed == SlSink ? ErrorKind::Sink
                     : failed == SlInput ? ErrorKind::Input : ErrorKind::Engine;
    throw Error(kind, reinterpret_cast<const char *>(error));
  }
  require(call.completed == call.expected,
          "the repair engine omitted requested frames");
  call.check();
}

Analysis analyse(Source &source, Job &job, const AnalyseOptions &options) {
  RepairMemory memory(source.count());
  return analyse(source, job, options, memory);
}

Analysis analyse(Source &source, Job &job, const AnalyseOptions &options, RepairMemory &memory) {
  Analysis result;
  detail::execute(source, job, options, result, memory);
  return result;
}
} // namespace shiftloom::fr
