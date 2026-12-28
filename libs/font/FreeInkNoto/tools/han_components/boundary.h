#pragma once
#include "scene.h"

// A short edge sweeps out roughly length times perpendicular displacement in ink.
// Record the projection once so trial placements only evaluate a linear expression.
struct Boundary {
  struct Sample {
    float x, y, width, height, offset;
  };
  vector<Sample> samples;

  float loss(const Box& b) const {
    float sum = 0;
    for (auto p : samples) sum += abs(p.x * b.x + p.y * b.y + p.width * b.w + p.height * b.h + p.offset);
    return sum;
  }

  static V nearest(const Path& source, V point) {
    V result{};
    float best = 1.e9f;
    for (const auto& edge : source.segs) {
      V p = edge.a + edge.d * clamp((point - edge.a).dot(edge.d) * edge.inv, 0.f, 1.f);
      float distance = (p - point).sq();
      if (distance < best) {
        best = distance;
        result = p;
      }
    }
    return result;
  }

  template <class Visibility>
  void fit(const Box& b, const vector<V>& shape, const Path& source, Visibility visibility) {
    Path path;
    path.scale(shape, b.w, b.h);
    for (const auto& edge : path.segs) {
      float length = sqrtf(edge.d.sq());
      if (length < .01f) continue;
      int count = max(1, int(ceilf(length / 28.f)));
      for (int i = 0; i < count; ++i) {
        V at = edge.a + edge.d * ((i + .5f) / count);
        V p = nearest(source, at);
        float scale = .012f * visibility(at) / count;
        float x = -edge.d.y * scale, y = edge.d.x * scale;
        samples.push_back({x, y, x * at.x / b.w, y * at.y / b.h, -x * (b.x + p.x) - y * (b.y + p.y)});
      }
    }
  }
};
