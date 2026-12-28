#pragma once
// Use the firmware rasterizer to compare fitted contours with their source at four sizes.

#include <span>

#include "noto/HanRaster.h"
#include "scene.h"
struct Item {
  int index, dx, dy, entity, slot;
};
struct MaskInk {
  vector<uint8_t> pix;
  int sum = 0;
  int distance(const MaskInk& other) const {
    assert(pix.size() == other.pix.size());
    int v = 0;
    for (int i = 0; i < pix.size(); ++i) v += abs(int(pix[i]) - other.pix[i]);
    return v;
  }
};
struct Display : Scene {
  struct Outline {
    unsigned points, strokes;
    int16_t x[512], y[512], low[36], high[36];
    uint8_t kind[36];
  };
  vector<vector<Item>> plans;
  vector<MaskInk> expected, produced;
  vector<vector<int>> paired;
  void init() {
    plans.resize(glyphs.size());
    expected.resize(glyphs.size());
    produced.resize(glyphs.size());
    paired.resize(glyphs.size());
    for (auto& r : routes)
      for (auto g : r.gs)
        for (auto h : r.gs)
          if (h != g && find(paired[g].begin(), paired[g].end(), h) == paired[g].end()) paired[g].push_back(h);
    for (int g = 0; g < glyphs.size(); g++) {
      auto& list = plans[g];
      for (auto [term, e] : actual[g]) {
        auto a = entities[e];
        int slot = find(parts[a.part].begin(), parts[a.part].end(), term) - parts[a.part].begin();
        list.push_back({term, a.dx, a.dy, e, slot});
      }
    }
  }
  static void point(Outline& out, int x, int y, int on) {
    assert(out.points < 512);
    out.x[out.points] = x * 2 + on;
    out.y[out.points++] = y;
  }
  void add(Outline& out, const Item& v) const {
    auto& t = terms[v.index];
    auto b = placement(t, v.dx, v.dy);
    if (t.k < 4) {
      out.kind[out.strokes++] = t.k == GAP;
      point(out, b.x, b.y, 1);
      point(out, b.right(), b.top(), 1);
    } else {
      auto& s = shapes[t.k];
      out.kind[out.strokes++] = s.size() + 1;
      for (auto p : s)
        point(out, b.x + ((b.w * 257 * p.x + 32768) >> 16), b.y + ((b.h * 257 * p.y + 32768) >> 16), p.on);
    }
  }
  void original(Outline& out, int g, int j) const {
    auto& s = strokes[glyphs[g].first + j];
    out.kind[out.strokes++] = s.points.size() + 1;
    for (auto& p : s.points) point(out, p.x, p.y, p.on);
  }
  static constexpr int sizes[] = {17, 23, 29, 47};
  bool raster(const Outline& src, int g, MaskInk& result, std::span<const int> pixels = sizes) const {
    freeink::inktype::BandWorkspace<12> work;
    int id = 4096 + glyphs[g].key;
    result.pix.clear();
    result.sum = 0;
    for (int px : pixels) {
      auto box = freeink::noto::han::box(id, px);
      int w = box.width, h = box.height, top = box.top;
      uint8_t data[900];
      Outline copy = src;
      if (!freeink::noto::han::raster<12, 40>(copy, px, top, w, h, work, data, 18)) return false;
      size_t start = result.pix.size();
      result.pix.resize(start + w * h);
      for (int i = 0; i < w * h; i++) {
        unsigned q = (data[i / 4] >> (6 - 2 * (i & 3))) & 3;
        result.pix[start + i] = q;
        result.sum += q;
      }
    }
    return true;
  }
  void renderAll(bool source = false) {
    parallel(glyphs.size(), [&](int g) {
      if (source) {
        Outline o{};
        for (int j = 0; j < glyphs[g].n; j++) original(o, g, j);
        assert(raster(o, g, expected[g]));
      }
      Outline o{};
      for (auto& item : plans[g]) add(o, item);
      assert(raster(o, g, produced[g]));
    });
  }
  float margin(int g, const MaskInk& candidate, int h) const {
    return float(candidate.distance(expected[h]) - candidate.distance(expected[g])) /
           max(1, expected[g].distance(expected[h]));
  }
  void report() {
    int fail = 0, low = 0, n = 0;
    vector<float> errors;
    long ink = 0, error = 0;
    for (int g = 0; g < glyphs.size(); g++) {
      int d = expected[g].distance(produced[g]);
      ink += expected[g].sum;
      error += d;
      errors.push_back(float(d) / expected[g].sum);
      for (int h : paired[g]) {
        auto v = margin(g, produced[g], h);
        fail += v <= 0;
        low += v <= .05;
        ++n;
      }
    }
    sort(errors.begin(), errors.end());
    printf("error %.2f%% p95 %.2f%% p99 %.2f%% max %.2f%%, margin <=0 %d <=.05 %d of %d (%.2fs)\n", 100. * error / ink,
           100 * errors[errors.size() * 95 / 100], 100 * errors[errors.size() * 99 / 100], 100 * errors.back(), fail,
           low, n, seconds());
    fflush(stdout);
  }
  vector<int> duplicates() const {
    vector<int> index(plans.size()), bad(index.size());
    iota(index.begin(), index.end(), 0);
    sort(index.begin(), index.end(), [&](int a, int b) { return produced[a].pix < produced[b].pix; });
    for (int i = 1; i < index.size(); i++)
      if (produced[index[i]].pix == produced[index[i - 1]].pix) bad[index[i]] = bad[index[i - 1]] = 1;
    return bad;
  }
  // Check each size for regional siblings and any close matches added by distinguish().
  vector<int> lostForms() const {
    vector<int> lost(plans.size());
    parallel(plans.size(), [&](int g) {
      auto mask = [&](int id, int px, bool source) {
        Outline outline{};
        if (source) {
          for (int j = 0; j < glyphs[id].n; ++j) original(outline, id, j);
        } else {
          for (const auto& item : plans[id]) add(outline, item);
        }
        MaskInk ink;
        const int size[] = {px};
        assert(raster(outline, id, ink, size));
        return ink.pix;
      };
      for (int h : paired[g]) {
        for (int px = 17; px <= 47; ++px) {
          if (mask(g, px, false) == mask(h, px, false) && mask(g, px, true) != mask(h, px, true)) {
            lost[g] = px;
            return;
          }
        }
      }
    });
    return lost;
  }
  float lowest(int g, const MaskInk& v) {
    float low = 1;
    for (int h : paired[g]) low = min(low, margin(g, v, h));
    return low;
  }
};
