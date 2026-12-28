#pragma once
// Find sets of contours that recur after a small translation, even in a different order.

#include "fit.h"

constexpr int strokeStep = 4;
using Mask = uint64_t;
inline int pop(Mask bits) { return __builtin_popcountll(bits); }
inline int bit(Mask bits) { return __builtin_ctzll(bits); }
inline Mask flag(int i) { return Mask(1) << i; }
struct Site {
  int g;
  int dx, dy;
  Mask mask;
};
struct Candidate {
  int g;
  Mask mask;
  vector<Site> use;
  float score = 0;
};
struct Atom {
  int g, i;
};
struct Hit {
  int a, b, x, y, limitX, limitY;
};
struct Joined {
  Mask a, b;
  int dx, dy;
};
struct Piece {
  int shape;
  array<int, 4> coords;
};
struct Plan {
  vector<vector<Piece>> defs;
  vector<vector<int>> list;
};
struct Miner {
  const Model& model;
  int t, grid, reach;
  float exponent;
  vector<int> owner, pos;
  vector<vector<Atom>> neighbors;
  vector<float> price;
  vector<vector<Candidate>> pool;
  vector<Mask> done;
  Plan plan;
  Miner(const Model& m, int d, float e)
      : model(m),
        t(m.tol),
        grid(m.grid),
        reach(d),
        exponent(e),
        owner(strokes.size()),
        pos(strokes.size()),
        neighbors(strokes.size()),
        price(strokes.size()),
        pool(glyphs.size()),
        done(glyphs.size()) {
    plan.list.resize(glyphs.size());
    for (int g = 0; g < glyphs.size(); g++) {
      auto q = glyphs[g];
      for (int u = 0; u < q.n; u++) {
        owner[q.first + u] = g;
        pos[q.first + u] = u;
      }
    }
  }
  int id(int g, int p) const { return glyphs[g].first + p; }
  float score(const Candidate& q, int n, int moved) const {
    if (n < 2) return -1;
    float literal = 0, direct = 0;
    for (Mask bits = q.mask; bits; bits &= bits - 1) {
      int i = id(q.g, bit(bits));
      literal += model.direct[i];
      direct += price[i];
    }
    float ref = log2f(100000.f / n) + 1.f;
    return (n * (direct - ref) - literal - 7.f - moved * 8) / powf(pop(q.mask), exponent);
  }
  bool match(int i, int j, Hit& p) const {
    if (model.id[i] != model.id[j]) return false;
    int k = model.id[i];
    const Box a = strokes[i].box, b = strokes[j].box;
    int dw = abs(a.w - b.w), dh = abs(a.h - b.h);
    if (dw > (k == VV ? 12 : k == H ? t * 2 : t) || dh > (k == H ? 12 : k == VV ? t * 2 : t)) return false;
    p.a = pos[i];
    p.b = pos[j];
    p.x = b.x - a.x + (b.w - a.w) / 2;
    p.y = b.y - a.y + (b.h - a.h) / 2;
    p.limitX = (k == H ? t * 2 : k == VV ? (t * 2) / 3 : t) - dw / 2;
    p.limitY = (k == VV ? t * 2 : k == H ? (t * 2) / 3 : t) - dh / 2;
    return true;
  }
  void enumerate(int g, const vector<vector<int>>& banks) {
    auto q = glyphs[g];
    thread_local vector<vector<Hit>> pairs(glyphs.size());
    vector<int> near;
    for (int i = q.first; i < q.first + q.n; ++i) {
      const auto& b = strokes[i].box;
      auto& single = neighbors[i];
      Hit p;
      for (int j : banks[model.id[i]]) {
        if (abs(b.x - strokes[j].box.x) > reach + t * 2 || abs(b.y - strokes[j].box.y) > reach + t * 2) continue;
        if (owner[j] == g || !match(i, j, p)) continue;
        if (abs(p.x) > p.limitX + reach || abs(p.y) > p.limitY + reach) continue;
        if (abs(p.x) <= p.limitX && abs(p.y) <= p.limitY) single.push_back({owner[j], pos[j]});
        auto& v = pairs[owner[j]];
        if (v.empty()) near.push_back(owner[j]);
        v.push_back(p);
      }
      float n = single.size() + 1, bits = model.direct[i];
      price[i] = min(bits, log2f(102400.f / n) + 2.f + (bits + 5) / n) + .85f;
    }
    vector<Mask> masks;
    vector<pair<int, Joined>> list;
    vector<Joined> hits;
    for (int h : near) {
      auto& v = pairs[h];
      if (v.size() < 2) {
        v.clear();
        continue;
      }
      hits.clear();
      auto attempt = [&](int dx, int dy) {
        Joined m{0, 0, dx, dy};
        for (auto& a : v) {
          if ((m.a & flag(a.a)) || (m.b & flag(a.b))) continue;
          if (abs(dx - a.x) > a.limitX || abs(dy - a.y) > a.limitY) continue;
          m.a |= flag(a.a);
          m.b |= flag(a.b);
        }
        if (pop(m.a) < 2) return;
        for (auto& old : hits)
          if ((old.a & m.a) == m.a) return;
        hits.push_back(m);
      };
      attempt(0, 0);
      if (reach > 0) {
        for (int i = 1; i < v.size(); ++i)
          for (int j = 0; j < i; j++) {
            auto& a = v[i];
            auto& b = v[j];
            if (a.a == b.a || a.b == b.b) continue;
            int lx = max({-reach, a.x - a.limitX, b.x - b.limitX}), hx = min({reach, a.x + a.limitX, b.x + b.limitX});
            if (lx > hx) continue;
            int ly = max({-reach, a.y - a.limitY, b.y - b.limitY}), hy = min({reach, a.y + a.limitY, b.y + b.limitY});
            if (ly > hy) continue;
            if (lx <= 0 && hx >= 0 && ly <= 0 && hy >= 0 && v.size() == 2) continue;
            int x = clamp((a.x + b.x) / 2, lx, hx), y = clamp((a.y + b.y) / 2, ly, hy);
            attempt(x, y);
          }
      }
      for (auto p : hits) {
        masks.push_back(p.a);
        list.emplace_back(h, p);
      }
      v.clear();
    }
    auto uniqueMasks = [&]() {
      sort(masks.begin(), masks.end());
      masks.erase(unique(masks.begin(), masks.end()), masks.end());
    };
    uniqueMasks();
    if (masks.size() < 110) {
      auto uniq = masks;
      for (auto a : uniq)
        if (pop(a) > 2)
          for (auto b : uniq) {
            if (a <= b) break;
            if (pop(a & b) > 1) masks.push_back(a & b);
          }
      uniqueMasks();
    }
    auto& queue = pool[g];
    for (Mask mask : masks) {
      Candidate p{g, mask, {{g, 0, 0, mask}}};
      int moved = 0;
      for (auto& [h, r] : list) {
        if ((r.a & mask) != mask || p.use.back().g == h) continue;
        Mask copy = 0;
        if (mask == r.a)
          copy = r.b;
        else
          for (auto a = mask; a; a &= a - 1) {
            int i = id(g, bit(a));
            Hit v;
            for (auto b = r.b & ~copy; b; b &= b - 1) {
              int j = id(h, bit(b));
              if (match(i, j, v) && abs(v.x - r.dx) <= v.limitX && abs(v.y - r.dy) <= v.limitY) {
                copy |= flag(v.b);
                break;
              }
            }
          }
        if (pop(copy) != pop(mask)) continue;
        p.use.push_back({h, r.dx, r.dy, copy});
        moved += r.dx || r.dy;
      }
      p.score = score(p, p.use.size(), moved);
      if (p.score > 0) queue.push_back(std::move(p));
    }
  }
  void search() {
    vector<vector<int>> banks(model.shapes.size());
    for (int i = 0; i < strokes.size(); i++) banks[model.id[i]].push_back(i);
    parallel(glyphs.size(), [&](int g) { enumerate(g, banks); });
    long count = 0, total = 0;
    for (auto& v : pool) {
      count += v.size();
      for (auto& p : v) total += p.use.size();
    }
    printf("%ld possible modules, %ld uses (%.2fs)\n", count, total, seconds());
    fflush(stdout);
  }
  Piece quant(int k, array<double, 4> sum) const {
    double q = grid;
    auto rnd = [](double x) { return int(round(x)); };
    int w = max(1, rnd(sum[2] / q)), h = max(1, rnd(sum[3] / q));
    int x = rnd((sum[0] + .5 * sum[2]) / q - .5 * w), y = rnd((sum[1] + .5 * sum[3]) / q - .5 * h);
    if (k == H) {
      y = rnd((sum[1] + .5 * sum[3]) / q);
      h = rnd(sum[3] / strokeStep);
    }
    if (k == VV) {
      x = rnd((sum[0] + .5 * sum[2]) / q);
      w = rnd(sum[2] / strokeStep);
    }
    int maxY = int(940 / q), minY = -int(250 / q);
    if (k != VV) {
      w = min(w, int(1000 / q));
      x = clamp(x, 0, int(1000 / q) - w);
    }
    if (k != H) {
      h = min(h, maxY - minY);
      y = clamp(y, minY, maxY - h);
    }
    return {k, {x, y, w, h}};
  }
  void install(int g, Mask mask, vector<Site>& uses) {
    const int n = pop(mask);
    vector<vector<int>> sites(uses.size());
    for (int a = 0; a < uses.size(); ++a) {
      const Site r = uses[a];
      Mask left = r.mask;
      for (auto b = mask; b; b &= b - 1) {
        int orig = id(g, bit(b)), found = -1;
        for (auto u = left; u; u &= u - 1) {
          int j = id(r.g, bit(u));
          Hit v;
          if (match(orig, j, v) && abs(v.x - r.dx) <= v.limitX && abs(v.y - r.dy) <= v.limitY) {
            found = j;
            break;
          }
        }
        assert(found >= 0);
        left ^= flag(pos[found]);
        sites[a].push_back(found);
      }
    }
    auto& definition = plan.defs.emplace_back();
    vector<array<double, 4>> sums(n);
    auto compute = [&]() {
      fill(sums.begin(), sums.end(), array<double, 4>{});
      for (int a = 0; a < uses.size(); ++a)
        for (int i = 0; i < n; i++) {
          Box b = strokes[sites[a][i]].box;
          sums[i][0] += b.x - uses[a].dx;
          sums[i][1] += b.y - uses[a].dy;
          sums[i][2] += b.w;
          sums[i][3] += b.h;
        }
      for (auto& p : sums)
        for (auto& v : p) v /= uses.size();
    };
    for (int iter = 0; iter < 3 && reach && uses.size() > 1; iter++) {
      compute();
      for (int a = 0; a < uses.size(); ++a) {
        double x = 0, y = 0, wx = 0, wy = 0;
        for (int i = 0; i < n; i++) {
          int j = sites[a][i], k = model.id[j];
          auto b = strokes[j].box;
          double fx = k == H ? .15 : k == VV ? 1.4 : 1., fy = k == VV ? .15 : k == H ? 1.4 : 1.;
          x += fx * (b.x - sums[i][0] + .5 * (b.w - sums[i][2]));
          wx += fx;
          y += fy * (b.y - sums[i][1] + .5 * (b.h - sums[i][3]));
          wy += fy;
        }
        auto shift = [&](double x) { return int(abs(x) < (n == 1 ? t * .36 : t * .22) ? 0 : round(x / grid)) * grid; };
        uses[a].dx = shift(x / wx);
        uses[a].dy = shift(y / wy);
      }
    }
    compute();
    for (int i = 0; i < n; i++) definition.push_back(quant(model.id[sites[0][i]], sums[i]));
    for (auto& r : uses) {
      assert(!(done[r.g] & r.mask));
      done[r.g] |= r.mask;
      int idx = plan.defs.size() - 1;
      assert(idx < 262144 && abs(r.dx / grid) < 64 && abs(r.dy / grid) < 64);
      unsigned v = idx | ((unsigned(r.dx / grid) & 127) << 18) | ((unsigned(r.dy / grid) & 127) << 25);
      plan.list[r.g].push_back(int(v));
    }
  }
  void solve() {
    priority_queue<tuple<float, int, int>> pq;
    for (int g = 0; g < pool.size(); g++)
      for (int j = 0; j < pool[g].size(); j++) pq.emplace(pool[g][j].score, g, j);
    while (!pq.empty()) {
      auto [v, g, j] = pq.top();
      pq.pop();
      auto& q = pool[g][j];
      vector<Site> live;
      int moved = 0;
      for (auto& r : q.use)
        if (!(done[r.g] & r.mask)) {
          live.push_back(r);
          moved += r.dx || r.dy;
        }
      float value = score(q, live.size(), moved);
      if (value <= 0) continue;
      if (value < v - .02) {
        pq.emplace(value, g, j);
        continue;
      }
      install(g, q.mask, live);
    }
    printf("%zu selected groups %.2fs\n", plan.defs.size(), seconds());
    fflush(stdout);
    pool.clear();
    priority_queue<pair<int, int>> queue;
    auto live = [&](int i) { return !(done[owner[i]] & flag(pos[i])); };
    auto count = [&](int i) {
      int n = 0;
      for (auto a : neighbors[i]) n += live(id(a.g, a.i));
      return n;
    };
    for (int i = 0; i < strokes.size(); i++)
      if (live(i)) {
        int n = count(i);
        if (n > 0) queue.emplace(n, i);
      }
    while (!queue.empty()) {
      auto [n, i] = queue.top();
      queue.pop();
      if (!live(i)) continue;
      int now = count(i);
      if (!now || (now + 1) * (model.direct[i] - 15) < model.direct[i] + 8) continue;
      if (now < n) {
        queue.emplace(now, i);
        continue;
      }
      vector<Site> occ{{owner[i], 0, 0, flag(pos[i])}};
      for (auto v : neighbors[i])
        if (live(id(v.g, v.i))) occ.push_back({v.g, 0, 0, flag(v.i)});
      install(owner[i], flag(pos[i]), occ);
    }
    printf("including singles %zu\n", plan.defs.size());
    for (int i = 0; i < strokes.size(); i++)
      if (live(i)) {
        vector<Site> occ{{owner[i], 0, 0, flag(pos[i])}};
        install(owner[i], flag(pos[i]), occ);
      }
    printf("total %zu %.2fs\n", plan.defs.size(), seconds());
  }
};
