# RmlUi (third_party/rmlui, MIT) with its FreeType font engine (third_party/freetype, FTL): the overlays over the
# game's picture (port/ui/: the profiler and the notices). Both copied into the repository, as libchdr is, so a release builds without the network. Third-party
# code: no warnings, optimised in every build type.
set(STA_FREETYPE ${CMAKE_CURRENT_LIST_DIR}/../third_party/freetype)
add_library(sta_freetype STATIC
    ${STA_FREETYPE}/src/base/ftbase.c
    ${STA_FREETYPE}/src/base/ftinit.c
    ${STA_FREETYPE}/src/base/ftsystem.c
    ${STA_FREETYPE}/src/base/ftdebug.c
    ${STA_FREETYPE}/src/base/ftbitmap.c
    ${STA_FREETYPE}/src/base/ftglyph.c
    ${STA_FREETYPE}/src/base/ftmm.c
    ${STA_FREETYPE}/src/base/ftstroke.c
    ${STA_FREETYPE}/src/base/ftsynth.c
    ${STA_FREETYPE}/src/truetype/truetype.c
    ${STA_FREETYPE}/src/sfnt/sfnt.c
    ${STA_FREETYPE}/src/smooth/smooth.c
    ${STA_FREETYPE}/src/autofit/autofit.c
    ${STA_FREETYPE}/src/psnames/psnames.c
    ${STA_FREETYPE}/src/cff/cff.c
    ${STA_FREETYPE}/src/psaux/psaux.c
    ${STA_FREETYPE}/src/pshinter/pshinter.c)
target_include_directories(sta_freetype SYSTEM PUBLIC ${STA_FREETYPE}/include PRIVATE ${STA_FREETYPE})
target_compile_definitions(sta_freetype PRIVATE FT2_BUILD_LIBRARY
    "FT_CONFIG_MODULES_H=<citadel/ftmodule.h>" "FT_CONFIG_OPTIONS_H=<citadel/ftoption.h>")
target_compile_options(sta_freetype PRIVATE -w -O2)
set_target_properties(sta_freetype PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(STA_RMLUI ${CMAKE_CURRENT_LIST_DIR}/../third_party/rmlui)
file(GLOB_RECURSE STA_RMLUI_SOURCES CONFIGURE_DEPENDS ${STA_RMLUI}/Source/Core/*.cpp)
add_library(sta_rmlui STATIC ${STA_RMLUI_SOURCES})
target_include_directories(sta_rmlui SYSTEM PUBLIC ${STA_RMLUI}/Include)
target_compile_definitions(sta_rmlui PUBLIC RMLUI_STATIC_LIB PRIVATE RMLUI_FONT_ENGINE_FREETYPE "RMLUI_VERSION=\"6.3\"")
target_link_libraries(sta_rmlui PRIVATE sta_freetype)
target_compile_options(sta_rmlui PRIVATE -w -O2)
set_target_properties(sta_rmlui PROPERTIES CXX_STANDARD 17 POSITION_INDEPENDENT_CODE ON)
