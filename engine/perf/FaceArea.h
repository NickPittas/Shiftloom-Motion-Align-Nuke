// The face or mouth area of one plate picture, from the landmarks of the face worker (plan ma2-face-lips-two-pass-plan-r2 D2).
#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "engine/perf/Face.h"

namespace shiftloom::ma::perf {

// One grown hull per face (up to two) in picture pixels; empty = no face on this picture.
using AreaHulls = std::vector<std::vector<cv::Point2f>>;

// Face: the hull of all 478 landmarks grown by 1.15 about the mean of the hull points. Lips: the hull of the 40 lip landmarks, 2.2.
AreaHulls faceAreaHulls(const std::vector<FaceObservation>& faces, bool lips);

// The hulls united and filled (255 inside) at width x height; an empty `hulls` gives an empty Mat (no limit on that picture).
cv::Mat faceAreaPlane(const AreaHulls& hulls, int width, int height);

}  // namespace shiftloom::ma::perf
