# Layers, each depending only on the ones above it: core, platform, engine, ui, app.
add_library(sill_core STATIC
  core/discard_policy.cpp
  core/session_codec.cpp
  core/tab_model.cpp
  core/url_input.cpp
  core/utf.cpp)
target_include_directories(sill_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sill_core PUBLIC sill_options)
