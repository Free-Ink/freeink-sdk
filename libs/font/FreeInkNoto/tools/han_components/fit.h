#pragma once
#include "sample.h"
// The first four shape codes are rectangles: horizontal, vertical, solid, and counter.
constexpr int H = 0, VV = 1, SOLID = 2, GAP = 3, SHAPE = 4;
struct Model {
  float shapeTol;
  int tol, grid;
  vector<int> id, direct;
  vector<vector<Point>> shapes;
};
struct Match {
  int ref;
  float cost;
};
int rectClass(int i) {
  auto& b = strokes[i].box;
  if (samples[i].feature.proportion < 0) return GAP;
  if (min(b.w, b.h) > 90 || max(b.w, b.h) < 90) return SOLID;
  return b.w > b.h ? H : VV;
}
float bookCost(int i) { return strokes[i].points.size() * 17 + 24; }
void learn(Model& m) {
  const float cut = m.shapeTol * m.shapeTol;
  int total = int(strokes.size());
  m.id.assign(total, -1);
  vector<int> order;
  for (int i = 0; i < total; i++) {
    if (strokes[i].rect)
      m.id[i] = rectClass(i);
    else
      order.push_back(i);
  }
  mt19937 gen(777);
  for (size_t n = order.size(); n > 1; --n) swap(order[n - 1], order[gen() % n]);
  stable_sort(order.begin(), order.end(),
              [](int x, int y) { return strokes[x].points.size() < strokes[y].points.size(); });
  Bank bank;

  for (int i : order) {
    int selected = -1;
    for (auto [d, j] : bank.nearest(i, 18)) {
      if (compare(i, bank.refs[j], cut) < cut) {
        selected = j;
        break;
      }
    }
    if (selected < 0) {
      bank.add(i);
    }
  }
  printf("%zu initial shapes at %.1f, %.2fs\n", bank.refs.size(), m.shapeTol, seconds());
  fflush(stdout);
  int n = bank.refs.size();
  vector<vector<Match>> options(total);
  parallel(order.size(), [&](int ii) {
    int i = order[ii];
    auto& choices = options[i];
    for (auto [v, j] : bank.nearest(i, 36)) {
      float d = compare(i, bank.refs[j], cut);
      if (d < cut) choices.push_back({j, d / cut});
    }
    if (choices.empty()) {
      int best = -1;
      float cost = cut;
      for (int j = 0; j < n; j++) {
        float d = compare(i, bank.refs[j], cost);
        if (d < cost) {
          cost = d;
          best = j;
        }
      }
      assert(best >= 0);
      choices.push_back({best, cost / cut});
    }
  });
  // Prefer the same common shape for instances within the geometric threshold.
  vector<int> count(n, 1), which(total, -1);
  for (int pass = 0; pass < 5; pass++) {
    vector<int> next(n);
    for (auto i : order) {
      float best = 1.e8f;
      int use = -1;
      for (auto [j, d] : options[i]) {
        float cost = 6 * d - log2f(float(count[j] + .25f));
        if (pass > 0 && !count[j]) continue;
        if (cost < best) {
          use = j;
          best = cost;
        }
      }
      assert(use >= 0);
      ++next[use];
      which[i] = use;
    }
    count = std::move(next);
  }
  // A rare contour can be omitted if all its uses have other affordable matches.
  vector<vector<int>> users(n);
  for (int i : order) users[which[i]].push_back(i);
  vector<int> remove(n);
  iota(remove.begin(), remove.end(), 0);
  sort(remove.begin(), remove.end(), [&](int a, int b) { return std::pair(count[a], a) < std::pair(count[b], b); });
  for (int j : remove)
    if (count[j]) {
      float price = 0;
      vector<int> alternatives;
      for (int i : users[j]) {
        float own = 0, alt = 1e8;
        int k = -1;
        for (auto [r, d] : options[i])
          if (count[r]) {
            float cost = 20 * d - log2f(float(count[r]));
            if (r == j)
              own = cost;
            else if (cost < alt) {
              alt = cost;
              k = r;
            }
          }
        price += alt - own;
        if (k < 0) break;
        alternatives.push_back(k);
      }
      if (price >= bookCost(bank.refs[j]) * .65f || alternatives.size() != users[j].size()) continue;
      for (int l = 0; l < alternatives.size(); ++l) {
        int i = users[j][l], k = alternatives[l];
        which[i] = k;
        users[k].push_back(i);
        count[k]++;
      }
      count[j] = 0;
    }
  vector<int> types(n, -1);
  m.shapes.resize(SHAPE);
  for (int i = 0; i < total; i++)
    if (!strokes[i].rect) {
      int j = which[i], source = bank.refs[j];
      if (types[j] < 0) {
        types[j] = m.shapes.size();
        vector<Point> shape;
        auto b = strokes[source].box;
        for (auto p : strokes[source].points)
          shape.push_back({((p.x - b.x) * 255 + b.w / 2) / b.w, ((p.y - b.y) * 255 + b.h / 2) / b.h, p.on});
        m.shapes.push_back(std::move(shape));
      }
      m.id[i] = types[j];
    }
  vector<int> freq(m.shapes.size());
  for (int k : m.id) ++freq[k];
  size_t pts = 0;
  double bits = 0;
  for (int i = 0; i < freq.size(); ++i) {
    pts += m.shapes[i].size();
    if (freq[i]) bits += log2(double(total) / freq[i]) * freq[i];
  }
  for (int k : m.id) {
    int coordinates = k < 2 ? int(3 * log2(800. / m.grid) + 1) : int(4 * log2(720. / m.grid) - 1);
    m.direct.push_back(coordinates + clamp(int(.5 + log2(double(total) / freq[k])), 1, 14));
  }
  printf("%zu final shapes, %zu pts, %.2f KB, H %.2f KB. %.2fs\n", m.shapes.size() - 4, pts,
         (pts * 17 + freq.size() * 24) / 8e3, bits / 8e3, seconds());
  fflush(stdout);
}
