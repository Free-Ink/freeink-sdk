#pragma once
// Price each component and select a non-overlapping set of uses for each glyph.

#include "shifted.h"
struct Penalty {
  float x, y, ax, ay;
};
struct Placement {
  int module;
  Mask bits;
  float price;
  int dx, dy;
};
struct Use {
  int g;
  Placement p;
};
struct Classifier {
  Miner& base;
  float beta;
  int grid, reach;
  vector<vector<int>> ids;
  vector<float> direct;
  vector<int> count;
  vector<vector<int>> targets;
  vector<vector<Use>> assigned;
  vector<Penalty> weights;
  vector<vector<Placement>> choices;
  vector<vector<Piece>>& defs;
  Classifier(Miner& base, float beta)
      : base(base),
        beta(beta),
        grid(base.grid),
        reach(base.reach),
        ids(base.model.shapes.size()),
        direct(strokes.size()),
        count(base.plan.defs.size()),
        targets(glyphs.size()),
        assigned(count.size()),
        weights(strokes.size()),
        choices(glyphs.size()),
        defs(base.plan.defs) {
    for (int i = 0; i < strokes.size(); i++) {
      int k = base.model.id[i];
      auto a = strokes[i].box;
      ids[k].push_back(i);
      float sx = k == H ? .14f : k == VV ? 1.45f : k == GAP || k == SOLID ? 1.12f : .82f;
      float sy = k == VV ? .14f : k == H ? 1.45f : k == GAP || k == SOLID ? 1.12f : .82f;
      float area = clamp((a.w + a.h) * .002f, .45f, 2.0f);
      sx *= area * beta;
      sy *= area * beta;
      weights[i] = {sx, sy, sx * (k == VV ? .58f : .24f), sy * (k == H ? .58f : .24f)};
      direct[i] = base.model.direct[i] + 1.0f;
    }
    for (auto& row : base.plan.list)
      for (auto code : row) ++count[code & 0x3ffff];
  }
  Box box(Piece item) const {
    auto [k, q] = item;
    auto [x, y, w, h] = q;
    x *= grid;
    y *= grid;
    w *= k == VV ? strokeStep : grid;
    h *= k == H ? strokeStep : grid;
    if (k == H) y -= h / 2;
    if (k == VV) x -= w / 2;
    return {x, y, w, h};
  }
  static float sq(float a) { return a * a; }
  static float cx(const Box& a, const Box& b) { return (a.x - b.x) + .5f * (a.w - b.w); }
  static float cy(const Box& a, const Box& b) { return (a.y - b.y) + .5f * (a.h - b.h); }
  float energy(int j, const Box& b, int dx = 0, int dy = 0) const {
    auto a = strokes[j].box;
    auto w = weights[j];
    return w.x * sq(cx(a, b) - dx) + w.y * sq(cy(a, b) - dy) + w.ax * sq(a.w - b.w) + w.ay * sq(a.h - b.h);
  }
  float definition(int d) const {
    float sum = 0;
    for (auto& k : defs[d]) sum += base.model.direct[ids[k.shape].front()] - .8f;
    return sum + 7;
  }
  void singleton(int g, int i) {
    auto a = strokes[i].box;
    Piece item = base.quant(base.model.id[i], {double(a.x), double(a.y), double(a.w), double(a.h)});
    float cost = direct[i] + energy(i, box(item));
    choices[g].push_back({-i - 1, flag(base.pos[i]), cost, 0, 0});
  }
  void match(int d, int g, int anchor, int first, float price) {
    const auto& q = glyphs[g];
    const auto& list = defs[d];
    int n = list.size();
    auto org = box(list[anchor]);
    auto ref = strokes[first].box;
    float x = cx(ref, org), y = cy(ref, org);
    int tol = base.t;
    if (abs(x) > reach + tol * 2 || abs(y) > reach + tol * 2 || abs(ref.w - org.w) > tol * 2 ||
        abs(ref.h - org.h) > tol * 2)
      return;
    float cost = 0, ax = 0, ay = 0, wx = 0, wy = 0, available = 0;
    Mask mask = flag(base.pos[first]);
    int selected[36];
    int left = 0, right = 1001, bottom = -250, top = 940;
    int lo = -5000, hi = 5000, low = -5000, high = 5000;
    for (int p = 0; p < n; p++) {
      auto v = list[p];
      Box b = box(v);
      int best = first;
      if (p != anchor) {
        float value = 1.e8f;
        best = -1;
        for (int i = 0; i < q.n; ++i)
          if (!(mask & flag(i))) {
            int j = q.first + i;
            if (base.model.id[j] != v.shape) continue;
            float e = energy(j, b, round(x), round(y));
            if (e < value) {
              best = j;
              value = e;
            }
          }
        if (best < 0 || value > 150) return;
        mask |= flag(base.pos[best]);
      }
      selected[p] = best;
      auto a = strokes[best].box;
      auto w = weights[best];
      ax += w.x * cx(a, b);
      ay += w.y * cy(a, b);
      wx += w.x;
      wy += w.y;
      cost += energy(best, b);
      available += direct[best];
      lo = max(lo, left - b.x);
      hi = min(hi, right - b.right());
      low = max(low, bottom - b.y);
      high = min(high, top - b.top());
    }
    float best = cost;
    int dx = 0, dy = 0;
    auto test = [&](int xx, int yy) {
      if (xx < lo || xx > hi || yy < low || yy > high) return;
      float movement = (xx || yy) ? (xx && yy ? 8.5f : 5.75f) : 0.f;
      float v = cost - 2 * (xx * ax + yy * ay) + wx * xx * xx + wy * yy * yy + movement;
      if (v < best) {
        best = v;
        dx = xx;
        dy = yy;
      }
    };
    if (reach > 0 && cost > 5.f) {
      int xx = round(ax / (grid * wx)) * grid, yy = round(ay / (grid * wy)) * grid;
      test(xx, 0);
      test(0, yy);
      test(xx, yy);
    }
    if (price + best > available + 1) return;
    for (int p = 0; p < n; p++) {
      auto s = strokes[selected[p]].box, b = box(list[p]);
      float dx1 = abs(cx(s, b) - dx), dy1 = abs(cy(s, b) - dy);
      if (dx1 > (list[p].shape == H ? 64 : 34) || dy1 > (list[p].shape == VV ? 64 : 34)) return;
    }
    choices[g].push_back({d, mask, price + best, dx, dy});
  }
  void prepare(int iter) {
    vector<int> anchor(count.size());
    vector<float> price(count.size());
    int total = 0;
    for (int d = 0; d < count.size(); ++d) total += max(0, count[d]);
    for (auto& row : targets) row.clear();
    for (int d = 0; d < count.size(); ++d) {
      if (count[d] < 2) continue;
      auto& dfn = defs[d];
      float cost = definition(d);
      price[d] = log2f(float(total) / count[d]) + .65f + cost * (iter == 0 ? .68f : iter == 1 ? .84f : 1.0f) / count[d];
      int a = 0;
      for (int p = 1; p < dfn.size(); ++p)
        if (ids[dfn[p].shape].size() < ids[dfn[a].shape].size()) a = p;
      anchor[d] = a;
      auto b = box(dfn[a]);
      int k = dfn[a].shape;
      int t = base.t;
      for (int i : ids[k]) {
        const auto& u = strokes[i].box;
        if (glyphs[base.owner[i]].n < dfn.size()) continue;
        if (abs(u.w - b.w) > (k == H    ? t * 2
                              : k == VV ? 14
                                        : t) ||
            abs(u.h - b.h) > (k == VV  ? t * 2
                              : k == H ? 14
                                       : t))
          continue;
        if (abs(u.x - b.x) > 2 * t + reach || abs(u.y - b.y) > 2 * t + reach) continue;
        targets[base.owner[i]].push_back(d * 64 + base.pos[i]);
      }
    }
    parallel(glyphs.size(), [&](int g) {
      auto q = glyphs[g];
      choices[g].clear();
      for (int i = 0; i < q.n; i++) singleton(g, q.first + i);
      for (int v : targets[g]) {
        int d = v >> 6;
        match(d, g, anchor[d], q.first + (v & 63), price[d]);
      }
    });
  }
  struct Option {
    Placement p;
    float gain;
  };
  void solveGlyph(int g) {
    auto& options = choices[g];
    int n = glyphs[g].n;
    vector<Placement> single(options.begin(), options.begin() + n);
    for (auto& v : options)
      if (pop(v.bits) == 1 && v.price < single[bit(v.bits)].price) single[bit(v.bits)] = v;
    vector<Option> multi;
    for (auto& v : options)
      if (pop(v.bits) > 1) {
        float gain = -v.price;
        for (Mask m = v.bits; m; m &= m - 1) gain += single[bit(m)].price;
        if (gain > .01f) multi.push_back({v, gain});
      }
    sort(multi.begin(), multi.end(), [](const Option& a, const Option& b) {
      if (a.p.bits != b.p.bits) return a.p.bits < b.p.bits;
      if (a.gain != b.gain) return a.gain > b.gain;
      return a.p.module < b.p.module;
    });
    multi.erase(unique(multi.begin(), multi.end(), [](auto& a, auto& b) { return a.p.bits == b.p.bits; }), multi.end());
    Mask unionMasks = 0;
    for (auto& v : multi) unionMasks |= v.p.bits;
    vector<vector<int>> covers(n);
    for (int i = 0; i < multi.size(); ++i) covers[bit(multi[i].p.bits)].push_back(i);
    unordered_map<Mask, pair<float, int>> memo;
    auto solve = [&](auto&& self, Mask mask) -> float {
      if (!mask) return 0;
      if (auto it = memo.find(mask); it != memo.end()) return it->second.first;
      int k = bit(mask);
      float value = self(self, mask & (mask - 1));
      int use = -1;
      for (int i : covers[k]) {
        auto& v = multi[i];
        if ((v.p.bits & mask) != v.p.bits) continue;
        float gain = self(self, mask ^ v.p.bits) + v.gain;
        if (gain > value) {
          value = gain;
          use = i;
        }
      }
      memo[mask] = {value, use};
      return value;
    };
    solve(solve, unionMasks);
    options.clear();
    Mask all = flag(n) - 1;
    while (unionMasks) {
      int use = memo[unionMasks].second;
      if (use < 0) {
        unionMasks &= unionMasks - 1;
        continue;
      }
      auto p = multi[use].p;
      options.push_back(p);
      all ^= p.bits;
      unionMasks ^= p.bits;
    }
    for (; all; all &= all - 1) options.push_back(single[bit(all)]);
  }
  void update(bool last) {
    for (auto& row : assigned) row.clear();
    int nr = 0, nl = 0, mov = 0;
    float score = 0;
    for (int g = 0; g < choices.size(); ++g) {
      for (auto& p : choices[g]) {
        score += p.price;
        if (p.module < 0) {
          nl++;
          continue;
        }
        nr++;
        mov += p.dx || p.dy;
        assigned[p.module].push_back({g, p});
      }
    }
    int used = 0, points = 0;
    for (int d = 0; d < count.size(); ++d) {
      auto& use = assigned[d];
      count[d] = use.size();
      if (count[d] < 2) continue;
      used++;
      points += defs[d].size();
      auto& dfn = defs[d];
      vector<array<double, 4>> sums(dfn.size());

      for (auto [g, p] : use) {
        Mask bits = p.bits;
        for (int j = 0; j < dfn.size(); j++) {
          int best = -1;
          float closest = 1e9;
          auto b = box(dfn[j]);
          for (auto v = bits; v; v &= v - 1) {
            int i = glyphs[g].first + bit(v);
            if (base.model.id[i] != dfn[j].shape) continue;
            float value = energy(i, b, p.dx, p.dy);
            if (value < closest) {
              closest = value;
              best = i;
            }
          }
          assert(best >= 0);
          bits ^= flag(base.pos[best]);
          Box a = strokes[best].box;
          sums[j][0] += a.x - p.dx;
          sums[j][1] += a.y - p.dy;
          sums[j][2] += a.w;
          sums[j][3] += a.h;
        }
      }
      for (int j = 0; j < sums.size(); j++) {
        auto q = sums[j];
        for (auto& v : q) v /= use.size();
        Piece revised = base.quant(dfn[j].shape, q);
        Box b = box(revised);
        bool valid = true;
        for (auto& occ : use) {
          auto p = occ.p;
          if (b.x + p.dx < 0 || b.right() + p.dx > 1000 || b.y + p.dy < -250 || b.top() + p.dy > 940) {
            valid = false;
            break;
          }
        }
        if (valid) dfn[j] = revised;
      }
    }
    printf("%d refs, %d shifted, %d inline. %d defs %d terms, quality score %.1f %.2fs\n", nr, mov, nl, used, points,
           score / 8000, seconds());
    fflush(stdout);
    if (!last) return;
    Plan out;
    out.list.resize(glyphs.size());
    vector<int> rank(count.size(), -1);
    for (int g = 0; g < choices.size(); ++g)
      for (auto p : choices[g]) {
        int d = p.module;
        if (d < 0 || count[d] == 1) {
          for (Mask m = p.bits; m; m &= m - 1) {
            int i = glyphs[g].first + bit(m);
            auto b = strokes[i].box;
            out.list[g].push_back(out.defs.size());
            out.defs.push_back({base.quant(base.model.id[i], {double(b.x), double(b.y), double(b.w), double(b.h)})});
          }
        } else {
          if (rank[d] < 0) {
            rank[d] = out.defs.size();
            out.defs.push_back(defs[d]);
          }
          auto value =
              unsigned(rank[d]) | ((unsigned(p.dx / grid) & 127) << 18) | ((unsigned(p.dy / grid) & 127) << 25);
          out.list[g].push_back(int(value));
        }
      }
    base.plan = std::move(out);
  }
  void optimize(int rounds) {
    for (int i = 0; i < rounds; ++i) {
      prepare(i);
      parallel(glyphs.size(), [&](int g) { solveGlyph(g); });
      update(i + 1 == rounds);
    }
  }
};
