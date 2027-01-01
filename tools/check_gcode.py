"""Checks a G-code file against the model it came from, sharing no code with the slicer (needs numpy, scipy and pillow).

  python tools/check_gcode.py model.stl print.gcode [every_nth_layer]

Redraws the plastic of each layer from the E values alone and compares it with a cut through the STL. Prints
  outside  plastic more than 0.1 mm outside the model, in % of the layer (support, skirt and brim not counted)
  missing  share of the outer 0.8 mm of the model that no plastic reaches
  solid    plastic laid down in the outer 0.8 mm compared with what fits there, 1.00 is perfect"""
import re, sys
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

PX = 0.04
def load(path):
    raw = open(path, "rb").read(); n = int.from_bytes(raw[80:84], "little")
    assert len(raw) == 84 + 50 * n, "expected a binary STL"
    t = np.frombuffer(raw, np.dtype([("n", "<f4", 3), ("v", "<f4", (3, 3)), ("a", "<u2")]), n, 84)["v"].astype(float)
    return t

def parse(path):
    layers, cur, typ, pos, h, mode, dia, settings = [], None, "", [0., 0., 0.], .2, 0, 1.75, {}
    for line in open(path):
        if line.startswith(";"):
            if line.startswith(";LAYER_CHANGE"): cur = []; layers.append([0, 0, cur])
            elif line.startswith(";Z:"): layers[-1][0] = float(line[3:])
            elif line.startswith(";HEIGHT:"): layers[-1][1] = float(line[8:])
            elif line.startswith(";TYPE:"): typ = line[6:].strip()
            elif " = " in line: k, v = line[1:].strip().split(" = ", 1); settings[k] = v
            continue
        if not re.match(r"G[01] ", line) or cur is None or "E-" in line and "X" not in line: continue
        a = {w[0]: float(w[1:]) for w in line.split(";")[0].split()[1:]}
        new = [a.get("X", pos[0]), a.get("Y", pos[1]), a.get("Z", pos[2])]
        if a.get("E", 0) > 0 and ("X" in a or "Y" in a):
            assert abs(new[2] - layers[-1][0]) < 1e-6, "extrusion at the wrong height"
            cur.append((pos[0], pos[1], new[0], new[1], a["E"], typ))
        pos = new
    return layers, settings

def cut(t, z, org, shape):
    up = t[:, :, 2] >= z; k = up.any(1) & ~up.all(1); t, up = t[k], up[k]; seg = np.zeros((len(t), 2, 2))
    for i in range(3):
        a, b = t[:, i], t[:, (i + 1) % 3]; m = up[:, i] != up[:, (i + 1) % 3]
        f = ((z - a[m, 2]) / (b[m, 2] - a[m, 2]))[:, None]; seg[m, np.where(up[m, i], 0, 1)] = a[m, :2] + (b[m, :2] - a[m, :2]) * f
    wind = np.zeros((shape[0], shape[1] + 1), np.int32)      # signed crossings along each pixel row
    for (x0, y0), (x1, y1) in (seg - org) / PX:
        d = 1 if y1 > y0 else -1
        if d < 0: x0, y0, x1, y1 = x1, y1, x0, y0
        r = np.arange(max(0, int(np.ceil(y0 - .5))), min(shape[0], int(np.ceil(y1 - .5))))
        if len(r): x = np.ceil(x0 + (x1 - x0) * (r + .5 - y0) / (y1 - y0) - .5).astype(int).clip(0, shape[1]); np.add.at(wind, (r, x), d)
    return np.cumsum(wind, 1)[:, :-1] != 0

def main(stl, gcode, every=1):
    t = load(stl); layers, st = parse(gcode); fil = np.pi / 4 * float(st["filament_diameter"]) ** 2
    lo, hi = t.min((0, 1)), t.max((0, 1)); org3 = [(lo[0] + hi[0]) / 2 - float(st["bed_x"]) / 2, (lo[1] + hi[1]) / 2 - float(st["bed_y"]) / 2, lo[2]]
    t = t - org3; lo, hi = t.min((0, 1)), t.max((0, 1)); org = lo[:2] - 2; shape = tuple(np.ceil((hi - lo)[1::-1] / PX + 4 / PX).astype(int))
    worst = dict(outside=(0, 0), missing=(0, 0)); put = room = 0; rows = []
    for n, (z, h, moves) in enumerate(layers):
        part = [m for m in moves if not m[5].startswith(("Skirt", "Support"))]
        if n % every: continue
        want = cut(t, z - h / 2, org, shape)
        img = Image.new("1", shape[::-1]); d = ImageDraw.Draw(img); vol = np.zeros(shape, np.float32)
        for x0, y0, x1, y1, e, _ in part:
            L = np.hypot(x1 - x0, y1 - y0)
            if L < 1e-6: continue
            area = e * fil / L; w = area / h + h * (1 - np.pi / 4); p = (np.array([x0, y0, x1, y1]) - np.tile(org, 2)) / PX - .5
            d.line(list(p), fill=1, width=max(1, round(w / PX)))
            for c in (p[:2], p[2:]): r = w / PX / 2; d.ellipse([*(c - r), *(c + r)], fill=1)
            k = max(1, int(L / PX * 1.5)); s = (np.arange(k) + .5) / k
            np.add.at(vol, (np.clip(p[1] + (p[3] - p[1]) * s, 0, shape[0] - 1).round().astype(int), np.clip(p[0] + (p[2] - p[0]) * s, 0, shape[1] - 1).round().astype(int)), e * fil / k)
        got = np.array(img); a = want.sum()
        if not a: continue
        far = ndimage.distance_transform_edt(~want) * PX > .1
        depth = ndimage.distance_transform_edt(want) * PX; skin = (depth > .1) & (depth < .8)
        out, miss = 100 * (got & far).sum() / a, 100 * (skin & ~got).sum() / max(1, skin.sum())
        put += vol[ndimage.binary_dilation(want & (depth < .85), iterations=3) & (depth < .85)].sum(); room += ((depth < .85) & want).sum() * PX * PX * h
        rows.append((n, out, miss))
        if out > worst["outside"][0]: worst["outside"] = (out, n)
        if miss > worst["missing"][0]: worst["missing"] = (miss, n)
    r = np.array(rows); ext = [(x[0], x[1]) for l in layers for m in l[2] for x in (m[:2], m[2:4])]
    print(f"{gcode}: {len(layers)} layers, checked {len(r)}\n  outside  mean {r[:,1].mean():.2f}%  worst {worst['outside'][0]:.2f}% (layer {worst['outside'][1]})"
          f"\n  missing  mean {r[:,2].mean():.2f}%  worst {worst['missing'][0]:.2f}% (layer {worst['missing'][1]})\n  solid    {put/room:.3f}")
    ext = np.array(ext); assert (ext >= 0).all() and (ext <= [float(st["bed_x"]), float(st["bed_y"])]).all(), "runs off the bed"

if __name__ == "__main__": main(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 1)
