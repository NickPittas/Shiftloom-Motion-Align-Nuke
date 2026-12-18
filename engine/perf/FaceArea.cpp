#include "engine/perf/FaceArea.h"

#include <array>

#include <opencv2/imgproc.hpp>

namespace shiftloom::ma::perf {

namespace {

// FACE_LANDMARKS_LIPS of MediaPipe: every start and end index, sorted, unique.
constexpr std::array<int, 40> kLips = {0,   13,  14,  17,  37,  39,  40,  61,  78,  80,  81,  82,  84,  87,  88,  91,  95,  146, 178, 181,
                                       185, 191, 267, 269, 270, 291, 308, 310, 311, 312, 314, 317, 318, 321, 324, 375, 402, 405, 409, 415};

}  // namespace

AreaHulls faceAreaHulls(const std::vector<FaceObservation>& faces, bool lips) {
  const float grow = lips ? 2.2f : 1.15f;
  AreaHulls out;
  for (const FaceObservation& face : faces) {
    std::vector<cv::Point2f> points;
    if (lips) {
      for (const int i : kLips) points.emplace_back(face.xyz[static_cast<std::size_t>(i)][0], face.xyz[static_cast<std::size_t>(i)][1]);
    } else {
      for (const auto& p : face.xyz) points.emplace_back(p[0], p[1]);
    }
    std::vector<cv::Point2f> hull;
    cv::convexHull(points, hull);
    cv::Point2f centre(0, 0);
    for (const cv::Point2f& p : hull) centre += p;
    centre *= 1.0f / static_cast<float>(hull.size());
    for (cv::Point2f& p : hull) p = centre + (p - centre) * grow;
    out.push_back(std::move(hull));
  }
  return out;
}

cv::Mat faceAreaPlane(const AreaHulls& hulls, int width, int height) {
  if (hulls.empty()) return cv::Mat();
  cv::Mat plane = cv::Mat::zeros(height, width, CV_8UC1);
  for (const std::vector<cv::Point2f>& hull : hulls) {
    std::vector<cv::Point> corners;
    for (const cv::Point2f& p : hull) corners.emplace_back(static_cast<int>(p.x), static_cast<int>(p.y));
    cv::fillConvexPoly(plane, corners, cv::Scalar(255));
  }
  return plane;
}

}  // namespace shiftloom::ma::perf
