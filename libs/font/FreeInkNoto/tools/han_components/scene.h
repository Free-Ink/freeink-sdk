#pragma once
// Assign component instances to source contours and write the selected geometry to the packer.

#include "shifted.h"
struct Element {
  int k;
  array<int, 4> q;
};
struct Entity {
  int part, dx, dy;
};
struct Scene {
  int grid;
  vector<vector<Point>> shapes;
  vector<Element> terms;
  vector<vector<int>> parts, programs;
  vector<Entity> entities;
  vector<pair<int, int>> links;
  Box placement(const Element& t, int dx = 0, int dy = 0) const {
    int k = t.k;
    auto [x, y, w, h] = t.q;
    x = (x + dx) * grid;
    y = (y + dy) * grid;
    w *= k == VV ? strokeStep : grid;
    h *= k == H ? strokeStep : grid;
    if (k == H) y -= h / 2;
    if (k == VV) x -= w / 2;
    return {x, y, w, h};
  }
  void save(string path) {
    FILE* f = fopen(path.c_str(), "wb");
    assert(f);
    putone(f, grid);
    putone(f, int(shapes.size()));
    for (auto& shape : shapes) {
      putone(f, int(shape.size()));
      for (auto p : shape) {
        putone(f, uint8_t(p.x));
        putone(f, uint8_t(p.y));
        putone(f, uint8_t(p.on));
      }
    }
    putone(f, int(parts.size()));
    for (auto& d : parts) {
      putone(f, int(d.size()));
      for (int i : d) {
        putone(f, terms[i].k);
        putone(f, terms[i].q);
      }
    }
    putone(f, int(programs.size()));
    for (auto& list : programs) {
      putone(f, int(list.size()));
      for (auto id : list) {
        auto e = entities[id];
        assert(abs(e.dx) < 64 && abs(e.dy) < 64 && e.part < 262144);
        unsigned code = e.part | ((unsigned(e.dx) & 127) << 18) | ((unsigned(e.dy) & 127) << 25);
        putone(f, code);
      }
    }
    fclose(f);
    f = fopen((path + ".link").c_str(), "wb");
    assert(f);
    for (auto [a, b] : links) {
      putone(f, a);
      putone(f, b);
    }
    fclose(f);
  }
  vector<vector<pair<int, int>>> actual;
  void assign() {
    vector<Feature> bank(shapes.size());
    for (int k = 4; k < shapes.size(); k++) {
      auto pts = polygon(shapes[k]);
      for (auto& p : pts) {
        p = p * (1.f / 255);
      }
      bank[k].init(pts);
    }
    actual.resize(glyphs.size());
    auto sq = [](float x) { return x * x; };
    float peak = 0;
    for (int g = 0; g < glyphs.size(); g++) {
      auto q = glyphs[g];
      auto [a, b] = links[g];
      vector<pair<int, int>> ids;
      for (int p : {b, a})
        if (p >= 0)
          for (int j : programs[p])
            for (int i : parts[entities[j].part]) ids.emplace_back(i, j);
      assert(ids.size() == q.n);
      auto cost = [&](int i, int j) {
        int n = q.first + i;
        auto [s, p] = ids[j];
        auto e = entities[p];
        auto& t = terms[s];
        Box b = strokes[n].box, c = placement(t, e.dx, e.dy);
        if (!strokes[n].rect && t.k < 4) return 1e8f;
        float shape = t.k >= 4 && strokes[n].rect ? 4000.f
                      : t.k < 4                   ? ((rectClass(n) == t.k) ? 0.f : 100000.f)
                                                  : bank[t.k].diff(samples[n].feature) * 18000;
        return shape + sq(c.x - b.x) + sq(c.right() - b.right()) + sq(c.y - b.y) + sq(c.top() - b.top());
      };
      // Rectangular linear assignment, one row per original contour.
      int n = q.n;
      float u[40] = {}, v[40] = {};
      int who[40] = {}, way[40] = {};
      for (int i = 1; i <= n; i++) {
        int j0 = 0;
        who[j0] = i;
        float minv[40];
        fill(minv, minv + n + 1, 1e9f);
        bool used[40] = {};
        do {
          int i0 = who[j0], j1 = -1;
          used[j0] = true;
          float delta = 1e10f;
          for (int j = 1; j <= n; j++)
            if (!used[j]) {
              float cur = cost(i0 - 1, j - 1) - u[i0] - v[j];
              if (cur < minv[j]) {
                minv[j] = cur;
                way[j] = j0;
              }
              if (minv[j] < delta) {
                delta = minv[j];
                j1 = j;
              }
            }
          for (int j = 0; j <= n; j++)
            if (used[j]) {
              u[who[j]] += delta;
              v[j] -= delta;
            } else
              minv[j] -= delta;
          j0 = j1;
        } while (who[j0]);
        do {
          int j1 = way[j0];
          who[j0] = who[j1];
          j0 = j1;
        } while (j0);
      }
      actual[g].resize(n);
      for (int j = 0; j < n; j++) {
        int i = who[j + 1] - 1;
        actual[g][i] = ids[j];
        peak = max(peak, cost(i, j));
      }
    }
    printf("peak %.1f, ready %.2fs\n", peak, seconds());
    fflush(stdout);
  }
};
