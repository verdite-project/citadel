# RmlUi (third_party/rmlui, MIT) with its FreeType font engine (third_party/freetype, FTL): the overlays over the
# game's picture (port/ui/: the profiler and the notices). Both copied into the repository, as libchdr is, so a release builds without the network. Third-party
# code: no warnings, optimised in every build type.
set(STA_RMLUI ${CMAKE_CURRENT_LIST_DIR}/../third_party/rmlui)
file(GLOB_RECURSE STA_RMLUI_SOURCES CONFIGURE_DEPENDS ${STA_RMLUI}/Source/Core/*.cpp)
add_library(sta_rmlui STATIC ${STA_RMLUI_SOURCES})
target_include_directories(sta_rmlui SYSTEM PUBLIC ${STA_RMLUI}/Include)
target_compile_definitions(sta_rmlui PUBLIC RMLUI_STATIC_LIB PRIVATE RMLUI_FONT_ENGINE_FREETYPE "RMLUI_VERSION=\"6.3\"")
target_link_libraries(sta_rmlui PRIVATE sta_freetype)
target_compile_options(sta_rmlui PRIVATE -w -O2)
set_target_properties(sta_rmlui PROPERTIES CXX_STANDARD 17 POSITION_INDEPENDENT_CODE ON)
