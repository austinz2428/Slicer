#pragma once
#include "mesh.h"
#include "model.h"
#include "plan.h"

// A whole slice from model to plan, shared by the command line and the app window. Throws std::runtime_error.
struct Sliced { Plan plan; int triangles = 0; double sx = 0, sy = 0, sz = 0; std::vector<std::string> notes; Mesh colored; };  // colored: the placed model, only when it has colours
Sliced sliceModel(const Model& m, const Config& c);  // the plate that the settings ask for
