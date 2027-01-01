#include "job.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

Sliced sliceModel(const Model& file, const Config& c) {
  Sliced r; char b[240];
  if (c.plate < 1 || c.plate > file.plates.size() || c.plate != std::floor(c.plate)) {
    snprintf(b, sizeof b, file.plates.size() > 1 ? "this file has plates 1 to %d" : "this file has only one plate", (int)file.plates.size());
    throw std::runtime_error(b);
  }
  Mesh m = file.plates[(size_t)c.plate - 1];
  auto note = [&](const char* f, int n) { snprintf(b, sizeof b, f, n); r.notes.push_back(b); };
  c.check();
  r.notes = file.notes;
  thinFailures = 0;
  m.place(c);
  r.triangles = (int)m.t.size(); r.sx = m.hi.x - m.lo.x; r.sy = m.hi.y - m.lo.y; r.sz = m.hi.z;
  for (uint32_t k : m.color) if (k != m.color[0]) { note("the colors show in the preview only. This slicer prints with one filament", 0); break; }
  if (m.openEdges) note("the model is not watertight (%d open edges), check the preview", (int)m.openEdges);
  if (m.flipped) note("the model was inside out, turned it around", 0);
  if (r.sx > c.bed_x || r.sy > c.bed_y || r.sz > c.bed_z) {
    snprintf(b, sizeof b, "the model is %.0f x %.0f x %.0f mm and the printer fits %.0f x %.0f x %.0f. Scale it down or rotate it", r.sx, r.sy, r.sz, c.bed_x, c.bed_y, c.bed_z);
    throw std::runtime_error(b);
  }
  SliceResult s = sliceMesh(m, c);
  if (s.repaired) note("closed %d gaps in the outlines", (int)s.repaired);
  auto layers = makeLayers(s, c);
  if (thinFailures) note("%d thin spots could not be filled, check the preview", (int)thinFailures);
  r.plan = makePlan(layers, c);
  if (r.plan.stats.filament <= 0) throw std::runtime_error("nothing to print: every part of the model is thinner than the nozzle can draw");
  double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
  for (auto& q : r.plan.moves) if (q.role != Travel) { x0 = std::min(x0, q.x); y0 = std::min(y0, q.y); x1 = std::max(x1, q.x); y1 = std::max(y1, q.y); }
  if (x0 < 0 || y0 < 0 || x1 > c.bed_x || y1 > c.bed_y) throw std::runtime_error("the skirt, brim or support runs off the bed. Scale the model down, or turn the skirt (skirt_loops), brim or supports off");
  if (!m.color.empty()) r.colored = std::move(m);
  return r;
}
