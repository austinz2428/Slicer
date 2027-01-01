// stepread in.step out.tri: turns a STEP file into triangles with the OpenCascade CAD kernel.
// A program of its own, so the slicer starts without these libraries and survives a file that crashes them.
// The output is "TRI1", then per triangle nine doubles (mm) and one uint32 colour (0xRRGGBB, or 0xFFFFFFFF for none).
// When something is wrong it is "ERR " and a message instead.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <IMeshTools_Parameters.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <NCollection_DataMap.hxx>
#include <Poly_Triangulation.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <Standard_ErrorHandler.hxx>
#include <Standard_Failure.hxx>
#include <TDF_LabelSequence.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

static const uint32_t NONE = 0xFFFFFFFF;
static Handle(XCAFDoc_ColorTool) colors;
static FILE* out;
static size_t triangles = 0;
typedef NCollection_DataMap<TopoDS_Shape, uint32_t, TopTools_ShapeMapHasher> Paint;

static uint32_t colorOf(const TDF_Label& l, uint32_t other) {
  Quantity_Color c;
  if (!colors->GetColor(l, XCAFDoc_ColorSurf, c) && !colors->GetColor(l, XCAFDoc_ColorGen, c)) return other;
  double r, g, b; c.Values(r, g, b, Quantity_TOC_sRGB);
  auto byte = [](double v) { return (uint32_t)(std::min(1.0, std::max(0.0, v)) * 255 + 0.5); };
  return byte(r) << 16 | byte(g) << 8 | byte(b);
}

static void face(const TopoDS_Face& f, const gp_Trsf& place, uint32_t color) {
  TopLoc_Location at; Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, at);
  if (t.IsNull()) return;
  gp_Trsf m = place.Multiplied(at.Transformation());
  bool turned = (f.Orientation() == TopAbs_REVERSED) != m.IsNegative();
  for (int i = 1; i <= t->NbTriangles(); i++) {
    int n[3]; t->Triangle(i).Get(n[0], n[1], n[2]);
    if (turned) std::swap(n[1], n[2]);
    double v[9];
    for (int k = 0; k < 3; k++) { gp_Pnt p = t->Node(n[k]).Transformed(m); v[k * 3] = p.X(); v[k * 3 + 1] = p.Y(); v[k * 3 + 2] = p.Z(); }
    fwrite(v, 8, 9, out); fwrite(&color, 4, 1, out); triangles++;
  }
}

// Colours go from the outside in: an assembly colours what it holds, and a body or face can have its own.
static void paint(const TopoDS_Shape& s, const gp_Trsf& place, const Paint& own, uint32_t color) {
  own.Find(s, color);
  if (s.ShapeType() == TopAbs_FACE) { face(TopoDS::Face(s), place, color); return; }
  for (TopoDS_Iterator i(s); i.More(); i.Next()) if (i.Value().ShapeType() <= TopAbs_FACE) paint(i.Value(), place, own, color);
}

static void visit(const TDF_Label& l, const gp_Trsf& place, uint32_t color, int depth) {
  if (depth > 64) return;
  TDF_Label shape = l; gp_Trsf at = place;
  if (XCAFDoc_ShapeTool::IsReference(l)) {
    at = place.Multiplied(XCAFDoc_ShapeTool::GetLocation(l).Transformation());
    XCAFDoc_ShapeTool::GetReferredShape(l, shape);
    color = colorOf(shape, color); color = colorOf(l, color);  // a colour on this one copy wins over the part's own
  } else color = colorOf(l, color);
  if (XCAFDoc_ShapeTool::IsAssembly(shape)) {
    TDF_LabelSequence parts; XCAFDoc_ShapeTool::GetComponents(shape, parts);
    for (int i = 1; i <= parts.Length(); i++) visit(parts.Value(i), at, color, depth + 1);
    return;
  }
  TopoDS_Shape s = XCAFDoc_ShapeTool::GetShape(shape);
  if (s.IsNull()) return;
  Paint own; TDF_LabelSequence subs; XCAFDoc_ShapeTool::GetSubShapes(shape, subs);
  for (int i = 1; i <= subs.Length(); i++) { uint32_t c = colorOf(subs.Value(i), NONE); if (c != NONE) own.Bind(XCAFDoc_ShapeTool::GetShape(subs.Value(i)), c); }
  paint(s, at, own, color);
}

static std::string run(const char* in) {
  Message::DefaultMessenger()->ChangePrinters().Clear();
  Handle(TDocStd_Document) doc = new TDocStd_Document("XmlXCAF");
  STEPCAFControl_Reader r; r.SetColorMode(true); r.SetNameMode(false); r.SetLayerMode(false); r.SetPropsMode(false);
  if (r.ReadFile(in) != IFSelect_RetDone) return "is not a readable STEP file, or it is cut off";
  if (!r.Transfer(doc)) return "has no shape this slicer can read";
  Handle(XCAFDoc_ShapeTool) shapes = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
  colors = XCAFDoc_DocumentTool::ColorTool(doc->Main());
  TDF_LabelSequence roots; shapes->GetFreeShapes(roots);
  Bnd_Box box;
  for (int i = 1; i <= roots.Length(); i++) BRepBndLib::Add(XCAFDoc_ShapeTool::GetShape(roots.Value(i)), box, false);
  if (box.IsVoid()) return "has no surfaces, only points, lines or notes";
  // 0.02 mm is finer than any printer draws. A model too big for a printer will be scaled down, so it gets a coarser mesh.
  double size = std::sqrt(box.SquareExtent());
  IMeshTools_Parameters p; p.Deflection = std::max(0.02, size / 20000); p.Angle = size > 1000 ? 0.5 : 0.2; p.InParallel = true;
  for (int i = 1; i <= roots.Length(); i++) BRepMesh_IncrementalMesh(XCAFDoc_ShapeTool::GetShape(roots.Value(i)), p);
  fwrite("TRI1", 1, 4, out);
  for (int i = 1; i <= roots.Length(); i++) visit(roots.Value(i), gp_Trsf(), NONE, 0);
  return triangles ? "" : "has no surfaces, only points, lines or notes";
}

int main(int argc, char** argv) {
  if (argc != 3 || !(out = fopen(argv[2], "wb"))) { fprintf(stderr, "stepread in.step out.tri\n"); return 2; }
  std::string err;
  try { OCC_CATCH_SIGNALS err = run(argv[1]); }
  catch (Standard_Failure& e) { err = std::string("could not be converted (") + e.DynamicType()->Name() + ")"; }
  catch (std::exception& e) { err = std::string("could not be converted (") + e.what() + ")"; }
  if (!err.empty()) { rewind(out); fwrite(("ERR " + err).c_str(), 1, err.size() + 5, out); }
  bool full = fclose(out) != 0;
  return err.empty() && !full ? 0 : 1;
}
