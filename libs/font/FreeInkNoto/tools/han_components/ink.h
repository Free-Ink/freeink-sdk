#pragma once
#include "boundary.h"
#include "rebuild.h"
// Bit rows for a build-only geometry metric. Each cell covers eight em units.
using Row = __uint128_t;
constexpr int rows = 160;
inline int cells(Row v) { return __builtin_popcountll(v) + __builtin_popcountll(v >> 64); }
inline Row before(int x) { return x <= 0 ? 0 : x >= 128 ? ~Row(0) : (Row(1) << x) - 1; }
struct Tile {
  Row bits[rows];
  int from, to, sign;
  inline Row line(int r) const { return r >= from && r < to ? bits[r] : 0; }
  inline Row dilated(int r) const {
    Row m = line(r - 1) | line(r) | line(r + 1);
    return m | (m << 1) | (m >> 1);
  }
  static int row(int y) { return clamp((y + 256 + 3) >> 3, 0, rows); }
  void rect(Box b, bool inverse) {
    from = row(b.y);
    to = row(b.top());
    sign = inverse ? -1 : 1;
    Row ink = before((b.right() + 3) >> 3) ^ before((b.x + 3) >> 3);
    fill(bits + from, bits + to, ink);
  }
  void path(const vector<V>& pts, int winding, float x, float y, float w, float h) {
    sign = winding;
    Row crossings[rows]{};
    int low = rows, high = 0;
    V prev = pts.back();
    for (auto& v : pts) {
      float x0 = x + prev.x * w, y0 = 256 + y + prev.y * h, x1 = x + v.x * w, y1 = 256 + y + v.y * h;
      prev = v;
      if (y0 > y1) {
        swap(x0, x1);
        swap(y0, y1);
      }
      int lo = clamp(int(ceilf((y0 - 4) * .125f)), 0, rows), hi = clamp(int(ceilf((y1 - 4) * .125f)), 0, rows);
      if (lo >= hi) continue;
      low = min(low, lo);
      high = max(high, hi);
      float dx = (x1 - x0) / (y1 - y0);
      for (int r = lo; r < hi; r++) {
        crossings[r] ^= before(int(ceilf((x0 + (r * 8 + 4 - y0) * dx - 4) * .125f)));
      }
    }
    from = low;
    to = high;
    for (int r = from; r < to; ++r) bits[r] = crossings[r];
  }
};
struct Relation {
  static int touching(const Tile& a, const Tile& b, int bound = 1000) {
    int n = 0;
    for (int r = max(a.from, b.from); r < min(a.to, b.to); r++) {
      n += cells(a.bits[r] & b.bits[r]);
      if (n >= bound) break;
    }
    return n;
  }
  static bool near(const Tile& a, const Tile& b, int gap = 1) {
    for (int r = max(a.from, b.from - gap); r < min(a.to, b.to + gap); r++) {
      Row v = b.dilated(r);
      if (gap > 1) {
        v |= b.dilated(r - 1) | b.dilated(r + 1);
        v |= (v << 1) | (v >> 1);
      }
      if (a.bits[r] & v) return true;
    }
    return false;
  }
  static int split(Row r) {
    // Two ends of a bar can meet the same, U-shaped contour.
    Row joined = r | (r << 1) | (r << 2) | (r << 3);
    Row starts = r & ~(joined << 1);
    if (!(starts & (starts - 1))) return 0;
    starts &= starts - 1;
    int second = uint64_t(starts) ? __builtin_ctzll(starts) : 64 + __builtin_ctzll(starts >> 64);
    auto left = r & before(second);
    int first = uint64_t(left >> 64) ? 127 - __builtin_clzll(left >> 64) : 63 - __builtin_clzll(left);
    if (cells(left) < 2 || cells(r >> second) < 2) return 0;
    return (first + second + 1) / 2;
  }
  static int relation(const Tile& a, const Tile& b) {
    if (a.sign < 0 || b.sign < 0) return 0;
    int count = 0;
    Row cols = 0, lines = 0;
    int lo = max(a.from, b.from), hi = min(a.to, b.to);
    for (int r = lo; r < hi; r++) {
      Row contact = a.bits[r] & b.bits[r];
      cols |= contact;
      if (contact && r - lo < 128) lines |= Row(1) << (r - lo);
      count += cells(contact);
    }
    if (count >= 3) {
      int q = min(12, (count + 1) / 2);
      if (int x = split(cols)) return q + (x << 4);
      if (int y = split(lines)) return q + ((y + lo) << 4) + 4096;
      return q;
    }
    if (!count && !near(a, b, 2)) return -1;
    return 0;
  }
  static int loss(int expected, const Tile& a, const Tile& b) {
    if (expected >= 16) {
      int cut = (expected >> 4) & 255, n = expected & 15;
      int low = 0, high = 0;
      for (int r = max(a.from, b.from); r < min(a.to, b.to); r++) {
        Row both = a.bits[r] & b.bits[r];
        if (expected >= 4096) {
          (r < cut ? low : high) += cells(both);
        } else {
          low += cells(both & before(cut));
          high += cells(both & ~before(cut));
        }
        if (low >= n && high >= n) return 0;
      }
      if (!low || !high) return 52 + n;
      return max(0, n / 2 - low) + max(0, n / 2 - high);
    }
    if (!expected) return 0;
    if (expected < 0) {
      int d = touching(a, b, 12);
      if (d) return 36 + min(30, 3 * d);
      return near(a, b) ? 12 : 0;
    }
    int d = touching(a, b, expected);
    if (d >= expected) return 0;
    if (!d) return near(a, b) ? 28 + expected : 58 + expected;
    return 2 * (expected - d);
  }
};
// Bit-sliced count of overlapping strokes. Curves have nonzero winding.
struct Winding {
  Row b[6][rows]{};
  void push(const Tile& t) {
    for (int y = t.from; y < t.to; y++) {
      Row x = t.bits[y];
      for (int i = 0; i < 6 && x; i++) {
        Row cur = b[i][y];
        b[i][y] ^= x;
        x &= t.sign > 0 ? cur : ~cur;
      }
    }
  }
  Row ink(int y) const { return b[0][y] | b[1][y] | b[2][y] | b[3][y] | b[4][y] | b[5][y]; }
};
struct Filter {
  Row add[rows], remove[rows];
  void build(const Winding& w, const Tile& t, const Winding& ref) {
    for (int y = 0; y < rows; ++y) {
      Row current = t.line(y), wanted = ref.ink(y), blank = ~w.ink(y);
      Row extra = w.b[0][y];
      if (t.sign > 0) {
        extra &= ~(w.b[1][y] | w.b[2][y] | w.b[3][y] | w.b[4][y] | w.b[5][y]);
      } else {
        extra &= w.b[1][y] & w.b[2][y] & w.b[3][y] & w.b[4][y] & w.b[5][y];
      }
      Row reverse = w.b[0][y];
      if (t.sign > 0)
        reverse &= w.b[1][y] & w.b[2][y] & w.b[3][y] & w.b[4][y] & w.b[5][y];
      else
        reverse &= ~(w.b[1][y] | w.b[2][y] | w.b[3][y] | w.b[4][y] | w.b[5][y]);
      Row fill = (blank & ~current) | (extra & current);
      Row cut = (reverse & ~current) | (blank & current);
      add[y] = (fill & ~wanted) | (cut & wanted);
      remove[y] = (cut & ~wanted) | (fill & wanted);
    }
  }
  int score(const Tile& t) const {
    int value = 0;
    for (int y = t.from; y < t.to; y++) value += cells(add[y] & t.bits[y]) - cells(remove[y] & t.bits[y]);
    return value;
  }
};
struct Canvas {
  Tile source[36], tiles[36];
  int required[36][36]{};
  Winding target, current;
  int n;
  void setup() {
    for (int j = 0; j < n; j++) {
      target.push(source[j]);
      current.push(tiles[j]);
      for (int i = 0; i < j; i++) required[i][j] = required[j][i] = Relation::relation(source[i], source[j]);
    }
  }
  int diff() const {
    int err = 0;
    for (int y = 0; y < rows; ++y) err += cells(target.ink(y) ^ current.ink(y));
    return err;
  }
  int contacts(int j, const Tile& t) const {
    int sum = 0;
    for (int k = 0; k < n; k++)
      if (required[j][k]) sum += Relation::loss(required[j][k], tiles[k], t);
    return sum;
  }
  void measure(int* stats) const {
    stats[0] = diff();
    for (int j = 0; j < n; j++) {
      for (int i = 0; i < j; i++) {
        int c = required[i][j];
        if (!c) continue;
        int q = Relation::loss(c, tiles[i], tiles[j]);
        stats[1] += q;
        stats[c < 0 ? 4 : 5]++;
        stats[c < 0 ? 2 : 3] += (q >= 28);
      }
    }
  }
};
struct Tune : Rebuild {
  bool exactTiles = false;
  vector<vector<V>> contours;
  vector<int> sign;
  void prepareShapes() {
    contours.resize(shapes.size());
    sign.resize(shapes.size());
    for (int k = 4; k < shapes.size(); k++) {
      contours[k] = polygon(shapes[k]);
      for (auto& v : contours[k]) v = v * (1.f / 255);
      Path p;
      p.init(contours[k]);
      sign[k] = p.area > 0 ? 1 : -1;
    }
  }
  void tile(Tile& t, const Element& v, int x = 0, int y = 0) const {
    Box b = placement(v, x, y);
    if (v.k < 4)
      t.rect(b, v.k == GAP);
    else if (exactTiles) {
      vector<Point> pts;
      for (auto p : shapes[v.k])
        pts.push_back({b.x + ((b.w * 257 * p.x + 32768) >> 16), b.y + ((b.h * 257 * p.y + 32768) >> 16), p.on});
      t.path(polygon(pts), sign[v.k], 0, 0, 1, 1);
    } else
      t.path(contours[v.k], sign[v.k], b.x, b.y, b.w, b.h);
  }
  void initCanvas(int g, Canvas& img) const {
    img.n = glyphs[g].n;
    for (int j = 0; j < img.n; j++) {
      int i = glyphs[g].first + j;
      const auto& s = strokes[i];
      auto b = s.box;
      auto k = samples[i].local.area > 0 ? 1 : -1;
      if (s.rect)
        img.source[j].rect(b, k < 0);
      else
        img.source[j].path(samples[i].local.verts, k, b.x, b.y, 1, 1);
      auto p = plans[g][j];
      tile(img.tiles[j], terms[p.index], p.dx, p.dy);
    }
    img.setup();
  }
  void status() {
    vector<array<int, 6>> stats(glyphs.size());
    parallel(glyphs.size(), [&](int g) {
      Canvas c;
      initCanvas(g, c);
      c.measure(stats[g].data());
    });
    array<long, 6> total{};
    int bad = 0;
    for (auto& a : stats) {
      for (int i = 0; i < 6; i++) total[i] += a[i];
      bad += a[2] || a[3];
    }
    printf("masks error %.1f/glyph, contact cost %.1f/glyph, %ld/%ld joined %ld/%ld broken in %d glyphs (%.2fs)\n",
           double(total[0]) / glyphs.size(), double(total[1]) / glyphs.size(), total[2], total[4], total[3], total[5],
           bad, seconds());
    fflush(stdout);
  }
  using Step = array<int, 4>;
  const vector<Step> changes{{0, 0, 0, 0},  {1, 0, 0, 0},  {-1, 0, 0, 0}, {0, 1, 0, 0},  {0, -1, 0, 0}, {0, 0, 1, 0},
                             {0, 0, -1, 0}, {0, 0, 0, 1},  {0, 0, 0, -1}, {-1, 0, 1, 0}, {1, 0, -1, 0}, {0, -1, 0, 1},
                             {0, 1, 0, -1}, {-1, 0, 2, 0}, {1, 0, -2, 0}, {0, -1, 0, 2}, {0, 1, 0, -2}};
  const vector<Step> shifts{{0, 0, 0, 0}, {1, 0, 0, 0},  {-1, 0, 0, 0}, {0, 1, 0, 0},  {0, -1, 0, 0},
                            {1, 1, 0, 0}, {1, -1, 0, 0}, {-1, 1, 0, 0}, {-1, -1, 0, 0}};
  bool valid(const Element& v, int dx, int dy, int g) const {
    auto b = placement(v, dx, dy);
    if (b.w <= 16 || b.h <= 12 || b.x < 0 || b.y < -250 || b.top() > 940 || b.right() > 1000) return false;
    return glyphs[g].key >= 20976 || (b.y >= -100 && b.top() <= 866);
  }
  vector<Boundary> boundaries;

  void fitBoundaries() {
    const vector<V> rectangle{{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    boundaries.resize(strokes.size());
    parallel(glyphs.size(), [&](int g) {
      Canvas canvas;
      initCanvas(g, canvas);
      for (int j = 0; j < canvas.n; ++j) {
        int index = glyphs[g].first + j;
        Box box = strokes[index].box;
        int k = terms[plans[g][j].index].k;
        auto visibility = [&](V p) {
          int x = floorf((box.x + p.x) * .125f);
          int y = floorf((256 + box.y + p.y) * .125f);
          if (x <= 0 || x >= 127 || canvas.source[j].sign <= 0) return 1.f;
          // An edge surrounded by ink from another stroke barely changes the silhouette.
          for (int other = 0; other < canvas.n; ++other) {
            const auto& tile = canvas.source[other];
            if (other == j || tile.sign <= 0) continue;
            Row covered = tile.line(y - 1) & tile.line(y) & tile.line(y + 1);
            if (((covered >> (x - 1)) & 7) == 7) return .055f;
          }
          return 1.f;
        };
        boundaries[index].fit(box, k >= SHAPE ? contours[k] : rectangle, samples[index].local, visibility);
      }
    });
  }

  // Price each edit across every use of the shared contour or placement.
  void optimizePieces(bool move, float contact, float price, float charge) {
    const bool fine = !boundaries.empty();
    const auto& delta = move ? shifts : changes;
    using Scores = array<float, 17>;
    assert(delta.size() <= Scores{}.size());
    vector<Scores> error(strokes.size());
    vector<int> uses(parts.size());
    for (auto& e : entities) ++uses[e.part];
    parallel(glyphs.size(), [&](int g) {
      Canvas c;
      initCanvas(g, c);
      for (int j = 0; j < c.n; j++) {
        auto v = plans[g][j];
        if (move && uses[entities[v.entity].part] < 2) continue;
        const auto& t = terms[v.index];
        int index = glyphs[g].first + j;
        Filter filter;
        if (!fine) filter.build(c.current, c.tiles[j], c.target);
        auto loss = [&](const Element& term, int dx, int dy, const Tile& tile) {
          if (fine) return boundaries[index].loss(placement(term, dx, dy));
          return float(filter.score(tile));
        };
        float original = loss(t, v.dx, v.dy, c.tiles[j]);
        int contacts = c.contacts(j, c.tiles[j]);
        for (int r = 1; r < delta.size(); ++r) {
          auto step = delta[r];
          Element mod = t;
          int dx = v.dx, dy = v.dy;
          if (move) {
            dx += step[0];
            dy += step[1];
          } else {
            for (int q = 0; q < 4; ++q) mod.q[q] += step[q];
          }
          if (!valid(mod, dx, dy, g) || (fine && (abs(dx) >= 60 || abs(dy) >= 60 || mod.q[0] < 0))) {
            error[index][r] = 1.e6f;
            continue;
          }
          Tile varied;
          tile(varied, mod, dx, dy);
          error[index][r] = loss(mod, dx, dy, varied) - original + contact * (c.contacts(j, varied) - contacts);
        }
      }
    });

    int n = move ? entities.size() : terms.size();
    vector<Scores> all(n);
    for (int g = 0; g < plans.size(); ++g) {
      for (int j = 0; j < plans[g].size(); ++j) {
        auto v = plans[g][j];
        auto& row = all[move ? v.entity : v.index];
        const auto& scores = error[glyphs[g].first + j];
        for (int r = 1; r < delta.size(); r++) row[r] += scores[r];
      }
    }

    // The last pass prices coordinates in the same three groups as the bitstream.
    auto field = [&](int k, int j) { return 4 * min(k, fine ? 2 : 4) + j; };
    int frequencies[23][768] = {};
    for (auto& t : terms) {
      for (int i = 0; i < 4; ++i) {
        assert(t.q[i] >= -254 && t.q[i] < 510);
        frequencies[field(t.k, i)][256 + t.q[i]]++;
      }
    }
    for (auto& e : entities) {
      assert(max(abs(e.dx), abs(e.dy)) < 254);
      frequencies[20][256 + e.dx]++;
      frequencies[21][256 + e.dy]++;
      frequencies[22][256 + (e.dx != 0) + 2 * (e.dy != 0)]++;
    }
    auto bits = [&](int f, int value) { return log2f(frequencies[f][256 + value] + .5f); };
    auto expense = [&](int x, int y) {
      float flags = bits(22, (x != 0) + 2 * (y != 0));
      if (fine) {
        return (x ? log2f(entities.size() - frequencies[20][256] + 1.f) - bits(20, x) : 0) +
               (y ? log2f(entities.size() - frequencies[21][256] + 1.f) - bits(21, y) : 0) - flags;
      }
      float size = 16.2f - flags;
      if (x) size += 14.3f - bits(20, x);
      if (y) size += 14.9f - bits(21, y);
      return roundf(price * size / 6);
    };

    int changed = 0;
    for (int i = 0; i < n; ++i) {
      if (move && uses[entities[i].part] < 2) continue;
      int best = 0;
      float bestLoss = 0;
      for (int r = 1; r < delta.size(); ++r) {
        const auto& step = delta[r];
        float loss = all[i][r];
        if (move) {
          auto e = entities[i];
          float cost = expense(e.dx + step[0], e.dy + step[1]) - expense(e.dx, e.dy);
          loss += fine ? price * cost : cost;
        } else if (charge) {
          const auto& t = terms[i];
          float cost = 0;
          for (int j = 0; j < 4; ++j) {
            if (!step[j]) continue;
            int f = field(t.k, j), v = t.q[j];
            float change = bits(f, v) - bits(f, v + step[j]);
            cost += fine ? change : roundf(charge * change);
          }
          loss += fine ? charge * cost : cost;
        }
        if (loss < bestLoss - (fine ? .01f : 0.f)) {
          bestLoss = loss;
          best = r;
        }
      }
      if (!best || (!fine && bestLoss >= -4)) continue;
      ++changed;
      const auto& step = delta[best];
      if (move) {
        entities[i].dx += step[0];
        entities[i].dy += step[1];
      } else {
        for (int j = 0; j < 4; ++j) terms[i].q[j] += step[j];
      }
    }
    if (move) {
      for (auto& row : plans) {
        for (auto& v : row) {
          v.dx = entities[v.entity].dx;
          v.dy = entities[v.entity].dy;
        }
      }
    }
    printf("%s %d changes (%.2fs)\n", move ? "moves" : "boxes", changed, seconds());
    fflush(stdout);
  }
};
