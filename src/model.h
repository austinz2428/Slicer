#pragma once
#include <string>
#include <utility>
#include <vector>
#include "mesh.h"

// What was in a model file. Only 3MF files can hold several plates and print settings.
struct Model {
  std::vector<Mesh> plates;                                   // at least one
  std::vector<std::pair<std::string, std::string>> settings;  // print settings from the file, under the names of config.h
  std::string filament;                                       // such as PLA or PETG, empty when the file does not say
  std::vector<std::string> notes;
};

extern const std::vector<std::string> MODEL_TYPES;  // .3mf .stl .step .stp .obj
extern std::string stepReader;                      // where stepread.exe is, set at start

bool isModel(const std::string& name);
Model openModel(const std::string& path);           // an OBJ also reads the .mtl files it names, from the same folder
Model parseModel(const std::string& raw, const std::string& name, const std::string& mtl = "");  // the same from memory
std::string filamentFile(const std::string& type);  // the file in the filaments folder for a type: PETG-CF is petg_cf.ini

// One reader per format. Triangles are collected here before they are joined into a mesh.
struct Soup { std::vector<V3> corners; std::vector<uint32_t> colors; };
Model parse3mf(const std::string& raw, const std::string& name);
Model parseObj(const std::string& raw, const std::string& name, const std::string& mtl);
std::vector<std::string> objLibraries(const std::string& raw);  // the .mtl files an OBJ names
Model parseStep(const std::string& raw, const std::string& name);

// "1.5" to 1.5 at p, skipping blanks first. Moves p past the number, or leaves it when there is none.
bool readNumber(const char*& p, const char* end, double& v);
