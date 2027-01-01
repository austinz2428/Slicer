#pragma once
#include <map>
#include <string>
#include <vector>

// Every setting lives in this one list: name, default, help. The .ini reader, the command line, --help and the
// settings block at the end of the G-code are all generated from it.
#define SLICER_NUMBERS(X) \
  X(layer_height, 0.2, "mm") \
  X(first_layer_height, 0.2, "mm") \
  X(line_width, 0.45, "mm, width of a printed line") \
  X(walls, 3, "loops around every outline") \
  X(top_layers, 5, "solid layers under every top surface") \
  X(bottom_layers, 4, "solid layers above every bottom surface") \
  X(infill, 15, "percent, 0 to 100") \
  X(infill_angle, 45, "degrees, for every pattern except gyroid") \
  X(infill_overlap, 15, "percent of a line that infill pushes into the walls") \
  X(elephant_foot, 0.1, "mm taken off the first layer outline, which squashes outward") \
  X(skirt_loops, 2, "loops around the whole print, also primes the nozzle") \
  X(skirt_distance, 4, "mm") \
  X(brim_width, 0, "mm, replaces the skirt when above 0") \
  X(supports, 0, "1 turns supports on") \
  X(support_bed_only, 0, "1 keeps supports off the model, they only stand on the bed") \
  X(support_angle, 50, "degrees from vertical that print without support") \
  X(support_spacing, 2.5, "mm between support lines") \
  X(support_gap_xy, 0.6, "mm between support and the part") \
  X(support_gap_layers, 1, "empty layers between support and the part") \
  X(speed_outer, 40, "mm/s") \
  X(speed_inner, 60, "mm/s") \
  X(speed_infill, 80, "mm/s") \
  X(speed_solid, 60, "mm/s") \
  X(speed_top, 40, "mm/s") \
  X(speed_gap, 30, "mm/s") \
  X(speed_bridge, 25, "mm/s, also used for walls that hang over air") \
  X(speed_support, 60, "mm/s") \
  X(speed_first_layer, 20, "mm/s") \
  X(speed_travel, 150, "mm/s") \
  X(acceleration, 1000, "mm/s^2") \
  X(junction_deviation, 0.02, "mm, only used for the time estimate") \
  X(max_flow, 11, "mm^3/s, lines are slowed to stay under this") \
  X(retract_length, 5, "mm, about 5 for bowden and 0.8 for direct drive") \
  X(retract_speed, 40, "mm/s") \
  X(retract_min_travel, 1.5, "mm, shorter travels never retract") \
  X(z_hop, 0, "mm lifted while retracted") \
  X(min_layer_time, 8, "seconds, quicker layers are slowed down so they can cool") \
  X(min_speed, 10, "mm/s, cooling never goes slower than this") \
  X(fan, 100, "percent after the first layers") \
  X(fan_off_layers, 1, "layers printed with the fan off") \
  X(nozzle_temp, 210, "C") \
  X(nozzle_temp_first, 215, "C") \
  X(bed_temp, 60, "C") \
  X(filament_diameter, 1.75, "mm") \
  X(filament_density, 1.24, "g/cm^3") \
  X(filament_cost, 20, "dollars per kg") \
  X(flow, 100, "percent") \
  X(nozzle, 0.4, "mm") \
  X(bed_x, 220, "mm") \
  X(bed_y, 220, "mm") \
  X(bed_z, 250, "mm") \
  X(plate, 1, "which plate of a 3MF project to print") \
  X(scale, 100, "percent") \
  X(rotate_x, 0, "degrees, applied before y and z") \
  X(rotate_y, 0, "degrees") \
  X(rotate_z, 0, "degrees") \
  X(threads, 0, "0 uses every core")

#define SLICER_STRINGS(X) \
  X(infill_pattern, "gyroid", "gyroid, grid, triangles or lines") \
  X(support_type, "lines", "lines, grid or tree") \
  X(filament, "PLA", "name written into the G-code") \
  X(filament_type, "PLA", "for {filament_type} in start_gcode") \
  X(seam, "aligned", "aligned, rear or nearest") \
  X(printer, "Generic Marlin", "name written into the G-code") \
  X(start_gcode, "M140 S{bed_temp}\\nM104 S{nozzle_temp_first}\\nG28\\nM190 S{bed_temp}\\nM109 S{nozzle_temp_first}", "\\n starts a new line, {setting} inserts a value") \
  X(end_gcode, "M104 S0\\nM140 S0\\nM107\\nG91\\nG1 Z5 F600\\nG90\\nG28 X\\nM84", "same rules as start_gcode")

struct Config {
#define X(n, d, h) double n = d;
  SLICER_NUMBERS(X)
#undef X
#define X(n, d, h) std::string n = d;
  SLICER_STRINGS(X)
#undef X

  void set(const std::string& key, const std::string& value);  // throws std::runtime_error with a readable message
  void load(const std::string& path);
  void loadFilament(const std::string& path);                  // a filament can slow a printer down but never speed it up
  void check() const;
  std::vector<std::pair<std::string, std::string>> dump() const;
  std::string expand(const std::string& gcode) const;          // {setting} and \n
  static std::string help();

  // A printed line has rounded sides, so neighbours sit a bit closer than one line width. Everything after the outline
  // is laid out by this spacing, and spacing * height is exactly the plastic one millimetre of line needs.
  double spacing(double h) const { return line_width - h * (1 - 0.78539816339744831); }
};
