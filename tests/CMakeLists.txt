add_executable(unit_tests
  unit/main.cpp
  unit/base64_test.cpp
  unit/bookmarks_test.cpp
  unit/browser_import_test.cpp
  unit/calendar_test.cpp
  unit/cosmetic_rules_test.cpp
  unit/crypto_test.cpp
  unit/daily_use_test.cpp
  unit/discard_policy_test.cpp
  unit/extension_package_test.cpp
  unit/file_test.cpp
  unit/filter_lists_test.cpp
  unit/filter_rules_test.cpp
  unit/firefox_profile_test.cpp
  unit/form_data_test.cpp
  unit/free_path_test.cpp
  unit/geometry_test.cpp
  unit/json_test.cpp
  unit/json_text_test.cpp
  unit/line_editor_test.cpp
  unit/menu_item_test.cpp
  unit/motion_test.cpp
  unit/page_problem_test.cpp
  unit/passwords_test.cpp
  unit/path_test.cpp
  unit/pick_test.cpp
  unit/scriptlets_test.cpp
  unit/session_codec_test.cpp
  unit/site_zoom_test.cpp
  unit/spaces_test.cpp
  unit/suggestions_test.cpp
  unit/tab_model_test.cpp
  unit/time_format_test.cpp
  unit/ui_thread_test.cpp
  unit/update_test.cpp
  unit/url_input_test.cpp
  unit/url_skip_test.cpp
  unit/user_language_test.cpp
  unit/utf_test.cpp
  unit/zip_reader_test.cpp)
target_include_directories(unit_tests PRIVATE unit)
target_link_libraries(unit_tests PRIVATE sill_core sill_platform)
if(NOT WIN32)
  target_sources(unit_tests PRIVATE unit/consent_test.cpp unit/http_test.cpp unit/shell_test.cpp)
  # The crypto test emulates Chromium's NSS init after ours.
  target_include_directories(unit_tests SYSTEM PRIVATE
    "${CMAKE_SYSROOT}/usr/include/nss"
    "${CMAKE_SYSROOT}/usr/include/nspr")
  # The consent test builds GVariants; glib comes from the sysroot.
  target_include_directories(unit_tests SYSTEM PRIVATE
    "${CMAKE_SYSROOT}/usr/include/glib-2.0"
    "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/glib-2.0/include")
  target_link_libraries(unit_tests PRIVATE
    "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/libglib-2.0.so"
    "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/libgobject-2.0.so")
endif()

if(WIN32)
  # Used by the e2e checks of screen readers.
  add_executable(uia_field e2e/uia_field.cpp)
  target_link_libraries(uia_field PRIVATE sill_options ole32 oleaut32 uiautomationcore uuid)
  target_link_options(uia_field PRIVATE -municode)
endif()

if(NOT WIN32)
  # Starts the engine in a window of its own; run under Xvfb by CI.
  add_executable(cef_smoke engine/cef_smoke.cpp)
  target_link_libraries(cef_smoke PRIVATE sill_engine
    "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/libX11.so")
  sill_uses_engine(cef_smoke)

  # Asks whether a declarativeNetRequest extension blocks in the engine and in other contexts.
  add_executable(cef_extension engine/cef_extension.cpp)
  target_link_libraries(cef_extension PRIVATE sill_engine sill_cef
    "${CMAKE_SYSROOT}/usr/lib/x86_64-linux-gnu/libX11.so")
  sill_uses_engine(cef_extension)
endif()
