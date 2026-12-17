// Analysis canvas of the containing composition (plan R4 C2, C11; corrections D1, D2; task T14b). Included into
// MotionAlign2AE.cpp inside the anonymous namespace, after resolveRole(). ANALYSIS ONLY: nothing here reaches an output
// pixel, a donor time or a receipt. Receipts and donors stay native; the engine projects them onto this canvas.
//
// The composition is the ground truth: both layers are compared as they appear in it (comp size, PAR, frame duration,
// layer position/scale/rotation/anchor, parents, bounds/masks, in/out). The plug-in never guesses how a plate was
// resized or cropped.
//
// PREMISES (user decision 2026-12-16: the private placement measurement was skipped; these are written from the AE SDK
// convention and are verified only in the After Effects host test T20; until then IMPLEMENTED / UNVERIFIED):
//   P1  AEGP_GetLayerToWorldXform(layer, comp time, &m) returns the layer-to-comp transform INCLUDING the parent chain,
//       anchor point, position, scale and rotation, as a row-vector 4x4 (Artie: x' = x*M00 + y*M10 + M30,
//       y' = x*M01 + y*M11 + M31), stored row-major as mat[row][column].
//   P2  Its input space is the layer's source pixels in EDGE coordinates, top-left origin, y down (pixel (i, j) spans
//       [i, i+1] x [j, j+1]), and its output is the composition in the same edge coordinates. That is exactly the
//       engine's Placement space (pixel centre = x + 0.5), so no half-pixel shift is added. The receipt of
//       AEGP_NewFromLayer starts at the layer's own origin (receipt origin o = 0, size equals the item size).
//   P3  The matrix does NOT include the layer-to-comp pixel aspect conversion (stream values are in pixels). The
//       conversion layerPAR / compPAR is applied here, about the layer's anchor point, on the layer x axis. If the host
//       test shows the matrix already includes it, set kMatrixIncludesPixelAspect to true.
//   P4  AEGP_GetLayerMaskedBounds(layer, comp time) is a rectangle in layer source pixels (left, top, right, bottom) and
//       is the extent of the layer's masks. It is consulted only when the layer has masks. Mask feathering, inversion and
//       modes are not modelled: the rectangle only bounds the clip (alpha edges stay in the receipt's own alpha).
//   P5  AEGP_ConvertCompToLayerTime maps a comp tick to the layer time that the Target receipt is rendered at; a layer is
//       shown at a tick only inside its comp in/out points (the Target rows are limited to them).
constexpr bool kMatrixIncludesPixelAspect = false;  // P3

static_assert(sizeof(A_Matrix4) == 16 * sizeof(double), "P1: A_Matrix4 is a 4x4 array of doubles (row-major mat[row][col])");
static_assert(sizeof(A_FloatRect) == 4 * sizeof(double), "P4: A_FloatRect is left, top, right, bottom doubles");

// The containing composition: the reference grid analysis compares on.
struct CompGrid {
  AEGP_CompH comp = nullptr;
  std::int64_t width = 0, height = 0;
  Q par, fd, duration;  // pixel aspect, frame duration, comp duration (comp time starts at 0)
  bool motionBlur = false;
};

CompGrid compGridOf(SPBasicSuite* basic, AEGP_CompH comp) {
  SuiteRef<AEGP_CompSuite13> cmp(basic, kAEGPCompSuite, kAEGPCompSuiteVersion13);
  SuiteRef<AEGP_ItemSuite9> itm(basic, kAEGPItemSuite, kAEGPItemSuiteVersion9);
  if (!cmp || !itm) refuse("the AEGP comp or item suites are unavailable");
  CompGrid g;
  g.comp = comp;
  AEGP_ItemH item = nullptr;
  ck(cmp->AEGP_GetItemFromComp(comp, &item), "AEGP_GetItemFromComp(analysis comp)");
  A_long w = 0, h = 0;
  ck(itm->AEGP_GetItemDimensions(item, &w, &h), "AEGP_GetItemDimensions(comp)");
  if (w < 1 || h < 1) refuse("the composition has an invalid size");
  g.width = w;
  g.height = h;
  A_Ratio par;
  ck(itm->AEGP_GetItemPixelAspectRatio(item, &par), "AEGP_GetItemPixelAspectRatio(comp)");
  if (par.num <= 0 || par.den == 0) refuse("the composition reports an invalid pixel aspect ratio");
  g.par = qMake(par.num, static_cast<std::int64_t>(par.den));
  A_Time fdur{}, dur{};
  ck(cmp->AEGP_GetCompFrameDuration(comp, &fdur), "AEGP_GetCompFrameDuration(analysis comp)");
  g.fd = qFromTime(fdur);
  if (g.fd.n <= 0) refuse("the composition reports an invalid frame duration");
  ck(itm->AEGP_GetItemDuration(item, &dur), "AEGP_GetItemDuration(comp)");
  g.duration = qFromTime(dur);
  AEGP_CompFlags flags = 0;
  ck(cmp->AEGP_GetCompFlags(comp, &flags), "AEGP_GetCompFlags");
  g.motionBlur = (flags & AEGP_CompFlag_ENABLE_MOTION_BLUR) != 0;
  return g;
}

// C2 refusals, before any read. Form: "<Role>: <reason> is not supported for analysis." A single 2D affine cannot express
// a 3D layer (or a camera acting on one), auto-orientation, motion blur or a track matte. The existing outer refusals of
// resolveRole() (collapse, time remap, stretch, frame blending, null/adjustment) are retained. Parents are walked and
// must be plain 2D too.
void requireFlatLayer(SPBasicSuite* basic, AEGP_LayerH layer, const std::string& role, bool compMotionBlur) {
  SuiteRef<AEGP_LayerSuite9> lay(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  if (!lay) refuse("the AEGP layer suite is unavailable");
  const auto unsupported = [&](const std::string& what) { refuse(role + ": " + what + " is not supported for analysis."); };
  AEGP_ObjectType type = AEGP_ObjectType_NONE;
  ck(lay->AEGP_GetLayerObjectType(layer, &type), "AEGP_GetLayerObjectType");
  if (type != AEGP_ObjectType_AV) unsupported("this layer type");
  AEGP_LayerFlags flags = 0;
  ck(lay->AEGP_GetLayerFlags(layer, &flags), "AEGP_GetLayerFlags(analysis)");
  if (flags & AEGP_LayerFlag_LAYER_IS_3D) unsupported("a 3D layer");
  if (flags & (AEGP_LayerFlag_AUTO_ORIENT_ROTATION | AEGP_LayerFlag_LOOK_AT_CAMERA | AEGP_LayerFlag_LOOK_AT_POI))
    unsupported("auto-orient");
  if ((flags & AEGP_LayerFlag_MOTION_BLUR) && compMotionBlur) unsupported("motion blur");
  A_Boolean matte = FALSE;
  ck(lay->AEGP_DoesLayerHaveTrackMatte(layer, &matte), "AEGP_DoesLayerHaveTrackMatte");
  if (matte) unsupported("a track matte");
  AEGP_LayerH node = layer;
  for (int depth = 0; depth < 64; ++depth) {
    AEGP_LayerH parent = nullptr;
    ck(lay->AEGP_GetLayerParent(node, &parent), "AEGP_GetLayerParent");
    if (!parent) return;
    AEGP_ObjectType ptype = AEGP_ObjectType_NONE;
    ck(lay->AEGP_GetLayerObjectType(parent, &ptype), "AEGP_GetLayerObjectType(parent)");
    AEGP_LayerFlags pflags = 0;
    ck(lay->AEGP_GetLayerFlags(parent, &pflags), "AEGP_GetLayerFlags(parent)");
    if (ptype != AEGP_ObjectType_AV || (pflags & AEGP_LayerFlag_LAYER_IS_3D)) unsupported("a 3D or camera parent");
    if (pflags & (AEGP_LayerFlag_AUTO_ORIENT_ROTATION | AEGP_LayerFlag_LOOK_AT_CAMERA | AEGP_LayerFlag_LOOK_AT_POI))
      unsupported("an auto-oriented parent");
    node = parent;
  }
  unsupported("a parent chain this deep");
}

// Matrix noise must not defeat the engine's exact-identity path (integer translation, matrix exactly 1/0). Values within
// 1e-9 of an integer are the integer: AE computes the matrix from stream doubles.
double snapMatrixNoise(double v) {
  const double r = std::nearbyint(v);
  return std::fabs(v - r) < 1e-9 ? r : v;
}

// Layer anchor (layer source pixels) at comp time, for the PAR conversion about the anchor only.
double anchorX(SPBasicSuite* basic, AEGP_LayerH layer, const A_Time& t) {
  SuiteRef<AEGP_StreamSuite7> stream(basic, kAEGPStreamSuite, kAEGPStreamSuiteVersion7);
  if (!stream) refuse("the AEGP stream suite is unavailable");
  AEGP_StreamVal2 value{};
  AEGP_StreamType type = AEGP_StreamType_NO_DATA;
  ck(stream->AEGP_GetLayerStreamValue(layer, AEGP_LayerStream_ANCHORPOINT, AEGP_LTimeMode_CompTime, &t, FALSE, &value, &type),
     "AEGP_GetLayerStreamValue(anchor point)");
  if (type == AEGP_StreamType_ThreeD || type == AEGP_StreamType_ThreeD_SPATIAL) return value.three_d.x;
  if (type == AEGP_StreamType_TwoD || type == AEGP_StreamType_TwoD_SPATIAL) return value.two_d.x;
  refuse("the layer anchor point has an unexpected stream type");
}

using ClipPt = std::pair<double, double>;
// Sutherland-Hodgman against one axis-aligned half plane (keep coordinate >= bound, or <= bound).
std::vector<ClipPt> clipAxis(const std::vector<ClipPt>& in, bool onY, double bound, bool keepGreater) {
  const auto coord = [&](const ClipPt& p) { return onY ? p.second : p.first; };
  const auto inside = [&](const ClipPt& p) { return keepGreater ? coord(p) >= bound : coord(p) <= bound; };
  std::vector<ClipPt> out;
  for (std::size_t i = 0; i < in.size(); ++i) {
    const ClipPt& a = in[i];
    const ClipPt& b = in[(i + 1) % in.size()];
    const bool ia = inside(a), ib = inside(b);
    if (ia != ib) {
      const double s = (bound - coord(a)) / (coord(b) - coord(a));
      out.emplace_back(a.first + s * (b.first - a.first), a.second + s * (b.second - a.second));
    }
    if (ib) out.push_back(b);
  }
  return out;
}

// The Placement of one layer at comp time `ct`: layer source pixels (edge coordinates) -> composition pixels, and the
// canvas-space clip = projected layer rectangle (masked bounds when the layer has masks) ∩ the composition rectangle.
// A layer that does not intersect the composition gets a zero-area clip: that row has no support (never a refusal).
perf::Placement layerPlacementAt(SPBasicSuite* basic, AEGP_LayerH layer, const RoleTime& role, const CompGrid& comp, const A_Time& ct,
                                 const std::string& label) {
  SuiteRef<AEGP_LayerSuite9> lay(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  SuiteRef<AEGP_MaskSuite6> masks(basic, kAEGPMaskSuite, kAEGPMaskSuiteVersion6);
  if (!lay || !masks) refuse("the AEGP layer or mask suites are unavailable");
  A_Matrix4 xf;
  std::memset(&xf, 0, sizeof xf);
  ck(lay->AEGP_GetLayerToWorldXform(layer, &ct, &xf), "AEGP_GetLayerToWorldXform");
  double v[16];
  std::memcpy(v, &xf, sizeof v);  // v[row * 4 + column] = M[row][column] (P1)
  for (const double x : v)
    if (!std::isfinite(x)) refuse(label + ": this transform is not supported for analysis.");
  // A planar layer under planar parents has no depth, perspective or out-of-plane terms. Anything else is not one 2D affine.
  const double flat[] = {v[2], v[3], v[6], v[7], v[8], v[9], v[11], v[14], v[15] - 1.0};
  for (const double x : flat)
    if (std::fabs(x) > 1e-9) refuse(label + ": this transform is not supported for analysis.");

  // P1: column form canvas = [a b; c d] * p + t from the row-vector convention.
  double a = v[0], b = v[4], c = v[1], d = v[5], tx = v[12], ty = v[13];
  if (!kMatrixIncludesPixelAspect) {
    const Q f = qDiv(role.par, comp.par);  // layer pixel width in comp pixels
    if (f.n != f.d) {
      const double fx = static_cast<double>(f.n) / static_cast<double>(f.d);
      const double ax = anchorX(basic, layer, ct);
      tx += a * (1.0 - fx) * ax;  // about the anchor point (P3)
      ty += c * (1.0 - fx) * ax;
      a *= fx;
      c *= fx;
    }
  }
  perf::Placement out;
  out.m.a = snapMatrixNoise(a);
  out.m.b = snapMatrixNoise(b);
  out.m.c = snapMatrixNoise(c);
  out.m.d = snapMatrixNoise(d);
  out.m.tx = snapMatrixNoise(tx);
  out.m.ty = snapMatrixNoise(ty);

  // Layer rectangle in source pixels: the native extent, narrowed by the mask bounds when the layer has masks (P4).
  double x0 = 0, y0 = 0, x1 = static_cast<double>(role.width), y1 = static_cast<double>(role.height);
  A_long maskCount = 0;
  ck(masks->AEGP_GetLayerNumMasks(layer, &maskCount), "AEGP_GetLayerNumMasks(analysis)");
  if (maskCount > 0) {
    A_FloatRect r;
    std::memset(&r, 0, sizeof r);
    ck(lay->AEGP_GetLayerMaskedBounds(layer, AEGP_LTimeMode_CompTime, &ct, &r), "AEGP_GetLayerMaskedBounds");
    double m[4];
    std::memcpy(m, &r, sizeof m);  // left, top, right, bottom
    x0 = std::max(x0, m[0]);
    y0 = std::max(y0, m[1]);
    x1 = std::min(x1, m[2]);
    y1 = std::min(y1, m[3]);
  }
  const double W = static_cast<double>(comp.width), H = static_cast<double>(comp.height);
  std::vector<ClipPt> poly;
  if (x1 > x0 && y1 > y0) {
    const double cx[4] = {x0, x1, x1, x0}, cy[4] = {y0, y0, y1, y1};
    for (int i = 0; i < 4; ++i)
      poly.emplace_back(out.m.a * cx[i] + out.m.b * cy[i] + out.m.tx, out.m.c * cx[i] + out.m.d * cy[i] + out.m.ty);
    poly = clipAxis(poly, false, 0.0, true);
    if (!poly.empty()) poly = clipAxis(poly, false, W, false);
    if (!poly.empty()) poly = clipAxis(poly, true, 0.0, true);
    if (!poly.empty()) poly = clipAxis(poly, true, H, false);
  }
  double area2 = 0;
  for (std::size_t i = 0; i < poly.size(); ++i) {
    const ClipPt& p = poly[i];
    const ClipPt& q = poly[(i + 1) % poly.size()];
    area2 += p.first * q.second - q.first * p.second;
  }
  const double area = std::fabs(area2) * 0.5;
  if (poly.size() < 3 || area < 1e-9 || poly.size() > 8) {
    out.clip.n = 3;  // zero area: the engine gives this row no support
    return out;
  }
  if (area >= W * H - 1e-6) return out;  // the whole composition: the empty clip (exact identity stays identity)
  out.clip.n = static_cast<std::uint8_t>(poly.size());
  for (std::size_t i = 0; i < poly.size(); ++i) {
    out.clip.x[i] = poly[i].first;
    out.clip.y[i] = poly[i].second;
  }
  return out;
}

// The Target rows as comp ticks (C2 time basis, C11): every tick c_t = k * compFd with comp start <= c_t < comp end and
// Target layer in <= c_t < out. The Target pixel at a tick is the layer as rendered at AEGP_ConvertCompToLayerTime(c_t).
// Returns the native Target role re-expressed on those ticks: k0/n = tick ordinals round(c_t / compFd), fd/rate = the comp
// frame, te = layer time of each tick, compTime = c_t. Width, height, PAR and every native identity field are kept.
// When the Target item rate equals the comp rate and is frame aligned this is today's row set clipped to the comp.
RoleTime tickRole(SPBasicSuite* basic, const RoleTime& native, const CompGrid& comp) {
  SuiteRef<AEGP_LayerSuite9> lay(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  if (!lay) refuse("the AEGP layer suite is unavailable");
  A_Time inT{}, durT{};
  ck(lay->AEGP_GetLayerInPoint(native.layer, AEGP_LTimeMode_CompTime, &inT), "AEGP_GetLayerInPoint(Target, comp time)");
  ck(lay->AEGP_GetLayerDuration(native.layer, AEGP_LTimeMode_CompTime, &durT), "AEGP_GetLayerDuration(Target, comp time)");
  Q lo = qFromTime(inT), hi = qAdd(lo, qFromTime(durT));
  if (lo.n < 0) lo = qFromInt(0);
  if (qLess(comp.duration, hi)) hi = comp.duration;
  const std::int64_t first = qCeil(qDiv(lo, comp.fd)), end = qCeil(qDiv(hi, comp.fd));
  if (end - first < 2) refuse("the Target layer covers fewer than two frames of the composition");
  RoleTime g = native;
  g.te.clear();
  g.compTime.clear();
  g.k0 = first;
  g.n = end - first;
  g.fd = comp.fd;
  g.rate = qDiv(qFromInt(1), comp.fd);
  for (std::int64_t i = 0; i < g.n; ++i) {
    const A_Time c = qToTime(qMul(qFromInt(first + i), comp.fd));
    A_Time layerT{};
    ck(lay->AEGP_ConvertCompToLayerTime(native.layer, &c, &layerT), "AEGP_ConvertCompToLayerTime(Target tick)");
    g.te.push_back(qFromTime(layerT));
    g.compTime.push_back(c);
  }
  return g;
}

// The Target layer's native frame ordinal that a tick shows (floor of its layer time on the native grid).
std::int64_t nativeFrameAtTick(const RoleTime& native, const RoleTime& ticks, std::int64_t i) {
  return std::max(native.k0, qFloor(qDiv(ticks.te[static_cast<std::size_t>(i)], native.fd)));
}

// C11 pins: the AE Target value is a Target layer native frame; it maps to the FIRST tick showing that frame (or the LAST
// for Hold). 0 = none (the caller refuses).
bool tickOfNativeFrame(const RoleTime& native, const RoleTime& ticks, std::int64_t frame, bool last, std::int64_t& tick) {
  bool found = false;
  for (std::int64_t i = 0; i < ticks.n; ++i) {
    if (nativeFrameAtTick(native, ticks, i) != frame) continue;
    tick = ticks.k0 + i;
    found = true;
    if (!last) return true;
  }
  return found;
}

// The Custom Mask layer on the Target ticks (T14c, C7/C8). Flat 2D like the other roles (C2); its native size and pixel
// aspect come from its source item; its layer time at every tick comes from AEGP_ConvertCompToLayerTime and the tick
// is "visible" only inside the layer's comp span (outside it the mask is a transparent frame, no checkout). Any layer
// without a source item (shape, text, camera, light) is refused: it has no native raster to check out.
MaskRole makeMaskRole(SPBasicSuite* basic, AEGP_LayerH layer, AEGP_LayerIDVal id, std::int32_t stage, const CompGrid& comp,
                      const RoleTime& ticks) {
  SuiteRef<AEGP_LayerSuite9> lay(basic, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
  SuiteRef<AEGP_ItemSuite9> itm(basic, kAEGPItemSuite, kAEGPItemSuiteVersion9);
  if (!lay || !itm) refuse("the AEGP layer or item suites are unavailable");
  requireFlatLayer(basic, layer, "Mask", comp.motionBlur);
  MaskRole mask;
  mask.layerId = id;
  mask.stage = stage;
  RoleTime& g = mask.native;
  g.name = "mask";
  g.layer = layer;
  g.layerId = id;
  g.comp = comp.comp;
  AEGP_ItemH item = nullptr;
  ck(lay->AEGP_GetLayerSourceItem(layer, &item), "AEGP_GetLayerSourceItem(mask)");
  if (!item) refuse("Mask: this layer type is not supported for analysis.");
  A_long iw = 0, ih = 0;
  ck(itm->AEGP_GetItemDimensions(item, &iw, &ih), "AEGP_GetItemDimensions(mask)");
  if (iw < 1 || ih < 1) refuse("Mask: this layer has no pixels to analyse.");
  A_Ratio par;
  ck(itm->AEGP_GetItemPixelAspectRatio(item, &par), "AEGP_GetItemPixelAspectRatio(mask)");
  if (par.num <= 0 || par.den == 0) refuse("Mask: this layer reports an invalid pixel aspect ratio.");
  g.width = iw;
  g.height = ih;
  g.par = qMake(par.num, static_cast<std::int64_t>(par.den));
  g.k0 = ticks.k0;
  g.n = ticks.n;
  g.fd = ticks.fd;
  g.rate = ticks.rate;
  A_Time inT{}, durT{};
  ck(lay->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_CompTime, &inT), "AEGP_GetLayerInPoint(mask, comp time)");
  ck(lay->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_CompTime, &durT), "AEGP_GetLayerDuration(mask, comp time)");
  const Q lo = qFromTime(inT), hi = qAdd(lo, qFromTime(durT));
  for (const A_Time& c : ticks.compTime) {
    const Q at = qFromTime(c);
    mask.visible.push_back(!qLess(at, lo) && qLess(at, hi) ? 1 : 0);
    A_Time layerT{};
    A_Time ct = c;
    ck(lay->AEGP_ConvertCompToLayerTime(layer, &ct, &layerT), "AEGP_ConvertCompToLayerTime(mask tick)");
    g.te.push_back(qFromTime(layerT));
  }
  return mask;
}

// Placement and canvas equality for the pre-publication recheck (exact doubles: the same stream values give the same matrix).
bool samePlacement(const perf::Placement& a, const perf::Placement& b) {
  if (a.m.a != b.m.a || a.m.b != b.m.b || a.m.c != b.m.c || a.m.d != b.m.d || a.m.tx != b.m.tx || a.m.ty != b.m.ty ||
      a.clip.n != b.clip.n)
    return false;
  for (std::uint8_t i = 0; i < a.clip.n; ++i)
    if (a.clip.x[i] != b.clip.x[i] || a.clip.y[i] != b.clip.y[i]) return false;
  return true;
}
bool samePlacements(const std::vector<perf::Placement>& a, const std::vector<perf::Placement>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (!samePlacement(a[i], b[i])) return false;
  return true;
}
bool sameCanvas(const perf::AnalysisCanvas& a, const perf::AnalysisCanvas& b) {
  return a.width == b.width && a.height == b.height && a.par == b.par && a.tick == b.tick && a.origin == b.origin &&
         samePlacements(a.target, b.target) && samePlacements(a.source, b.source) && samePlacements(a.mask, b.mask) &&
         samePlacements(a.sourceNominal, b.sourceNominal);
}

// The mask layer's identity and tick mapping as analysed versus now (pre-publication recheck): layer, size, pixel aspect,
// the layer time of every Target tick and which ticks lie inside its comp span.
bool sameMask(const MaskRole& a, const MaskRole& b) {
  const RoleTime& x = a.native;
  const RoleTime& y = b.native;
  if (a.layerId != b.layerId || a.stage != b.stage || x.width != y.width || x.height != y.height || x.par.n != y.par.n ||
      x.par.d != y.par.d || a.visible != b.visible || x.te.size() != y.te.size())
    return false;
  for (std::size_t i = 0; i < x.te.size(); ++i)
    if (x.te[i].n != y.te[i].n || x.te[i].d != y.te[i].d) return false;
  return true;
}

// The whole analysis canvas of the containing comp. `nominal` = one Source placement per donor, evaluated at the comp time
// where that donor plays at 100 % stretch, clamped into the comp (initial FastSolve proxy only, D1). The mask placements
// (Custom Mask only, `mask` non-null) are one per Target tick through the same transform path as the Target.
perf::AnalysisCanvas buildCompCanvas(SPBasicSuite* basic, const CompGrid& comp, const RoleTime& targetNative, const RoleTime& targetTicks,
                                     const RoleTime& source, const AEGP_LayerH sourceLayer, std::size_t donorCount,
                                     const MaskRole* mask = nullptr) {
  perf::AnalysisCanvas canvas;
  canvas.width = static_cast<std::uint32_t>(comp.width);
  canvas.height = static_cast<std::uint32_t>(comp.height);
  canvas.par = perf::Rate{comp.par.n, comp.par.d};
  canvas.tick = perf::Rate{comp.fd.n, comp.fd.d};  // one comp frame
  canvas.origin = perf::kCanvasOriginAe;
  for (std::size_t i = 0; i < targetTicks.compTime.size(); ++i) {
    const A_Time& ct = targetTicks.compTime[i];
    canvas.target.push_back(layerPlacementAt(basic, targetNative.layer, targetNative, comp, ct, "Target"));
    canvas.source.push_back(layerPlacementAt(basic, sourceLayer, source, comp, ct, "Source"));
    if (mask) canvas.mask.push_back(layerPlacementAt(basic, mask->native.layer, mask->native, comp, ct, "Mask"));
  }
  const Q last = qSub(comp.duration, comp.fd);
  for (std::size_t j = 0; j < donorCount; ++j) {
    Q at = qFromTime(source.compTime[std::min(j, source.compTime.size() - 1)]);
    if (at.n < 0) at = qFromInt(0);
    if (qLess(last, at)) at = last;
    canvas.sourceNominal.push_back(layerPlacementAt(basic, sourceLayer, source, comp, qToTime(at), "Source"));
  }
  return canvas;
}
