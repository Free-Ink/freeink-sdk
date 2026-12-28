#pragma once
// Enforce the reader crossing limit and repair contacts or excessive ink error.

#include "protect.h"

struct Compiler : Protect {
  bool validRaster(const vector<Item>& v) const {
    // A control polygon bounds the number of scan-line crossings. Most
    // drawings can skip the exhaustive check here. The SDK repeats it later.
    Outline out{};
    for (auto t : v) add(out, t);
    int events[1024]{};
    int first = 1024, last = -1;
    auto edge = [&](int a, int b, int count = 1) {
      if (a > b) swap(a, b);
      int lo = clamp((a + 256) >> 1, 0, 1023), hi = clamp((b + 257) >> 1, 0, 1023);
      first = min(first, lo);
      last = max(last, hi);
      events[lo] += count;
      events[hi] -= count;
    };
    int p = 0;
    for (int j = 0; j < out.strokes; j++) {
      if (out.kind[j] < 2) {
        edge(out.y[p], out.y[p + 1], 2);
        p += 2;
      } else {
        int n = out.kind[j] - 1;
        for (int k = 0; k < n; k++) edge(out.y[p + k], out.y[p + (k + 1) % n]);
        p += n;
      }
    }
    int sum = 0, peak = 0;
    for (int i = first; i <= last; i++) {
      sum += events[i];
      peak = max(sum, peak);
    }
    if (peak <= 22) return true;
    freeink::inktype::BandWorkspace<12> work;
    for (int px = 47; px >= 8; px--) {
      int top = (940 * px + 999) / 1000;
      uint8_t data[900];
      Outline copy = out;
      if (!freeink::noto::han::raster(copy, px, top, px + 2, top + (px + 3) / 4, work, data, 22)) return false;
    }
    return true;
  }
  bool fixPeak(int g) {
    auto& row = plans[g];
    if (validRaster(row)) return true;
    const auto& src = expected[g];
    auto& result = produced[g];
    int best = 1 << 30, which = -1;
    Element chosen;
    Canvas c;
    initCanvas(g, c);
    for (int j = 0; j < c.n; j++) {
      auto v = row[j];
      auto& t = terms[v.index];
      auto move = t.q;
      move[0] += v.dx;
      move[1] += v.dy;
      auto work = row;
      work[j] = {trial + g, 0, 0, -1, 0};
      for (auto q : {move, aligned(glyphs[g].first + j, t.k).q})
        for (int y = -5; y <= 5; y++)
          for (int h = -4; h <= 4; h++) {
            Step s{0, y, 0, h};
            auto& temp = terms[trial + g];
            temp = {t.k, q};
            for (int k = 0; k < 4; k++) temp.q[k] += s[k];
            if (!valid(temp, 0, 0, g)) continue;
            Tile mask;
            tile(mask, temp);
            if (failed(c, j, mask) || !validRaster(work)) continue;
            Outline out{};
            for (auto& it : work) add(out, it);
            MaskInk img;
            if (!raster(out, g, img) || lowest(g, img) <= .05) continue;
            int e = src.distance(img);
            if (e < best) {
              which = j;
              best = e;
              chosen = temp;
              result = std::move(img);
            }
          }
    }
    printf("edge limit drawing %d, local repair %d\n", g, which);
    if (which < 0) return false;
    int index = variable + glyphs[g].first + which;
    terms[index] = chosen;
    row[which] = {index, 0, 0, -1, 0};
    return true;
  }
  void enforce(float marginTarget, float maxError) {
    auto bad = duplicates();
    vector<int> fixed(glyphs.size()), left(glyphs.size());
    parallel(plans.size(), [&](int g) {
      auto& plan = plans[g];
      const auto& ref = expected[g];
      auto& ink = produced[g];
      int n = plan.size();
      Canvas c;
      initCanvas(g, c);
      array<int, 36> idx;
      for (int step = 0; step < n; step++) {
        int count = violations(c, idx);
        float margin = lowest(g, ink);
        if (!count && margin >= marginTarget && ref.distance(ink) <= maxErrorFor(g, maxError) * ref.sum && !bad[g])
          break;
        float cost = 1e9;
        int which = -1;
        MaskInk keep;
        for (int j = 0; j < n; j++) {
          if (count && !idx[j]) continue;
          int i = glyphs[g].first + j;
          if (plan[j].index == exact + i) continue;
          int candidate = precise(i);
          Tile t;
          tile(t, terms[candidate]);
          int gain = idx[j] - failed(c, j, t);
          Outline out{};
          for (int k = 0; k < n; k++) add(out, k == j ? Item{candidate, 0, 0, -1, 0} : plan[k]);
          MaskInk r;
          if (!raster(out, g, r)) continue;
          float price = double(ref.distance(r)) / ref.sum + max(.0f, marginTarget - lowest(g, r)) * 4 - gain;
          if (price >= cost) continue;
          cost = price;
          which = j;
          keep = std::move(r);
        }
        if (which < 0) break;
        int id = precise(glyphs[g].first + which);
        plan[which] = {id, 0, 0, -1, 0};
        tile(c.tiles[which], terms[id]);
        ink = std::move(keep);
        ++fixed[g];
        bad[g] = 0;
      }
      left[g] = violations(c, idx);
      if (left[g]) {
        for (int j = 0; j < n; j++)
          for (int k = 0; k < j; ++k)
            if (Relation::loss(c.required[j][k], c.tiles[j], c.tiles[k]) >= 28)
              printf("still %d in %d between %d and %d want %d got %d\n", left[g], g, j, k, c.required[j][k],
                     Relation::touching(c.tiles[j], c.tiles[k]));
      }
      if (!fixPeak(g)) {
        fprintf(stderr, "Cannot render drawing %d within the scanline budget\n", g);
        abort();
      }
    });
    bad = duplicates();
    printf("extra precise %d, remaining contact faults %d, duplicate masks %d (%.2fs)\n",
           accumulate(fixed.begin(), fixed.end(), 0), accumulate(left.begin(), left.end(), 0),
           accumulate(bad.begin(), bad.end(), 0), seconds());
  }
};
