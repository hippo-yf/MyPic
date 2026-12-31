# Static, offline build of LunaSVG 3.5.0 and its bundled PlutoVG 1.3.1.
add_library(lunasvg STATIC
    source/lunasvg.cpp
    source/graphics.cpp
    source/svgelement.cpp
    source/svggeometryelement.cpp
    source/svglayoutstate.cpp
    source/svgpaintelement.cpp
    source/svgparser.cpp
    source/svgproperty.cpp
    source/svgrenderstate.cpp
    source/svgtextelement.cpp
    plutovg/source/plutovg-blend.c
    plutovg/source/plutovg-canvas.c
    plutovg/source/plutovg-font.c
    plutovg/source/plutovg-matrix.c
    plutovg/source/plutovg-paint.c
    plutovg/source/plutovg-path.c
    plutovg/source/plutovg-rasterize.c
    plutovg/source/plutovg-surface.c
    plutovg/source/plutovg-ft-math.c
    plutovg/source/plutovg-ft-raster.c
    plutovg/source/plutovg-ft-stroker.c)
target_include_directories(lunasvg SYSTEM PUBLIC include PRIVATE plutovg/include)
target_compile_definitions(lunasvg PUBLIC LUNASVG_BUILD_STATIC PRIVATE PLUTOVG_BUILD_STATIC
                           STBI_MAX_DIMENSIONS=8192 _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_compile_options(lunasvg PRIVATE /utf-8 /Gy /Gw)
set_target_properties(lunasvg PROPERTIES C_STANDARD 11 CXX_STANDARD 17 MSVC_RUNTIME_LIBRARY MultiThreaded)
