#pragma once
#include <array>
#include <cstdint>
#include <string>
#include "config.h"
#include "geom.h"

struct V3 { double x, y, z; };
const uint32_t NO_COLOR = 0xFFFFFFFF;  // other colours are 0xRRGGBB

struct Mesh {
  std::vector<V3> v;
  std::vector<std::array<uint32_t, 3>> t;
  std::vector<uint32_t> color;  // one per triangle, or empty when the file has no colours
  size_t openEdges = 0;     // edges without a matching neighbour; 0 for a watertight model
  bool flipped = false;     // the file had its triangles inside out and they were turned around
  V3 lo{}, hi{};

  void weld(const std::vector<V3>& corners, const std::vector<uint32_t>& colors = {});  // three corners and one colour per triangle
  double volume() const;                      // mm^3
  void place(const Config& c);                // scale, rotate, drop onto the bed, centre
  void bounds();
};

Mesh meshOf(const std::vector<V3>& corners, const std::vector<uint32_t>& colors, const std::string& name);  // checks, then weld
Mesh parseStl(const std::string& raw, const std::string& name);  // binary or ASCII, name is for errors

struct SliceResult { std::vector<Paths64> layers; std::vector<double> top, height; size_t repaired = 0; };
SliceResult sliceMesh(const Mesh& m, const Config& c);
