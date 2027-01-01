// Shapes with known answers. Run: build\tests.exe
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include "plan.h"
#include "geom.h"
#include "job.h"
#include "miniz.h"
#include "model.h"
#include "paint.h"

static int failed = 0;
static void check(bool ok, const char* what, double got = 0) { printf("%s %s", ok ? "  ok  " : " FAIL ", what); if (!ok) { printf("  (got %g)", got); failed++; } printf("\n"); }
static bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

using Tris = std::vector<V3>;
static Tris box(double x0, double y0, double z0, double x1, double y1, double z1, bool inward = false) {
  V3 p[8]; for (int i = 0; i < 8; i++) p[i] = {i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0};
  int f[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4}, {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
  Tris t; for (auto& q : f) { t.push_back(p[q[0]]); t.push_back(p[q[inward ? 2 : 1]]); t.push_back(p[q[inward ? 1 : 2]]); }
  return t;
}
static Tris operator+(Tris a, const Tris& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

struct Job { Mesh m; SliceResult s; std::vector<Layer> l; Plan p; };
static Job go(const Tris& t, const Config& c) { Job j; j.m.weld(t); j.m.place(c); j.s = sliceMesh(j.m, c); j.l = makeLayers(j.s, c); j.p = makePlan(j.l, c); return j; }
static double plastic(const Job& j, std::function<bool(Role)> use = [](Role r) { return r != Skirt && r != Support && r != Interface; }) {
  double e = 0; for (int r = 0; r < ROLES; r++) if (use((Role)r)) e += j.p.stats.roleFilament[r];
  return e * 3.14159265 / 4 * 1.75 * 1.75;
}
static void writeStl(const std::string& path, const Tris& t, bool ascii) {
  std::ofstream f(path, std::ios::binary);
  if (ascii) { f << "solid x\n"; for (size_t i = 0; i < t.size(); i += 3) { f << "facet normal 0 0 0\nouter loop\n"; for (int k = 0; k < 3; k++) f << "vertex " << t[i + k].x << " " << t[i + k].y << " " << t[i + k].z << "\n"; f << "endloop\nendfacet\n"; } f << "endsolid\n"; return; }
  char head[80] = "solid but really binary"; f.write(head, 80); uint32_t n = (uint32_t)t.size() / 3; f.write((char*)&n, 4);
  for (size_t i = 0; i < t.size(); i += 3) { float v[12] = {}; for (int k = 0; k < 3; k++) { v[3 + k * 3] = (float)t[i + k].x; v[4 + k * 3] = (float)t[i + k].y; v[5 + k * 3] = (float)t[i + k].z; } f.write((char*)v, 48); f.write("\0\0", 2); }
}
static std::string zip(const std::vector<std::pair<std::string, std::string>>& files) {
  mz_zip_archive z = {}; mz_zip_writer_init_heap(&z, 0, 0); void* p; size_t n;
  for (auto& f : files) mz_zip_writer_add_mem(&z, f.first.c_str(), f.second.data(), f.second.size(), MZ_BEST_COMPRESSION);
  mz_zip_writer_finalize_heap_archive(&z, &p, &n); std::string s((char*)p, n); mz_free(p); mz_zip_writer_end(&z); return s;
}
// A box as 3MF text. `extra` goes into its first triangle.
static std::string box3mf(double x, double y, double z, const std::string& extra = "") {
  Mesh m; m.weld(box(0, 0, 0, x, y, z)); std::ostringstream o; o << "<mesh><vertices>";
  for (auto& v : m.v) o << "<vertex x=\"" << v.x << "\" y=\"" << v.y << "\" z=\"" << v.z << "\"/>";
  o << "</vertices><triangles>"; for (size_t i = 0; i < m.t.size(); i++) o << "<triangle v1=\"" << m.t[i][0] << "\" v2=\"" << m.t[i][1] << "\" v3=\"" << m.t[i][2] << "\" " << (i ? "" : extra) << "/>";
  o << "</triangles></mesh>"; return o.str();
}
static int count(const Mesh& m, uint32_t c) { int n = 0; for (uint32_t k : m.color) n += k == c; return n; }
static std::string setting(const Model& m, const std::string& k) { for (auto& s : m.settings) if (s.first == k) return s.second; return "-"; }
static Mesh openStl(const std::string& p) { return openModel(p).plates[0]; }
static std::string message(std::function<void()> f) { try { f(); } catch (std::exception& e) { return e.what(); } return ""; }

int main() {
  Config c; c.elephant_foot = 0;
  Config full = c; full.infill = 100;

  printf("slicing\n");
  Job cube = go(box(0, 0, 0, 20, 20, 20), c);
  check(cube.l.size() == 100, "a 20 mm cube has 100 layers", (double)cube.l.size());
  bool all = true; for (auto& l : cube.s.layers) all &= l.size() == 1 && near(area(l), 400, 0.01);
  check(all, "every layer is one 400 mm2 square");
  check(cube.m.openEdges == 0 && !cube.m.flipped, "the cube is watertight");
  Job hollow = go(box(0, 0, 0, 20, 20, 20) + box(5, 5, 5, 15, 15, 15, true), c);
  check(near(area(hollow.s.layers[50]), 300, 0.01) && near(area(hollow.s.layers[2]), 400, 0.01), "a cavity stays empty", area(hollow.s.layers[50]));
  Job over = go(box(0, 0, 0, 20, 20, 10) + box(10, 0, 0, 30, 20, 10), c);
  check(over.s.layers[5].size() == 1 && near(area(over.s.layers[5]), 600, 0.01), "overlapping bodies merge", area(over.s.layers[5]));
  Job inv = go(box(0, 0, 0, 20, 20, 20, true), c);
  check(inv.m.flipped && near(area(inv.s.layers[9]), 400, 0.01), "an inside-out model is turned around");
  Tris torn = box(0, 0, 0, 20, 20, 20); torn.erase(torn.begin() + 12, torn.begin() + 15);
  Job tj = go(torn, c);
  check(tj.m.openEdges == 3 && tj.s.repaired > 0 && near(area(tj.s.layers[50]), 400, 0.5), "a missing triangle is reported and closed", area(tj.s.layers[50]));

  printf("plastic\n");
  Job solid = go(box(0, 0, 0, 20, 20, 20), full);
  check(near(plastic(solid) / 8000, 0.99, 0.02), "a solid cube uses its own volume", plastic(solid) / 8000);
  for (std::string pat : {"gyroid", "grid", "triangles", "lines"}) {
    Config k = c; k.infill_pattern = pat; k.infill = 20; k.walls = 1; k.top_layers = k.bottom_layers = 0;
    Job j = go(box(0, 0, 0, 60, 60, 8), k);
    double got = plastic(j, [](Role r) { return r == Sparse; }) / (59.2 * 59.2 * 8);
    check(near(got, 0.20, 0.025), ("20% " + pat + " fills about 20%").c_str(), got);
  }
  for (double w : {0.3, 0.45, 0.6, 0.75, 0.9, 1.1, 1.3, 1.7, 2.2, 3.1}) {
    Job j = go(box(0, 0, 0, 40, w, 4), full);
    double got = plastic(j) / (40 * w * 4); char b[80]; snprintf(b, sizeof b, "a %.2f mm wall is filled, not skipped or flooded", w);
    check(got > 0.84 && got < 1.05, b, got);
  }

  check(thinFailures == 0, "every thin area could be triangulated", thinFailures);

  printf("bridges and supports\n");
  Tris table = box(0, 0, 0, 5, 20, 5) + box(25, 0, 0, 30, 20, 5) + box(0, 0, 5, 30, 20, 8);
  Job br = go(table, c);
  double along = 0, across = 0;
  for (size_t i = 1; i < br.p.moves.size(); i++) { auto &a = br.p.moves[i - 1], &b = br.p.moves[i]; if (b.role == Bridge) { along += std::fabs(b.x - a.x); across += std::fabs(b.y - a.y); } }
  check(along > 200 && along > across * 10, "a table top is bridged from leg to leg", along / (across + 1e-9));
  Tris tee = box(8, 8, 0, 12, 12, 10) + box(0, 0, 10, 20, 20, 13);
  Config sc = c; sc.supports = 1; Job su = go(tee, sc);
  bool clear = true; size_t lines = 0;
  for (size_t L = 0; L < su.l.size(); L++) { Area part(grow(su.l[L].region, 0.3)); for (auto& p : su.l[L].support) { lines++; for (size_t i = 1; i < p.pts.size(); i++) clear &= !part.inside(p.pts[i]) && !part.crosses(p.pts[i - 1], p.pts[i]); } }
  check(lines > 100 && clear, "support stands under a T and never touches its stem", (double)lines);
  check(su.l[49].support.empty() && !su.l[48].support.empty(), "one empty layer separates support from the part");
  check(go(tee, c).p.stats.roleFilament[Support] == 0, "no support unless asked for");
  check(plastic(go(box(0, 0, 0, 20, 20, 20), sc), [](Role r) { return r == Support; }) == 0, "a cube needs no support");

  // Every kind of support: clear of the part, resting on something at every layer, and right under what hangs.
  Tris shelf = box(0, 0, 0, 30, 30, 4) + box(0, 0, 4, 4, 30, 30) + box(0, 0, 30, 30, 30, 33);                        // hangs over its own base
  Tris ledge = box(0, 0, 0, 30, 30, 4) + box(0, 0, 4, 4, 30, 30) + box(0, 0, 30, 60, 30, 33);                       // half of it hangs over the bed
  auto strokes = [](const std::vector<Path>& ps, double r) {
    Paths64 a; for (auto& p : ps) { Path64 q; for (auto& v : p.pts) q.push_back(units(v)); if (p.closed) q.push_back(q[0]); a.push_back(q); }
    return Clipper2Lib::InflatePaths(a, r * SCALE, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Round);
  };
  double used[3] = {}; int which = 0;
  for (std::string type : {"lines", "grid", "tree"}) {
    Config k = sc; k.support_type = type;
    int m = 0;
    for (auto* model : {&tee, &shelf, &ledge}) {
      Job j = go(*model, k); std::string on = std::string(m == 0 ? "a T" : m == 1 ? "a shelf" : "a ledge"); m++;
      size_t count = 0, touch = 0, loose = 0; double roof = 0, hang = 0;
      for (size_t L = 0; L < j.l.size(); L++) {
        Area part(grow(j.l[L].region, 0.3));
        Area below(L ? unite(strokes(j.l[L - 1].support, 0.75), grow(L > 1 ? unite(j.l[L - 1].region, j.l[L - 2].region) : j.l[L - 1].region, 0.75)) : Paths64());
        for (auto& p : j.l[L].support) for (size_t i = 0; i < p.pts.size(); i++) {
          count++; touch += part.inside(p.pts[i]) || (i && part.crosses(p.pts[i - 1], p.pts[i]));
          loose += L && p.role == Support && !below.inside(p.pts[i]);
        }
        if (L + 2 < j.l.size()) {
          Paths64 over2 = minus(j.l[L + 2].region, grow(j.l[L + 1].region, 0.6));
          if (area(over2) > 20) { hang += area(over2); roof += area(common(over2, strokes(j.l[L].support, 1.2))); }
        }
      }
      check(count > 100 && !touch, (type + " support stays clear of " + on).c_str(), (double)touch);
      check(loose * 100 <= count, (type + " support under " + on + " never starts in the air").c_str(), 100.0 * loose / count);
      check(roof > hang * 0.85, (type + " support reaches everything that hangs on " + on).c_str(), roof / hang);
      if (m == 3) used[which] = plastic(j, [](Role r) { return r == Support; });
    }
    Config b = k; b.support_bed_only = 1; Job j = go(ledge, b); size_t some = 0, on = 0;
    Area base(grow(j.l[10].region, -0.6));  // trees may lean over the base plate higher up, but nothing may stand on it
    for (auto& l : j.l) for (auto& p : l.support) for (auto& q : p.pts) { some++; on += l.z > 4 && l.z < 4.5 && base.inside(q); }
    check(some > 100 && !on, (type + " support can be kept off the model").c_str(), (double)on);
    check(go(shelf, b).p.stats.roleFilament[Support] == 0 || type == "tree", (type + " support is left out where only the model is below").c_str());
    which++;
  }
  check(used[2] < used[0] && used[0] < used[1], "trees use the least plastic and a grid the most", used[2] / used[0]);
  { std::ofstream f("spool.ini"); f << "max_flow = 99\nspeed_outer = 10\nnozzle_temp = 240\n"; }
  Config fil = c; fil.loadFilament("spool.ini"); remove("spool.ini");
  check(fil.max_flow == c.max_flow && fil.speed_outer == 10 && fil.nozzle_temp == 240, "a filament slows the printer down but never speeds it up", fil.max_flow);

  printf("time and G-code\n");
  Job tower = go(box(0, 0, 0, 8, 8, 10), c);
  bool slow = true; for (size_t i = 1; i + 1 < tower.p.layers.size(); i++) slow &= tower.p.layers[i].time > c.min_layer_time * 0.93 || !tower.p.layers[i].slowed;
  check(slow && tower.p.stats.slowedLayers > 40, "layers of a small tower are slowed to cool", tower.p.stats.slowedLayers);
  writeGcode("test.gcode", cube.p, c, "cube");
  std::ifstream g("test.gcode"); std::string line; double e = 0, pull = 0, z = 0, zmax = 0; bool bed = true, up = true;
  while (std::getline(g, line)) {
    if (line.compare(0, 2, "G1") && line.compare(0, 2, "G0")) continue;
    if (line == "G1 Z5 F600") break;   // the end G-code
    std::istringstream w(line); std::string t; bool xy = false; double de = 0;
    while (w >> t) { double v = atof(t.c_str() + 1); if (t[0] == 'X' || t[0] == 'Y') { xy = true; bed &= v >= 0 && v <= 220; } if (t[0] == 'E') de = v; if (t[0] == 'Z') { z = v; } }
    if (de > 0 && xy) { e += de; up &= z >= zmax - 1e-9; zmax = z; } else pull += de;
  }
  check(near(e, cube.p.stats.filament, 0.01), "the E values add up to the reported filament", e - cube.p.stats.filament);
  check(near(pull, -c.retract_length, 1e-6), "every retraction is undone, except the last one", pull);
  check(bed && up && near(zmax, 20, 1e-6), "moves stay on the bed and only climb", zmax);

  printf("files and settings\n");
  writeStl("a.stl", box(0, 0, 0, 10, 20, 30), true); writeStl("b.stl", box(0, 0, 0, 10, 20, 30), false);
  Mesh a = openStl("a.stl"), b = openStl("b.stl");
  check(near(a.volume(), 6000, 1e-6) && near(b.volume(), 6000, 1e-6), "ASCII and binary files load the same");
  { std::ofstream f("bad.stl"); f << "hello"; }
  check(message([] { openStl("bad.stl"); }).find("not a readable STL") != std::string::npos, "a broken file gets a clear error");
  check(message([] { Config k; k.set("infil", "3"); }).find("unknown setting") != std::string::npos, "a misspelt setting is refused");
  check(message([] { Config k; k.set("infill", "3x"); }).find("needs a number") != std::string::npos, "a setting that is not a number is refused");
  check(!message([] { Config k; k.set("layer_height", "0.6"); k.check(); }).empty(), "a layer thicker than the nozzle allows is refused");
  Config rot = c; rot.rotate_x = 90; Mesh r = b; r.place(rot);
  check(near(r.hi.z, 20, 1e-6) && near(r.lo.z, 0, 1e-9) && r.volume() > 0, "rotating drops the model back onto the bed", r.hi.z);

  printf("3MF, OBJ and STEP\n");
  const std::string head = "<?xml version=\"1.0\"?><!-- <object id=\"9\"> --><model unit=\"inch\" xmlns:m=\"x\"><resources>", ROOT = "3D/3dmodel.model";
  Model m3 = parseModel(zip({{ROOT, head + "<basematerials id=\"1\"><base name=\"a\" displaycolor=\"#FF0000\"/><base name=\"b\" displaycolor=\"#0000FFFF\"/></basematerials><object id=\"2\" pid=\"1\" pindex=\"0\">" +
    box3mf(1, 2, 3, "pid=\"1\" p1=\"1\"") + "</object><object id=\"3\" type=\"support\">" + box3mf(9, 9, 9) + "</object></resources><build><item objectid=\"2\" transform=\"0 1 0 -1 0 0 0 0 1 5 5 5\"/><item objectid=\"2\" transform=\"-1 0 0 0 1 0 0 0 1 5 5 5\"/><item objectid=\"3\"/></build></model>"}}), "a.3mf");
  const Mesh& m0 = m3.plates[0];
  check(near(m0.volume(), 2 * 6 * 25.4 * 25.4 * 25.4, 0.1) && m0.openEdges == 0 && m0.t.size() == 24, "a 3MF in inches opens in its real size, turned and mirrored copies stay solid", m0.volume());
  check(near(m0.lo.x, 3 * 25.4, 1e-3) && near(m0.hi.x, 5 * 25.4, 1e-3) && near(m0.lo.y, 5 * 25.4, 1e-3) && near(m0.hi.y, 7 * 25.4, 1e-3), "copies land where the 3MF puts them", m0.lo.x / 25.4);
  check(count(m0, 0xFF0000) == 22 && count(m0, 0x0000FF) == 2, "3MF colors are read", count(m0, 0xFF0000));

  // The layout Bambu Studio and OrcaSlicer write: shapes in files of their own, and plates, filaments and settings beside them.
  std::string part = "<model unit=\"millimeter\"><resources><object id=\"1\">" + box3mf(20, 20, 20, "paint_color=\"1C\"") + "</object><object id=\"2\">" + box3mf(10, 10, 40) + "</object><object id=\"3\">" + box3mf(50, 50, 50) + "</object></resources></model>";
  std::string project = "<model unit=\"millimeter\" xmlns:p=\"y\"><resources><object id=\"8\"><components><component p:path=\"/3D/Objects/o.model\" objectid=\"1\"/><component p:path=\"/3D/Objects/o.model\" objectid=\"2\" transform=\"1 0 0 0 1 0 0 0 1 5 5 -10\"/><component p:path=\"/3D/Objects/o.model\" objectid=\"3\"/></components></object></resources>"
    "<build><item objectid=\"8\" transform=\"1 0 0 0 1 0 0 0 1 100 100 0\" printable=\"1\"/><item objectid=\"8\" transform=\"2 0 0 0 2 0 0 0 2 400 100 0\"/></build></model>";
  std::string parts = "<config><object id=\"8\"><metadata key=\"extruder\" value=\"2\"/><metadata key=\"wall_loops\" value=\"6\"/><part id=\"1\" subtype=\"normal_part\"/><part id=\"2\" subtype=\"negative_part\"/><part id=\"3\" subtype=\"modifier_part\"/></object>"
    "<plate><metadata key=\"plater_id\" value=\"1\"/><model_instance><metadata key=\"object_id\" value=\"8\"/><metadata key=\"instance_id\" value=\"0\"/></model_instance></plate><plate><metadata key=\"plater_id\" value=\"2\"/><model_instance><metadata key=\"object_id\" value=\"8\"/><metadata key=\"instance_id\" value=\"1\"/></model_instance></plate></config>";
  std::string sets = "{\"layer_height\": \"0.16\", \"wall_loops\": \"2\", \"sparse_infill_density\": \"25%\", \"sparse_infill_pattern\": \"grid\", \"enable_support\": \"1\", \"support_type\": \"tree(auto)\", \"support_threshold_angle\": \"30\", \"filament_type\": [\"PLA\", \"PETG\"], \"filament_colour\": [\"#111111\",\"#222222\",\"#333333\",\"#444444\"], \"name\": \"a \\\"b\\\" {\"}";
  Model bam = parseModel(zip({{ROOT, project}, {"3D/Objects/o.model", part}, {"Metadata/model_settings.config", parts}, {"Metadata/project_settings.config", sets}}), "b.3mf");
  check(bam.plates.size() == 2 && near(bam.plates[1].hi.x - bam.plates[1].lo.x, 40, 1e-6), "every plate of a project can be opened", (double)bam.plates.size());
  Config flat = c; flat.plate = 1; Mesh bp = bam.plates[0]; bp.place(flat); SliceResult bs = sliceMesh(bp, flat);
  check(near(area(bs.layers[75]), 300, 0.1) && bs.layers[75].size() == 2, "a negative part cuts a hole and a modifier is left out", area(bs.layers[75]));
  check(count(bam.plates[0], 0x444444) == 1 && count(bam.plates[0], 0x222222) > 10, "painted triangles and filament colors are read", count(bam.plates[0], 0x444444));
  check(setting(bam, "layer_height") == "0.16" && setting(bam, "walls") == "6" && setting(bam, "infill") == "25" && setting(bam, "infill_pattern") == "grid" && setting(bam, "supports") == "1" && setting(bam, "support_type") == "tree" && setting(bam, "support_angle") == "60" && bam.filament == "PETG", "print settings come along, an object's own ones win");
  check(filamentFile("PETG-CF") == "petg_cf.ini" && filamentFile("TPU") == "tpu_95a.ini" && filamentFile("../x").empty(), "filament types find their file");
  Config two = c; two.plate = 3; check(message([&] { sliceModel(bam, two); }).find("plates 1 to 2") != std::string::npos, "a plate that is not there is refused");

  std::string pr = "; layer_height = 0.3\n; first_layer_height = 50%\n; perimeters = 4\n; fill_density = 40%\n; fill_pattern = cubic\n; support_material = 0\n; extruder_colour = ;#00FF00\n; filament_colour = #ABCDEF;#123456\n; filament_type = ABS;PLA\n";
  std::string pc = "<config><object id=\"1\"><metadata type=\"object\" key=\"extruder\" value=\"1\"/><volume firstid=\"0\" lastid=\"5\"><metadata type=\"volume\" key=\"volume_type\" value=\"ModelPart\"/></volume><volume firstid=\"6\" lastid=\"11\"><metadata type=\"volume\" key=\"volume_type\" value=\"ModelPart\"/><metadata type=\"volume\" key=\"extruder\" value=\"2\"/></volume></object></config>";
  Model pru = parseModel(zip({{ROOT, "<model><resources><object id=\"1\">" + box3mf(5, 5, 5) + "</object></resources><build><item objectid=\"1\"/></build></model>"}, {"Metadata/Slic3r_PE.config", pr}, {"Metadata/Slic3r_PE_model.config", pc}}), "c.3mf");
  check(setting(pru, "walls") == "4" && setting(pru, "first_layer_height") == "0.15" && setting(pru, "infill_pattern") == "gyroid" && pru.notes.size() == 1 && pru.filament == "ABS", "PrusaSlicer settings are read");
  check(count(pru.plates[0], 0xABCDEF) == 6 && count(pru.plates[0], 0x00FF00) == 6, "PrusaSlicer bodies keep their own filament color", count(pru.plates[0], 0x00FF00));
  std::string good = zip({{ROOT, "<model><resources/><build/></model>"}});
  check(message([&] { parseModel(good, "e.3mf"); }).find("no model to print") != std::string::npos && message([&] { parseModel(good.substr(0, 60), "e.3mf"); }).find("cut off") != std::string::npos, "empty and cut off 3MF files get a clear error");
  check(message([&] { parseModel(zip({{ROOT, "<model><resources><object id=\"1\"><components><component objectid=\"1\"/></components></object></resources><build><item objectid=\"1\"/></build></model>"}}), "f.3mf"); }).find("contains itself") != std::string::npos, "a 3MF that contains itself is refused");

  // An L made of polygons with a dent, written with negative numbers, split lines and two materials.
  std::string obj = "# x\nmtllib l.mtl\nv 0 0 0\nv 20 0 0\nv 20 10 0\nv 10 10 0\nv 10 20 0\nv 0 20 0\n";
  for (auto p : {"0 0", "20 0", "20 10", "10 10", "10 20", "0 20"}) obj += std::string("v ") + p + " 5\r\n";
  obj += "usemtl red one\nf 6 5 4 \\\n 3 2 1\nusemtl blue\nf -6/1/1 -5/2/1 -4 -3 -2 -1\nusemtl none\n";
  for (int i = 1; i <= 6; i++) { int j = i % 6 + 1; obj += "f " + std::to_string(i) + "//3 " + std::to_string(j) + " " + std::to_string(j + 6) + " " + std::to_string(i + 6) + "\n"; }
  Model o = parseModel(obj, "l.obj", "newmtl red one\nKd 1 0 0\nnewmtl blue\nKd 0 0 1.0\n");
  check(near(o.plates[0].volume(), 1500, 1e-6) && o.plates[0].openEdges == 0 && o.plates[0].t.size() == 20, "an OBJ with dented polygons is solid", o.plates[0].volume());
  Mesh lp = o.plates[0]; lp.place(c); check(near(area(sliceMesh(lp, c).layers[10]), 300, 0.01), "the dent stays open", area(sliceMesh(lp, c).layers[10]));
  check(count(o.plates[0], 0xFF0000) == 4 && count(o.plates[0], 0x0000FF) == 4, "OBJ materials give the colors", count(o.plates[0], 0xFF0000));
  check(parseModel(obj, "l.obj").notes.size() == 1 && parseModel(obj, "l.obj").plates[0].color.empty(), "a missing .mtl file is mentioned");
  std::string tiny = "v 0 0 0 1 0 0\nv .1 0 0 1 0 0\nv 0 .1 0 1 0 0\nv 0 0 .1 1 0 0\nf 1 3 2\nf 1 2 4\nf 2 3 4\nf 3 1 4\n"; Model ti = parseModel(tiny, "t.obj");
  check(near(ti.plates[0].hi.x, 100, 1e-6) && ti.notes.size() == 1 && count(ti.plates[0], 0xFF0000) == 4, "an OBJ in meters is scaled up and says so, and corner colors are read", ti.plates[0].hi.x);
  check(message([] { parseModel("v 0 0 0\nf 1 2 3\n", "x.obj"); }).find("missing corner") != std::string::npos && message([] { parseModel("hi", "x.txt"); }).find("3MF, STL, STEP and OBJ") != std::string::npos, "broken and unknown files get a clear error");

  Painter look(lp); double cx = c.bed_x / 2 - 5, cy = c.bed_y / 2 - 5;
  check(look.at({cx, cy, 4.9}) == 0x0000FF && look.at({cx, cy, 0.1}) == 0xFF0000, "printed lines take the color of the surface they lie at");
  { Sliced s = sliceModel(o, c); check(!s.colored.color.empty() && previewText(s.plan, c, "l", &s.colored).find("\"each\":16") != std::string::npos && previewText(s.plan, c, "l").find("\"each\":12") != std::string::npos, "the preview carries colors only when there are some"); }

  stepReader = STEP_READER;
  if (!std::ifstream(stepReader)) printf("  skip STEP, the slicer was built without OpenCascade\n");
  else {
  Model st = openModel(DATA "inch_colors.step");  // a 2 x 1 x 1 inch box, red, with a green half inch hole through it, and a loose blue ball
  double inch = 25.4, real = (2 - 3.14159265 / 16 + 4.0 / 3 * 3.14159265 / 8) * inch * inch * inch;
  check(near(st.plates[0].volume() / real, 1, 0.002) && st.plates[0].openEdges == 0, "a STEP file opens solid and in its real size", st.plates[0].volume() / real);
  check(count(st.plates[0], 0xFF0000) > 8 && count(st.plates[0], 0x00FF00) > 8 && count(st.plates[0], 0x0000FF) > 100, "STEP colors are read, faces and bodies", count(st.plates[0], 0x00FF00));
  check(message([] { parseModel("ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n#1=NO", "x.step"); }).find("x.step") == 0, "a broken STEP file gets a clear error");
  }
  for (auto f : {"test.gcode", "a.stl", "b.stl", "bad.stl"}) remove(f);
  printf(failed ? "\n%d failed\n" : "\nall passed\n", failed);
  return failed ? 1 : 0;
}
