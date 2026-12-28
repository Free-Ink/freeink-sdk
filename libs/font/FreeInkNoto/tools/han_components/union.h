#pragma once
// Factor the geometry shared by two or three regional versions of the same character.

#include "fit.h"
// Match shared regional contours first. The rest stay in separate programs.
struct Shared {
  vector<pair<int, int>> ids;
  vector<Glyph> original;
  int groupTolerance;
  Shared(int groupTolerance) : groupTolerance(groupTolerance) {}
  void collect(Model& m) {
    original = glyphs;
    vector<int> seen(original.size());
    vector<Glyph> result;
    vector<Stroke> pool;
    vector<int> codes, prices;
    int commonStrokes = 0, cases = 0, total = 0, alt = 0;
    vector<int> hist(5);
    for (auto& r : routes) {
      vector<int> row;
      for (int g : r.gs)
        if (!seen[g]++) row.push_back(g);
      if (row.empty()) continue;
      vector<vector<int>> unmatched;
      for (int g : row) {
        const auto z = original[g];
        vector<int> s(z.n);
        iota(s.begin(), s.end(), z.first);
        unmatched.push_back(s);
      }
      vector<vector<int>> common;
      if (row.size() > 1) {
        cases++;
        total += original[row[0]].n;
        vector<pair<float, vector<int>>> maybe;
        for (int i : unmatched[0]) {
          float price = 0;
          auto b = strokes[i].box;
          vector<int> group{i};
          for (int j = 1; j < row.size(); j++) {
            float best = 1e10f;
            int closest = -1;
            for (int k : unmatched[j]) {
              if (m.id[i] != m.id[k]) continue;
              auto a = strokes[k].box;
              int tag = m.id[i];
              float dx = abs(a.x - b.x) + abs(a.right() - b.right());
              float dy = abs(a.y - b.y) + abs(a.top() - b.top());
              float d = max(dx * (tag == H ? .25f : .5f), dy * (tag == VV ? .25f : .5f));
              if (tag == H && abs(a.h - b.h) > 12) continue;
              if (tag == VV && abs(a.w - b.w) > 12) continue;
              if (d < best) {
                best = d;
                closest = k;
              }
            }
            if (closest < 0 || best > groupTolerance) {
              group.clear();
              break;
            }
            price += best;
            group.push_back(closest);
          }
          if (!group.empty()) maybe.emplace_back(price, group);
        }
        sort(maybe.begin(), maybe.end());
        for (auto& [d, q] : maybe) {
          bool ok = true;
          for (int j = 0; j < q.size(); ++j)
            if (find(unmatched[j].begin(), unmatched[j].end(), q[j]) == unmatched[j].end() || unmatched[j].size() <= 1)
              ok = false;
          if (!ok) continue;
          common.push_back(q);
          for (int j = 0; j < q.size(); ++j) unmatched[j].erase(find(unmatched[j].begin(), unmatched[j].end(), q[j]));
        }
        if (common.size() < 3) {
          for (auto& v : common)
            for (int j = 0; j < v.size(); ++j) unmatched[j].push_back(v[j]);
          common.clear();
        }
        commonStrokes += common.size();
        if (!common.empty()) alt += row.size() - 1;
        hist[min((int)common.size() / 3, 4)]++;
      }
      auto store = [&](const vector<vector<int>>& terms) {
        int index = result.size();
        result.push_back({r.key, int(pool.size()), int(terms.size())});
        for (auto& term : terms) {
          int i = term[0];
          Box box{};
          for (int k : term) {
            auto b = strokes[k].box;
            box.x += b.x;
            box.y += b.y;
            box.w += b.w;
            box.h += b.h;
          }
          int n = term.size();
          box.x = round(double(box.x) / n);
          box.y = round(double(box.y) / n);
          box.w = (box.w + n / 2) / n;
          box.h = (box.h + n / 2) / n;
          pool.push_back({box, {}, m.id[i] < 4});
          codes.push_back(m.id[i]);
          prices.push_back(m.direct[i]);
        }
        return index;
      };
      if (ids.empty()) ids.resize(original.size());
      int shared = common.empty() ? -1 : store(common);
      for (int j = 0; j < row.size(); j++) {
        vector<vector<int>> terms;
        for (auto t : unmatched[j]) terms.push_back({t});
        ids[row[j]] = {store(terms), shared};
      }
    }
    glyphs = std::move(result);
    printf("shared %d out of %d initial contours, %d alt in %d cases: ", commonStrokes, total, alt, cases);
    for (auto a : hist) printf("%d ", a);
    printf("leaves %zu strokes in %zu records\n", pool.size(), glyphs.size());
    fflush(stdout);
    strokes = std::move(pool);
    m.id = std::move(codes);
    m.direct = std::move(prices);
  }
};
