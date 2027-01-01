#pragma once
#include "mesh.h"

// Finds the colour of the surface nearest to a point, to show the colours of a model on its printed lines.
class Painter {
 public:
  explicit Painter(const Mesh& m);
  uint32_t at(const V3& p) const;
 private:
  struct Node { V3 lo, hi; uint32_t from, count, right; };  // count 0: children are the next node and `right`
  const Mesh& m; std::vector<Node> nodes; std::vector<uint32_t> order;
  uint32_t build(uint32_t from, uint32_t to, const std::vector<V3>& mid);
};
