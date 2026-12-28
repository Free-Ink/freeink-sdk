#pragma once
// Retain only the components still shared after local repairs and reassemble the programs.

#include "display.h"

using Encoded = array<int, 5>;
using Module = vector<Encoded>;
using Command = array<int, 3>;
struct Rebuild : Display {
  void rebuild() {
    vector<Module> modules;
    map<Module, int> dictionary;
    vector<vector<Command>> drawing(glyphs.size());
    for (int g = 0; g < plans.size(); g++) {
      map<int, vector<int>> groups;
      for (int j = 0; j < plans[g].size(); j++) {
        auto v = plans[g][j];
        groups[v.entity < 0 ? -1 - j : v.entity].push_back(j);
      }
      for (auto& [id, sites] : groups) {
        Module key;
        const auto& first = plans[g][sites.front()];
        int dx = first.dx, dy = first.dy;
        for (int j : sites) {
          auto v = plans[g][j];
          const auto& t = terms[v.index];
          auto [x, y, w, h] = t.q;
          key.push_back({t.k, x + v.dx - dx, y + v.dy - dy, w, h});
        }
        sort(key.begin(), key.end());
        auto [it, newEntry] = dictionary.emplace(key, modules.size());
        if (newEntry) modules.push_back(key);
        drawing[g].push_back({it->second, dx, dy});
      }
      sort(drawing[g].begin(), drawing[g].end());
    }
    vector<vector<Command>> rows;
    vector<int> seen(glyphs.size());
    int numShared = 0;
    for (auto& r : routes) {
      vector<int> gs;
      for (int g : r.gs)
        if (!seen[g]++) gs.push_back(g);
      if (gs.empty()) continue;
      vector<Command> common;
      if (gs.size() > 1) {
        common = drawing[gs[0]];
        for (int j = 1; j < gs.size(); ++j) {
          vector<Command> joint;
          auto& v = drawing[gs[j]];
          set_intersection(common.begin(), common.end(), v.begin(), v.end(), back_inserter(joint));
          common.swap(joint);
        }
      }
      int ref = -1;
      if (!common.empty()) {
        ref = rows.size();
        rows.push_back(common);
        ++numShared;
      }
      for (int g : gs) {
        links[g] = {int(rows.size()), ref};
        auto& v = drawing[g];
        set_difference(v.begin(), v.end(), common.begin(), common.end(), back_inserter(rows.emplace_back()));
      }
    }
    vector<int> count(modules.size());
    for (auto& row : rows)
      for (auto p : row) ++count[p[0]];
    vector<int> mapId(modules.size(), -1);
    programs.clear();
    entities.clear();
    parts.clear();
    terms.clear();
    for (auto& row : rows) {
      auto& line = programs.emplace_back();
      for (auto [k, dx, dy] : row) {
        if (count[k] == 1) {
          for (auto [shape, x, y, w, h] : modules[k]) {
            line.push_back(entities.size());
            entities.push_back({int(parts.size()), 0, 0});
            parts.push_back({int(terms.size())});
            terms.push_back({shape, {x + dx, y + dy, w, h}});
          }
        } else {
          if (mapId[k] < 0) {
            mapId[k] = parts.size();
            auto& def = parts.emplace_back();
            for (auto [shape, x, y, w, h] : modules[k]) {
              def.push_back(terms.size());
              terms.push_back({shape, {x, y, w, h}});
            }
          }
          line.push_back(entities.size());
          entities.push_back({mapId[k], dx, dy});
        }
      }
      assert(line.size() < 64);
    }
    printf("%d shared programs, %zu terms, %zu instructions (%.2fs)\n", numShared, terms.size(), entities.size(),
           seconds());
  }
};
