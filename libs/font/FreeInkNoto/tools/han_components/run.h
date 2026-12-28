#pragma once
#include "distinguish.h"
#include "optimize.h"
#include "simplify.h"
#include "union.h"

// The thresholds are checked again on the decoded images of all four sizes.
struct FitOptions {
  float shapeTolerance = 23;
  int componentTolerance = 27;
  int grid = 8;
  int reach = 40;
  float sizeBias = -1.0f;
  int regionTolerance = 20;
  float placementWeight = .018f;
  int coverPasses = 5;
  float silhouetteLimit = .25f;
  int tuningPasses = 8;
  int contactPenalty = 8;
  int shiftCost = 62;
  float margin = .18f;
  float hanError = .245f;
  int positionCost = 12;
  float simplification = 2;
  float signError = .16f;

  int refinementPasses = 7;
  float edgeCost = 3.4f;
  float offsetCost = 2.6f;
  float contactCost = 1.5f;
  float finalMargin = .14f;
  float finalHanError = .199f;
  float finalSignError = .135f;
};

bool finish(Compiler& d, float margin, float hanError) {
  d.reserve();
  d.protect(margin, hanError);
  if (d.grid == strokeStep) {
    // Use the original contours for both forms when shared geometry erased a visible difference.
    const auto lost = d.lostForms();
    for (int g = 0; g < lost.size(); ++g) {
      if (!lost[g]) continue;
      Display::Outline outline{};
      for (int j = 0; j < glyphs[g].n; ++j) {
        auto& item = d.plans[g][j];
        item = {d.precise(glyphs[g].first + j), 0, 0, -1, 0};
        d.add(outline, item);
      }
      assert(d.raster(outline, g, d.produced[g]));
    }
  }
  d.enforce(margin, hanError);
  if (!distinguish(d, margin, hanError)) return false;
  if (d.grid == strokeStep) {
    const auto lost = d.lostForms();
    for (int g = 0; g < lost.size(); ++g) {
      if (!lost[g]) continue;
      fprintf(stderr, "Coincident drawings for glyph %d at %d px\n", glyphs[g].key + 4096, lost[g]);
      return false;
    }
  }
  d.report();
  d.status();
  for (int g = 0; g < glyphs.size(); ++g) {
    Canvas canvas;
    d.initCanvas(g, canvas);
    array<int, 36> involved;
    const auto& original = d.expected[g];
    const auto& drawn = d.produced[g];
    if (d.violations(canvas, involved) || !drawn.sum || d.lowest(g, drawn) < margin - 1.e-6 ||
        original.distance(drawn) > maxErrorFor(g, hanError) * original.sum + 1.e-3) {
      fprintf(stderr, "Unresolved drawing %d (glyph %d)\n", g, glyphs[g].key + 4096);
      return false;
    }
  }
  auto collisions = d.duplicates();
  if (find(collisions.begin(), collisions.end(), 1) != collisions.end()) return false;
  d.rebuild();
  d.compact();
  return true;
}

int fit(const char* input, const char* output, const FitOptions& opt) {
  extraLimit = opt.signError;
  load(input);
  prepare();
  maxShapeLoss = opt.silhouetteLimit;
  Compiler d;
  {
    Model m{opt.shapeTolerance, opt.componentTolerance, opt.grid};
    learn(m);
    Shared shared(opt.regionTolerance);
    shared.collect(m);
    Miner miner(m, opt.reach, opt.sizeBias);
    miner.search();
    miner.solve();
    Classifier classifier(miner, opt.placementWeight);
    classifier.optimize(opt.coverPasses);
    d.shapes = std::move(m.shapes);
    d.grid = m.grid;
    d.links = std::move(shared.ids);
    for (auto& part : miner.plan.defs) {
      auto& entries = d.parts.emplace_back();
      for (auto& item : part) {
        entries.push_back(d.terms.size());
        d.terms.push_back({item.shape, item.coords});
      }
    }
    for (auto& line : miner.plan.list) {
      auto& list = d.programs.emplace_back();
      for (auto k : line) {
        list.push_back(d.entities.size());
        d.entities.push_back({k & 0x3ffff, (((k >> 18) + 64) & 127) - 64, (((k >> 25) + 64) & 127) - 64});
      }
    }
  }
  load(input);
  d.assign();
  d.init();
  d.prepareShapes();
  for (int i = 0; i < opt.tuningPasses; i++) {
    d.optimizePieces(false, opt.contactPenalty, opt.shiftCost, i < 2 ? 0 : opt.positionCost);
    d.optimizePieces(true, opt.contactPenalty, opt.shiftCost, 0);
  }
  if (opt.simplification > 0) simplify(d, opt.simplification);
  d.exactTiles = true;
  d.renderAll(true);
  d.report();
  d.status();
  if (!finish(d, opt.margin, opt.hanError)) return 1;

  // Freeze the shared components, then give their edges a second pass at twice the precision.
  // Thickness was already fitted on the final grid and stays unchanged.
  Compiler fine;
  static_cast<Scene&>(fine) = std::move(static_cast<Scene&>(d));
  fine.assign();
  fine.init();
  fine.prepareShapes();
  assert(fine.grid == 2 * strokeStep);
  for (auto& term : fine.terms) {
    term.q[0] *= 2;
    term.q[1] *= 2;
    if (term.k != VV) term.q[2] *= 2;
    if (term.k != H) term.q[3] *= 2;
  }
  for (auto& entity : fine.entities) {
    entity.dx *= 2;
    entity.dy *= 2;
    assert(abs(entity.dx) < 64 && abs(entity.dy) < 64);
  }
  for (auto& row : fine.plans) {
    for (auto& item : row) {
      item.dx = fine.entities[item.entity].dx;
      item.dy = fine.entities[item.entity].dy;
    }
  }
  fine.grid = strokeStep;
  fine.exactTiles = true;
  fine.fitBoundaries();
  for (int i = 0; i < opt.refinementPasses; ++i) {
    fine.optimizePieces(false, opt.contactCost, opt.offsetCost, opt.edgeCost);
    fine.optimizePieces(true, opt.contactCost, opt.offsetCost, 0);
  }
  fine.renderAll(true);
  extraLimit = opt.finalSignError;
  if (!finish(fine, opt.finalMargin, opt.finalHanError)) return 1;
  fine.save(output);
  return 0;
}
