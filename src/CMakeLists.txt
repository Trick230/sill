# Layers, each depending only on the ones above it: core, platform, engine, ui, app.
add_library(sill_core STATIC
  core/base64.cpp
  core/bookmarks.cpp
  core/calendar.cpp
  core/cosmetic_rules.cpp
  core/discard_policy.cpp
  core/download_list.cpp
  core/extension_package.cpp
  core/filter_lists.cpp
  core/filter_rules.cpp
  core/form_data.cpp
  core/history.cpp
  core/json.cpp
  core/json_text.cpp
  core/motion.cpp
  core/page_problem.cpp
  core/passwords.cpp
  core/pick.cpp
  core/procedural.cpp
  core/scriptlets.cpp
  core/session_codec.cpp
  core/settings.cpp
  core/site_zoom.cpp
  core/spaces.cpp
  core/suggestions.cpp
  core/tab_model.cpp
  core/update.cpp
  core/url_input.cpp
  core/url_skip.cpp
  core/utf.cpp)
target_include_directories(sill_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sill_core PUBLIC sill_options)

if(NOT WIN32)
  return()
endif()

add_library(sill_platform STATIC
  platform/audio_label.cpp
  platform/browser_import.cpp
  platform/consent.cpp
  platform/crypto.cpp
  platform/file.cpp
  platform/http.cpp
  platform/shell.cpp
  platform/ui_thread.cpp)
target_include_directories(sill_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sill_platform PUBLIC sill_options PRIVATE bcrypt crypt32 ole32 runtimeobject shell32 shlwapi uuid winhttp)

add_library(sill_engine STATIC
  engine/blocker.cpp
  engine/dev_tools.cpp
  engine/downloads.cpp
  engine/engine.cpp
  engine/environment.cpp
  engine/environment_options.cpp
  engine/extension_events.cpp
  engine/extensions.cpp
  engine/page_pickers.cpp
  engine/permissions.cpp
  engine/prompts.cpp
  engine/tab_host.cpp
  engine/tab_view.cpp)
target_link_libraries(sill_engine PUBLIC sill_core sill_platform sill_webview2 PRIVATE advapi32 gdi32 user32)

add_library(sill_ui STATIC
  ui/accessible.cpp
  ui/address_field.cpp
  ui/dialog.cpp
  ui/extension_popup.cpp
  ui/find_bar.cpp
  ui/fonts.cpp
  ui/frame_clock.cpp
  ui/icon_cache.cpp
  ui/notices.cpp
  ui/problem_view.cpp
  ui/main_window.cpp
  ui/painter.cpp
  ui/vector_icons.cpp
  ui/menu.cpp
  ui/panel.cpp
  ui/popover.cpp
  ui/sidebar.cpp
  ui/suggestion_list.cpp
  ui/suggestion_window.cpp
  ui/theme.cpp
  ui/tip.cpp
  ui/value_picker.cpp
  ui/wallpaper.cpp)
target_link_libraries(sill_ui PUBLIC sill_core sill_engine
  PRIVATE advapi32 d2d1 dwmapi dwrite gdi32 imm32 oleaut32 shell32 uiautomationcore user32 uuid
  windowscodecs)

add_executable(sill
  app/application.cpp
  app/browser_window.cpp
  app/install.cpp
  app/main.cpp
  app/options.cpp
  app/pages.cpp
  app/single_instance.cpp
  app/updater.cpp
  "${CMAKE_SOURCE_DIR}/resources/sill.rc")
set_source_files_properties("${CMAKE_SOURCE_DIR}/resources/sill.rc" PROPERTIES OBJECT_DEPENDS
  "${CMAKE_SOURCE_DIR}/resources/sill.ico;${CMAKE_SOURCE_DIR}/resources/sill.manifest;${CMAKE_SOURCE_DIR}/resources/fonts/Nunito.ttf")
target_link_libraries(sill PRIVATE sill_ui advapi32 ole32 shell32 shlwapi uuid)
target_link_options(sill PRIVATE -municode -mwindows)
add_custom_command(TARGET sill POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${WEBVIEW2_DIR}/x64/WebView2Loader.dll" "$<TARGET_FILE_DIR:sill>")
