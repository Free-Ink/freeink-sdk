#pragma once
// Read the compiler input and index normalized contours for nearest-neighbor searches.

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <numeric>
#include <queue>
#include <random>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>
using namespace std;
using Clock = chrono::steady_clock;
auto began = Clock::now();
double seconds() { return chrono::duration<double>(Clock::now() - began).count(); }
template <class Fn>
void parallel(int count, Fn fn, int workers = 8) {
  vector<thread> threads;
  atomic<int> id(0);
  for (int k = 0; k < workers; k++)
    threads.emplace_back([&]() {
      for (int at; (at = id.fetch_add(64)) < count;)
        for (int i = at; i < min(count, at + 64); ++i) fn(i);
    });
  for (auto& t : threads) t.join();
}
template <class T>
T readone(FILE* f) {
  T x;
  assert(fread(&x, sizeof(x), 1, f) == 1);
  return x;
}
template <class T>
void putone(FILE* f, const T& x) {
  assert(fwrite(&x, sizeof(x), 1, f) == 1);
}
struct Point {
  int x, y, on;
};
struct Box {
  int x, y, w, h;
  int right() const { return x + w; }
  int top() const { return y + h; }
};
struct Stroke {
  Box box;
  vector<Point> points;
  bool rect = false;
};
struct Glyph {
  int key;
  int first, n;
};
struct Route {
  int key;
  array<int, 3> gs;
};
vector<Stroke> strokes;
vector<Glyph> glyphs;
vector<Route> routes;
void load(const char* path) {
  strokes.clear();
  glyphs.clear();
  routes.clear();
  FILE* f = fopen(path, "rb");
  assert(f);
  unsigned drawingCount = readone<unsigned>(f), keyCount = readone<unsigned>(f);
  for (unsigned i = 0; i < keyCount; i++) {
    int key = readone<uint16_t>(f);
    Route r{key};
    for (auto& g : r.gs) {
      g = readone<uint16_t>(f);
      assert(g < drawingCount);
    }
    routes.push_back(r);
  }
  for (unsigned g = 0; g < drawingCount; g++) {
    int key = readone<uint16_t>(f), n = readone<uint8_t>(f);
    assert(n > 0 && n <= 36);
    glyphs.push_back({key, int(strokes.size()), n});
    for (int j = 0; j < n; j++) {
      int l = readone<uint8_t>(f);
      assert(l >= 3 && l <= 254);
      Stroke s{};
      int x1 = 10000, y1 = 10000, x2 = -10000, y2 = -10000;
      for (int k = 0; k < l; k++) {
        int x = readone<int16_t>(f), y = readone<int16_t>(f), on = readone<uint8_t>(f);
        s.points.push_back({x, y, on});
        x1 = min(x, x1);
        y1 = min(y, y1);
        x2 = max(x, x2);
        y2 = max(y, y2);
      }
      s.box = {x1, y1, x2 - x1, y2 - y1};
      assert(s.points[0].on && x2 > x1 && y2 > y1);
      s.rect = l == 4;
      for (auto q : s.points)
        if (!q.on || (q.x != x1 && q.x != x2) || (q.y != y1 && q.y != y2)) s.rect = false;
      strokes.push_back(std::move(s));
    }
  }
  assert(fgetc(f) == EOF);
  fclose(f);
}
struct V {
  float x, y;
  V operator+(V b) const { return {x + b.x, y + b.y}; }
  V operator-(V b) const { return {x - b.x, y - b.y}; }
  V operator*(float s) const { return {x * s, y * s}; }
  float dot(V b) const { return x * b.x + y * b.y; }
  float sq() const { return dot(*this); }
};
void curve(vector<V>& out, V a, V b, V c) {
  if ((a + c - b * 2).sq() < 16) {
    out.push_back(c);
    return;
  }
  V ab = (a + b) * .5f, bc = (b + c) * .5f, m = (ab + bc) * .5f;
  curve(out, a, ab, m);
  curve(out, m, bc, c);
}
vector<V> polygon(const vector<Point>& pts) {
  vector<V> out;
  V cur{float(pts[0].x), float(pts[0].y)}, ctrl;
  bool pending = false;
  for (unsigned i = 1; i <= pts.size(); i++) {
    auto a = pts[i % pts.size()];
    V p{float(a.x), float(a.y)};
    if (a.on) {
      if (pending)
        curve(out, cur, ctrl, p);
      else
        out.push_back(p);
      cur = p;
      pending = false;
    } else {
      if (pending) {
        V m = (ctrl + p) * .5f;
        curve(out, cur, ctrl, m);
        cur = m;
      }
      ctrl = p;
      pending = true;
    }
  }
  return out;
}
struct Segment {
  V a, d;
  float inv;
  Segment(V a, V b) : a(a), d(b - a), inv(1.f / max(d.sq(), 1e-10f)) {}
  float distance(V p) const {
    V v = p - a;
    return (v - d * clamp(v.dot(d) * inv, 0.f, 1.f)).sq();
  }
};
struct Path {
  vector<V> verts;
  vector<Segment> segs;
  float area = 0;
  void init(const vector<V>& points) {
    verts = points;
    segs.clear();
    V prev = points.back();
    area = 0;
    for (auto p : points) {
      segs.emplace_back(prev, p);
      area += p.x * prev.y - p.y * prev.x;
      prev = p;
    }
    area *= .5f;
  }
  void scale(const vector<V>& normalized, float w, float h) {
    verts.resize(normalized.size());
    segs.clear();
    V prev{normalized.back().x * w, normalized.back().y * h};
    for (unsigned j = 0; j < normalized.size(); j++) {
      auto u = normalized[j];
      V p{u.x * w, u.y * h};
      verts[j] = p;
      segs.emplace_back(prev, p);
      prev = p;
    }
  }
  float nearest(V p) const {
    float best = 1.e8;
    for (auto& seg : segs) best = min(best, seg.distance(p));
    return best;
  }
  float dist(const Path& other, float cut) const {
    float d = 0;
    for (auto& seg : segs) {
      float v = other.nearest(seg.a);
      if (v >= cut) return v;
      d = max(d, v);
      if (seg.d.sq() > 2500) {
        float v = other.nearest(seg.a + seg.d * .5f);
        if (v >= cut) return v;
        d = max(d, v);
      }
    }
    return d;
  }
};
struct Feature {
  alignas(16) float feat[20];
  float proportion;
  void init(const vector<V>& norm) {
    Path scaled;
    scaled.init(norm);
    int n = 0;
    for (float y : {0.f, .33f, .67f, 1.f})
      for (float x : {0.f, .33f, .67f, 1.f}) {
        feat[n++] = sqrt(scaled.nearest({x, y}));
      }
    proportion = scaled.area;
    feat[16] = scaled.area * .3f;
    feat[17] = sqrt(scaled.nearest({.5f, .5f}));
    feat[18] = sqrt(scaled.nearest({.5f, .15f}));
    feat[19] = sqrt(scaled.nearest({.5f, .85f}));
  }
  float diff(const Feature& other) const {
    float v = 0;
    for (int i = 0; i < 20; i++) {
      float t = feat[i] - other.feat[i];
      v += t * t;
    }
    return v;
  }
};
// Two contours may have nearby edges but different ink, for example one
// frame versus two narrow frames. Reject such matches before clustering.
struct Silhouette {
  uint32_t rows[32]{};
  int area = 0;
  void init(const vector<V>& norm) {
    auto prev = norm.back();
    for (auto v : norm) {
      V a = prev, b = v;
      prev = v;
      if (a.y > b.y) swap(a, b);
      int lo = clamp(int(ceil(a.y * 32 - .5f)), 0, 32);
      int hi = clamp(int(ceil(b.y * 32 - .5f)), 0, 32);
      for (int j = lo; j < hi; j++) {
        float on = a.x * 32 + (j + .5f - a.y * 32) * (b.x - a.x) / (b.y - a.y);
        int c = clamp(int(ceil(on - .5f)), 0, 32);
        rows[j] ^= c == 32 ? 0xffffffffu : (1u << c) - 1;
      }
    }
    for (auto r : rows) area += __builtin_popcount(r);
  }
  float distance(const Silhouette& v) const {
    int d = 0;
    for (int i = 0; i < 32; i++) d += __builtin_popcount(rows[i] ^ v.rows[i]);
    return 2.f * d / max(1, area + v.area);
  }
};
struct Sample {
  Silhouette mask;
  Path local;
  vector<V> norm;
  Feature feature;
  void init(const Stroke& s) {
    vector<V> pts = polygon(s.points);
    for (auto& p : pts) {
      p.x -= s.box.x;
      p.y -= s.box.y;
      norm.push_back({p.x / s.box.w, p.y / s.box.h});
    }
    local.init(pts);
    feature.init(norm);
    mask.init(norm);
  }
};
vector<Sample> samples;
void prepare() {
  samples.resize(strokes.size());
  parallel(strokes.size(), [](int i) { samples[i].init(strokes[i]); });
}
float maxShapeLoss;
float compare(int i, int j, float limit) {
  auto& box = strokes[i].box;
  auto& orig = samples[i];
  auto& src = samples[j];
  if (!(orig.feature.proportion * src.feature.proportion > 0.f)) return 1e6;
  if (fabs(src.feature.proportion / orig.feature.proportion - 1.f) > .25) return 1e6;
  thread_local Path scaled;
  scaled.scale(src.norm, box.w, box.h);
  float v = orig.local.dist(scaled, limit);
  if (v >= limit) return v;
  v = max(v, scaled.dist(orig.local, limit));
  if (v >= limit) return v;
  float d = orig.mask.distance(src.mask);
  return d > maxShapeLoss ? 1e6f : v + 2350.f * d * d;
}
struct Bank {
  vector<Feature> feats;
  vector<int> refs;
  void add(int i) {
    refs.push_back(i);
    feats.push_back(samples[i].feature);
  }
  vector<pair<float, int>> nearest(int i, int k) const {
    auto& f = samples[i].feature;
    vector<pair<float, int>> near;
    float high = 1.e8;
    near.reserve(k + 1);
    for (int j = 0; j < feats.size(); j++) {
      auto& r = feats[j];
      float v = f.diff(r);
      if (v >= high) continue;
      near.emplace_back(v, j);
      push_heap(near.begin(), near.end());
      if (near.size() > k) {
        pop_heap(near.begin(), near.end());
        near.pop_back();
      }
      if (near.size() == k) high = near.front().first;
    }
    sort_heap(near.begin(), near.end());
    return near;
  }
};
