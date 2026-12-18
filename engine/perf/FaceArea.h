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

// Still face rule: how far the face (all landmarks) or the mouth (the 40 lip landmarks) moved between two neighbouring plate pictures, as a
// share of the face size (square root of the landmark box area); the head's own shift stays in. -1 = no value (no face on one of the two).
float faceMovement(const std::vector<FaceObservation>& before, const std::vector<FaceObservation>& now, bool lips);

// Per plate row: true where the median of the movement over the rows r-2..r+2 (rows with a value) is under kStillMovement.
std::vector<char> stillRows(const std::vector<float>& movement);

}  // namespace shiftloom::ma::perf
