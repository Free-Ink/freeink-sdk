#pragma once
// Replace ambiguous placements or contours with more precise, glyph-specific ones.

#include "ink.h"

// Repair the tail of the distribution locally, after common contours and
// modules have converged. Check the actual SDK render for each accepted move.
float extraLimit;
float maxErrorFor(int g, float cap) {
  if (glyphs[g].key >= 20976) return min(cap, extraLimit);
  return cap;
}
struct Protect : Tune {
  int originals, exact, variable, trial;
  void reserve() {
    originals = shapes.size();
    exact = terms.size();
    variable = exact + strokes.size();
    trial = variable + strokes.size();
    terms.resize(trial + glyphs.size());
    shapes.resize(originals + strokes.size());
    sign.resize(shapes.size());
    contours.resize(shapes.size());
  }
  int precise(int i) {
    int k = originals + i;
    if (shapes[k].empty()) {
      const auto& s = strokes[i];
      auto b = s.box;
      int x = int(floor(double(b.x) / grid)), y = int(floor(double(b.y) / grid));
      int w = int(ceil(double(b.right()) / grid)) - x, h = int(ceil(double(b.top()) / grid)) - y;
      assert(x >= 0);
      for (auto p : s.points)
        shapes[k].push_back(
            {int(round(255. * (p.x - x * grid) / (grid * w))), int(round(255. * (p.y - y * grid) / (grid * h))), p.on});
      contours[k] = polygon(shapes[k]);
      for (auto& v : contours[k]) v = v * (1.f / 255);
      sign[k] = samples[i].local.area > 0 ? 1 : -1;
      terms[exact + i] = {k, {x, y, w, h}};
    }
    return exact + i;
  }
  static int failed(const Canvas& c, int j, const Tile& t) {
    int n = 0;
    for (int k = 0; k < c.n; k++)
      if (c.required[j][k] && Relation::loss(c.required[j][k], t, c.tiles[k]) >= 28) n++;
    return n;
  }
  static int violations(const Canvas& c, array<int, 36>& involved) {
    int n = 0;
    for (int j = 0; j < c.n; j++) n += involved[j] = failed(c, j, c.tiles[j]);
    return n / 2;
  }
  Element aligned(int i, int k) const {
    auto b = strokes[i].box;
    int w = max(1, int(round(double(b.w) / (k == VV ? strokeStep : grid))));
    int h = max(1, int(round(double(b.h) / (k == H ? strokeStep : grid))));
    int x = round((b.x + b.w * .5) / grid - (k == VV ? 0 : w * .5));
    int y = round((b.y + b.h * .5) / grid - (k == H ? 0 : h * .5));
    return {k, {x, y, w, h}};
  }
  struct Stats {
    int opened = 0, moved = 0, isolated = 0, unique = 0, left = 0;
  };
  Stats repair(int g, bool bad, float marginTarget, float maxLoss, bool refine = false) {
    maxLoss = maxErrorFor(g, maxLoss);
    Stats stats{};
    auto& plan = plans[g];
    auto& current = produced[g];
    const auto& ref = expected[g];
    int n = plan.size();
    Canvas img;
    initCanvas(g, img);
    array<int, 36> involved;
    auto loss = [&](const MaskInk& m) { return float(ref.distance(m)) / max(1, ref.sum); };
    auto penalty = [&](const MaskInk& m) {
      return max(0.f, marginTarget - lowest(g, m)) + 3 * max(0.f, loss(m) - maxLoss);
    };
    for (int step = 0; step < n + 4; step++) {
      int count = violations(img, involved);
      float err = loss(current), old = penalty(current);
      if (!count && !bad && old < 1e-6f) break;
      stats.opened = 1;
      float high = 0;
      int action = -1, isolated = -1;
      Element keep{};
      vector<Item> best;
      MaskInk inkBest;
      auto propose = [&](vector<Item>& candidate, int j, int why, float price) {
        int missed = 0;
        if (why == 1) {
          for (int k = 0; k < n; k++)
            if (plan[k].entity == plan[j].entity) {
              auto v = candidate[k];
              if (!valid(terms[v.index], v.dx, v.dy, g)) return;
            }
          Tile temp[36];
          for (int k = 0; k < n; k++)
            if (plan[k].entity == plan[j].entity) {
              auto v = candidate[k];
              tile(temp[k], terms[v.index], v.dx, v.dy);
            }
          auto chosen = [&](int k) -> const Tile& { return plan[k].entity == plan[j].entity ? temp[k] : img.tiles[k]; };
          for (int k = 0; k < n; k++)
            for (int l = 0; l < k; l++) {
              int c = img.required[k][l];
              if (c && Relation::loss(c, chosen(k), chosen(l)) >= 28) ++missed;
            }
        } else {
          Tile temp;
          auto v = candidate[j];
          if (why != 3 && !valid(terms[v.index], 0, 0, g)) return;
          tile(temp, terms[v.index], 0, 0);
          missed = count - involved[j] + failed(img, j, temp);
        }
        if (missed > count || (old == 0 && !bad && missed == count)) return;
        Outline out{};
        for (auto& v : candidate) add(out, v);
        MaskInk r;
        if (!raster(out, g, r)) return;
        float fresh = loss(r);
        float score = .42f * (count - missed) + old - penalty(r);
        if (bad && fresh < err - .0005f) score += .02f;
        if (score <= 0 || fresh > err + (missed < count ? .018f : .006f)) return;
        score = (score + .55f * (err - fresh)) / price;
        if (score <= high) return;
        high = score;
        action = why;
        isolated = j;
        best = candidate;
        inkBest = std::move(r);
        if (why == 2) keep = terms[trial + g];
      };
      for (int j = 0; j < n; j++) {
        auto v = plan[j];
        if (v.entity < 0) continue;
        bool seen = false, touch = false;
        for (int k = 0; k < n; k++)
          if (v.entity == plan[k].entity) {
            seen |= k < j;
            touch |= involved[k] > 0;
          }
        if (seen || (!touch && !bad && old == 0)) continue;
        for (auto shift : shifts) {
          if (!shift[0] && !shift[1]) continue;
          auto work = plan;
          for (auto& it : work)
            if (it.entity == v.entity) {
              it.dx += shift[0];
              it.dy += shift[1];
            }
          propose(work, j, 1, .72f);
        }
      }
      for (int j = 0; j < n; j++) {
        int i = glyphs[g].first + j;
        if (!involved[j] && !bad && old == 0) continue;
        auto v = plan[j];
        if (!refine && v.index == exact + i) continue;
        auto work = plan;
        work[j] = {trial + g, 0, 0, -1, 0};
        auto& t = terms[v.index];
        auto centered = aligned(i, t.k);
        auto now = Element{t.k, t.q};
        now.q[0] += v.dx;
        now.q[1] += v.dy;
        float price = v.entity < 0 ? .7f : 1.32f + .28f * parts[entities[v.entity].part].size();
        for (auto d : changes) {
          if (!refine && d != Step{} && !involved[j]) continue;
          terms[trial + g] = centered;
          for (int k = 0; k < 4; k++) terms[trial + g].q[k] += d[k];
          propose(work, j, 2, price);
          if (refine || involved[j]) {
            terms[trial + g] = now;
            for (int k = 0; k < 4; k++) terms[trial + g].q[k] += d[k];
            propose(work, j, 2, price);
          }
        }
        work[j].index = precise(i);
        propose(work, j, 3, 2.2f + strokes[i].points.size() * .6f);
      }
      if (action < 0) {
        stats.left++;
        break;
      }
      if (action == 1) ++stats.moved;
      if (action == 2) {
        ++stats.isolated;
        int target = variable + glyphs[g].first + isolated;
        terms[target] = keep;
        best[isolated].index = target;
      }
      if (action == 3) ++stats.unique;
      plan = std::move(best);
      current = std::move(inkBest);
      for (int j = 0; j < n; j++) {
        auto v = plan[j];
        tile(img.tiles[j], terms[v.index], v.dx, v.dy);
      }
      bad = false;
    }
    return stats;
  }
  void protect(float target, float maxError) {
    auto bad = duplicates();
    vector<Stats> stats(plans.size());
    parallel(plans.size(), [&](int g) {
      stats[g] = repair(g, bad[g], bad[g] ? max(.1f, target) : target, bad[g] ? min(.24f, maxError) : maxError);
    });
    Stats a{};
    for (auto s : stats) {
      a.opened += s.opened;
      a.left += s.left;
      a.isolated += s.isolated;
      a.moved += s.moved;
      a.unique += s.unique;
    }
    bad = duplicates();
    printf("affected %d, %d moves, %d individual, %d precise, %d unresolved, %d duplicates (%.2fs)\n", a.opened,
           a.moved, a.isolated, a.unique, a.left, accumulate(bad.begin(), bad.end(), 0), seconds());
  }
  void compact() {
    map<int, int> mapped;
    vector<vector<Point>> bank(shapes.begin(), shapes.begin() + 4);
    for (auto& t : terms)
      if (t.k >= 4) {
        auto [it, added] = mapped.emplace(t.k, bank.size());
        if (added) bank.push_back(shapes[t.k]);
        t.k = it->second;
      }
    shapes = std::move(bank);
  }
};
