# LunaSVG for MyPic

This directory contains the library sources and headers from [LunaSVG v3.5.0](https://github.com/sammycage/lunasvg/tree/v3.5.0), including its bundled PlutoVG 1.3.1. The upstream examples, packaging files and build scripts are omitted. MyPic builds both components as one static library with the MSVC static runtime.

MyPic disables image references outside the SVG, bounds embedded bitmap dimensions, limits document nesting to 128 levels and caps the number of nodes at 250,000 including clones. The parser rejects unclosed elements. Windows font discovery uses the system Windows directory. Text with missing Chinese glyphs can fall back to Microsoft YaHei, using the same font for layout and drawing.

The original notices are in [LunaSVG.txt](../licenses/LunaSVG.txt), [PlutoVG.txt](../licenses/PlutoVG.txt), [FTL.txt](../licenses/FTL.txt) and [stb.txt](../licenses/stb.txt). The build copies these files to the portable package.
