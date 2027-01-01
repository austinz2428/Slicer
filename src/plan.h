#pragma once
#include "toolpath.h"

// One line of G-code to be. Extrusions have a role; travels, retracts and lifts have role Travel.
struct Move {
  double x, y, z, e;      // target position, and filament pushed during this move (mm)
  double speed;           // mm/s
  float w;                // spacing width
  Role role;
};
struct LayerInfo { size_t first; double z, h, time = 0; bool slowed = false; };

struct Stats {
  double seconds = 0, filament = 0, grams = 0, cost = 0;
  double roleTime[16] = {}, roleFilament[ROLES] = {};
  size_t retracts = 0; int slowedLayers = 0;
};
struct Plan { std::vector<Move> moves; std::vector<LayerInfo> layers; Stats stats; };

Plan makePlan(const std::vector<Layer>& layers, const Config& c);

std::string gcodeText(const Plan& p, const Config& c, const std::string& model);
std::string previewText(const Plan& p, const Config& c, const std::string& model, const Mesh* colored = nullptr);
void writeGcode(const std::string& path, const Plan& p, const Config& c, const std::string& model);
void writePreview(const std::string& path, const Plan& p, const Config& c, const std::string& model, const Mesh* colored = nullptr);
std::string duration(double seconds);
