#pragma once
#include <bit>

#include "compiler.h"

// For a two-bit ink value n, set the first n of three bits. The number of
// differing bits then equals the absolute ink difference, including gray.
struct Coverage {
  alignas(64) uint64_t words[288]{};
  int used = 0;
  explicit Coverage(const MaskInk& ink) {
    assert(ink.pix.size() * 3 <= sizeof(words) * 8);
    // Interleave rows and sizes so that the first block can reject most pairs.
    for (int lane = 0; lane < 17; lane++)
      for (int i = lane; i < ink.pix.size(); i += 17) {
        for (int j = 0; j < ink.pix[i]; ++j) words[(used + j) / 64] |= uint64_t(1) << ((used + j) & 63);
        used += 3;
      }
    used = (used + 2047) / 2048 * 32;
  }
  int distance(const Coverage& other, int cutoff) const {
    int cost = 0;
    for (int k = 0; k < used; k += 32) {
      int d = 0;
      for (int i = 0; i < 32; i++) d += popcount(words[k + i] ^ other.words[k + i]);
      cost += d;
      if (cost > cutoff) break;
    }
    return cost;
  }
};

// A distinct character can be a closer match than a regional sibling.
// Check every source drawing in the same pixel box. Repeat after any repair.
bool distinguish(Compiler& d, float target, float maximum) {
  vector<Coverage> ref;
  ref.reserve(d.expected.size());
  for (auto& q : d.expected) ref.emplace_back(q);
  vector<int> active(d.plans.size());
  iota(active.begin(), active.end(), 0);
  for (int pass = 0; !active.empty(); pass++) {
    vector<int> fix(active.size());
    parallel(active.size(), [&](int pos) {
      int g = active[pos];
      auto& candidate = d.produced[g];
      Coverage data(candidate);
      int own = candidate.distance(d.expected[g]);
      // By triangle inequality, margin < target implies other - own <
      // target * (other + own). Stop accumulating as soon as this is impossible.
      int limit = ceil(own * (1. + target) / (1. - target));
      for (int k = 0; k < ref.size(); k++) {
        if (k == g || d.expected[k].pix.size() != candidate.pix.size() ||
            abs(d.expected[k].sum - candidate.sum) > limit)
          continue;
        if (data.distance(ref[k], limit) > limit || d.margin(g, candidate, k) >= target) continue;
        auto& paired = d.paired[g];
        if (find(paired.begin(), paired.end(), k) == paired.end()) paired.push_back(k);
        fix[pos] = 1;
      }
    });
    vector<int> bad;
    for (int i = 0; i < active.size(); i++)
      if (fix[i]) bad.push_back(active[i]);
    printf("nearest source check %zu drawings, %zu repairs (%.2fs)\n", active.size(), bad.size(), seconds());
    active = std::move(bad);
    if (active.empty()) return true;
    if (pass >= 3) {
      for (int g : active)
        fprintf(stderr, "Ambiguous drawing %d (glyph %d) after local repairs\n", g, glyphs[g].key + 4096);
      return false;
    }
    // On a repeat failure, also try shifting the glyph-specific contour.
    parallel(active.size(), [&](int i) { d.repair(active[i], false, target, maximum, pass > 0); });
    d.enforce(target, maximum);
    // Enforcing contacts and the scanline limit may also change a sibling.
    active.resize(d.plans.size());
    iota(active.begin(), active.end(), 0);
  }
  return true;
}
