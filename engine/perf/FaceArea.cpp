#include "engine/perf/FaceArea.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace shiftloom::ma::perf {

namespace {

// FACE_LANDMARKS_LIPS of MediaPipe: every start and end index, sorted, unique.
constexpr std::array<int, 40> kLips = {0,   13,  14,  17,  37,  39,  40,  61,  78,  80,  81,  82,  84,  87,  88,  91,  95,  146, 178, 181,
                                       185, 191, 267, 269, 270, 291, 308, 310, 311, 312, 314, 317, 318, 321, 324, 375, 402, 405, 409, 415};

// Inside the measured gap: still faces move 0.003-0.010 of the face size per frame (median of 5 rows), talking or turning faces 0.012 and more.
constexpr float kStillMovement = 0.0105f;
constexpr int kStillSpread = 2;  // rows each side of a row in the median
constexpr int kStillHold = 2;    // rows each side that a still row also holds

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

float faceMovement(const std::vector<FaceObservation>& before, const std::vector<FaceObservation>& now, bool lips) {
  const std::size_t pairs = std::min(before.size(), now.size());
  if (pairs == 0) return -1.0f;
  float worst = 0.0f;
  for (std::size_t f = 0; f < pairs; ++f) {
    const auto& a = before[f].xyz;
    const auto& b = now[f].xyz;
    if (a.size() != b.size() || b.empty()) return -1.0f;
    std::vector<cv::Point2f> box;
    for (const auto& p : b) box.emplace_back(p[0], p[1]);
    const cv::Rect2f rect = cv::boundingRect(box);
    const float size = std::sqrt(rect.width * rect.height);
    if (!(size > 0.0f)) return -1.0f;
    double sum = 0.0;
    int count = 0;
    const auto add = [&](std::size_t i) {
      sum += std::hypot(b[i][0] - a[i][0], b[i][1] - a[i][1]);
      ++count;
    };
    if (lips)
      for (const int i : kLips) add(static_cast<std::size_t>(i));
    else
      for (std::size_t i = 0; i < b.size(); ++i) add(i);
    worst = std::max(worst, static_cast<float>(sum / count) / size);
  }
  return worst;
}

std::vector<char> stillRows(const std::vector<float>& movement) {
  const int n = static_cast<int>(movement.size());
  std::vector<char> still(movement.size(), 0);
  for (int r = 0; r < n; ++r) {
    std::vector<float> v;
    for (int k = std::max(0, r - kStillSpread); k <= std::min(n - 1, r + kStillSpread); ++k)
      if (movement[static_cast<std::size_t>(k)] >= 0.0f) v.push_back(movement[static_cast<std::size_t>(k)]);
    if (v.empty()) continue;
    std::sort(v.begin(), v.end());
    const float median = v.size() % 2 ? v[v.size() / 2] : 0.5f * (v[v.size() / 2 - 1] + v[v.size() / 2]);
    still[static_cast<std::size_t>(r)] = median < kStillMovement ? 1 : 0;
  }
  // A still row also holds the rows next to it: the body can start to move one or two rows before the face does.
  std::vector<char> grown = still;
  for (int r = 0; r < n; ++r)
    if (still[static_cast<std::size_t>(r)])
      for (int k = std::max(0, r - kStillHold); k <= std::min(n - 1, r + kStillHold); ++k) grown[static_cast<std::size_t>(k)] = 1;
  return grown;
}

}  // namespace shiftloom::ma::perf
