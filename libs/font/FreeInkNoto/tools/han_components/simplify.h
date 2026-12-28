#pragma once
// Drop redundant quadratic control points from the shared shapes before final validation.

#include "compiler.h"
// Prune control points only if the entire contour remains close at its largest use.
void simplify(Compiler& scene, float tolerance) {
  int n = scene.shapes.size();
  vector<Box> bounds(n);
  for (auto& t : scene.terms)
    if (t.k >= 4) {
      auto box = scene.placement(t, 0, 0);
      auto& b = bounds[t.k];
      b.w = max(b.w, box.w);
      b.h = max(b.h, box.h);
    }
  int prev = 0, next = 0;
  for (auto& s : scene.shapes) prev += s.size();
  parallel(n, [&](int k) {
    if (k < 4) return;
    auto& shape = scene.shapes[k];
    auto b = bounds[k];
    auto path = [&](const vector<Point>& p) {
      auto v = polygon(p);
      for (auto& r : v) {
        r.x *= b.w / 255.f;
        r.y *= b.h / 255.f;
      }
      Path a;
      a.init(v);
      return a;
    };
    const auto src = path(shape);
    while (shape.size() > 3) {
      float best = tolerance * tolerance;
      vector<Point> chosen;
      for (int i = 0; i < shape.size(); ++i) {
        auto candidate = shape;
        candidate.erase(candidate.begin() + i);
        auto a = find_if(candidate.begin(), candidate.end(), [](auto p) { return p.on; });
        if (a == candidate.end()) continue;
        rotate(candidate.begin(), a, candidate.end());
        auto reduced = path(candidate);
        float loss = src.dist(reduced, best);
        if (loss >= best) continue;
        loss = max(loss, reduced.dist(src, best));
        if (loss >= best) continue;
        if (abs(src.area - reduced.area) > abs(src.area) * .018f) continue;
        chosen = std::move(candidate);
        best = loss;
      }
      if (chosen.empty()) break;
      shape = std::move(chosen);
    }
  });
  for (auto& s : scene.shapes) next += s.size();
  printf("retained %d / %d controls at %.2f (%.2fs)\n", next, prev, tolerance, seconds());
}
