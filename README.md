<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-dark.svg">
    <img src="assets/logo.svg" width="112" alt="Slicer logo">
  </picture>
</p>

<h1 align="center">Slicer</h1>

Turns a 3MF, STL, STEP or OBJ model into G-code for a filament 3D printer. Written in C++17.

![The slicer window with a phone holder cut open at layer 96, showing walls and infill](assets/screenshot.png)

## Use

[Build it](#build) first, then double-click `slicer.exe`. Drop a model into the window or choose one, change the settings, then press **Save G-code**. The preview updates as you go. Models in the `models` folder show up as buttons, `.ini` files in `profiles` show up as printers, and those in `filaments` as filaments. The price per kg is kept for each filament. Your last settings are kept in `last_settings.ini`.

The window is Microsoft Edge without its browser controls (your normal browser if Edge is missing), talking to `slicer.exe` on this PC only. Closing the window also ends `slicer.exe`.

You can also drop a model on the `slicer.exe` icon. The `.gcode` and a 3D preview page then land next to the model.

There are profiles for the Flashforge AD5X, the Ender 3 and a fast direct drive printer. For your own printer, copy a file from `profiles` next to `slicer.exe`, name it `slicer.ini` and edit it. It becomes the first printer in the window and is used for drops on the icon.

From a terminal:

```
slicer                      (opens the window, add a model there)
slicer bag_clip.stl
slicer model.stl -o part.gcode --config profiles/ender3.ini --infill 25 --supports 1
slicer model.stl --config slicer.ini --filament petg --supports 1 --support_type tree
slicer --help
```

`--help` lists every setting with its default. Settings on the command line win over the file.

**Before the first print:** set the bed size, temperatures, retraction and start G-code for your printer. The defaults are for a 220 x 220 mm Marlin printer with PLA and a bowden tube. Bambu printers want their own `.3mf` files and will not take this G-code as it is. Nothing from this slicer has been printed yet, so stay near the printer for the first one.

The preview plays the print line by line. Up and down change the layer, left and right step through it, space plays. The bars on the right show how long each layer takes.

## Files it opens

| File | What comes along |
|---|---|
| `.3mf` | Real size, colors, plates and print settings |
| `.stl` | Shape only |
| `.step`, `.stp` | Exact CAD shape, turned into triangles within 0.02 mm, and colors |
| `.obj` | Shape, and colors from its `.mtl` file or its corners. Open the `.obj` and `.mtl` together |

To try them all, `models` has the same phone holder as a 3MF, an STL, a STEP and an OBJ file.

- **Settings in a 3MF** are used right away: layer heights, walls, top and bottom layers, infill, supports, brim, seam and filament type. **Use mine** switches to your own, and they also come back with the next model. Speeds and temperatures always come from the chosen printer and filament. Files from Bambu Studio, OrcaSlicer and PrusaSlicer carry settings this slicer can read, files from Cura do not. In a terminal, `--own-settings` ignores them.
- **Several plates** in a 3MF show up as buttons, or as `--plate 2` in a terminal.
- **Colors** show in the preview under **Model**. The print itself uses one filament.
- **OBJ has no unit.** It is read as millimeters, or as meters when the whole model is smaller than 1.
- **Left out of a 3MF:** modifiers, hand-painted supports, textures and beam lattices. Negative parts do cut their holes.

STEP files need the `step` folder next to `slicer.exe`. `build.bat` makes it once OpenCascade is there, see [Build](#build).

![The same phone holder in the colors saved in its 3MF file](assets/model-colors.png)

## Supports

- **Lines** are quick and pull off easily. **Grid** is stiffer for tall or heavy overhangs, but uses more plastic and is harder to remove.
- **Tree** grows branches that lean around the part and join on the way down, so it leaves fewer marks and saves plastic under large overhangs. Those take longer to print, because the nozzle hops between branches.
- **Only from the bed** never stands a support on the part itself. With lines and grid, overhangs that have the part below them then get none.

## Build

Run `build.bat` on Windows (needs the C++ part of Visual Studio or its Build Tools, 2017 or newer). Elsewhere use CMake as usual. `build\tests.exe` runs the tests.

STEP files need OpenCascade, which is too big to keep here. This downloads about 250 MB and keeps 125 MB of it. Run `build.bat` again afterwards:

```
powershell -ExecutionPolicy Bypass -File tools\get_occt.ps1
```

Without it the slicer still builds and opens everything except STEP.

`python tools/check_gcode.py model.stl part.gcode 10` redraws every 10th layer from the G-code alone and compares it with the STL.

## How it works

| File | Job |
|---|---|
| `model.cpp` | Picks the reader for a file: `threemf.cpp`, `obj.cpp`, `step.cpp`, or the STL one in `mesh.cpp` |
| `stepread.cpp` | A small program of its own that turns STEP into triangles |
| `paint.cpp` | Finds the model color for every printed line |
| `mesh.cpp` | Reads STL, joins shared corners, cuts every layer at its middle and links the cuts into outlines |
| `toolpath.cpp` | Walls, solid top and bottom layers, bridges, skirt and brim |
| `supports.cpp` | Line, grid and tree supports |
| `thin.cpp` | Fills narrow areas with lines of changing width that follow the middle |
| `infill.cpp` | Gyroid, grid, triangles and lines, and the best direction for bridges |
| `plan.cpp` | Printing order, seams, travels, retractions, cooling and the time estimate |
| `output.cpp` | Writes the G-code and the preview page |
| `job.cpp` | Runs all of the above in order |
| `app.cpp`, `viewer/app.html` | The app window |

Offsetting and combining outlines is done by [Clipper2](https://github.com/AngusJohnson/Clipper2) by Angus Johnson (Boost licence). 3MF files are unzipped by [miniz](https://github.com/richgel999/miniz) (MIT licence). STEP files are read by [OpenCascade](https://github.com/Open-Cascade-SAS/OCCT) 7.9.3 (LGPL 2.1 with an exception), from its official Windows release together with the libraries it loads. Clipper2 and miniz are in `third_party`, OpenCascade is downloaded.

Not included: arc moves, multiple materials, ironing, travels that steer around holes.

## License

[MIT](LICENSE). The libraries above keep their own licenses.
