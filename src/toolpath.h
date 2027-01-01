#pragma once
#include "config.h"
#include "geom.h"
#include "mesh.h"

enum Role : uint8_t { OuterWall, InnerWall, Overhang, Gap, Sparse, Solid, Top, Bridge, Support, Interface, Skirt, ROLES, Travel = 15 };
extern const char* const ROLE_NAME[ROLES];

// One continuous line. `w` is the spacing width at each point and `over` marks points hanging over air.
struct Path {
  std::vector<P2> pts;
  std::vector<float> w;
  std::vector<char> over;
  bool closed = false;
  Role role = Gap;
};

struct Island {
  Paths64 region;
  std::vector<std::vector<Path>> walls;  // [0] is the outside
  std::vector<Path> thin, solid, sparse, top;
};
struct Layer {
  double z = 0, h = 0;
  Paths64 region;
  std::vector<Island> islands;
  std::vector<Path> support, skirt;
};

// thin.cpp: single or double lines of changing width down the middle of narrow areas.
extern std::atomic<int> thinFailures;  // areas that could not be triangulated and stay empty
std::vector<Path> fillThin(const Paths64& area, double spacing, double narrowest, double shortest, Role role);

// infill.cpp
std::vector<Path> fillLines(const Paths64& area, double angleDeg, double pitch, double width, double maxLink, Role role);
std::vector<Path> fillGyroid(const Paths64& area, double z, double density, double width, Role role);
double bridgeAngle(const Paths64& gap, const Area& below, double reach, double pitch);

// supports.cpp
void makeSupports(std::vector<Layer>& out, const std::vector<Paths64>& regions, const Config& c);

// toolpath.cpp
std::vector<Path> loops(const Paths64& centre, double w, Role role, const Area& air);
std::vector<Layer> makeLayers(const SliceResult& s, const Config& c);
