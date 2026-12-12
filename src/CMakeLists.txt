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
  core/firefox_profile.cpp
  core/form_data.cpp
  core/free_path.cpp
  core/history.cpp
  core/json.cpp
  core/json_text.cpp
  core/line_editor.cpp
  core/motion.cpp
  core/page_problem.cpp
  core/path.cpp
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
  core/time_format.cpp
  core/update.cpp
  core/url_input.cpp
  core/url_skip.cpp
  core/user_language.cpp
  core/utf.cpp
  core/zip_reader.cpp)
target_include_directories(sill_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# zlib's inflate, from the pinned source in deps/. Its own flags: no warnings of ours, optimized
# on its own (sill_options flags are for C++ only).
set(SILL_ZLIB_DIR "${CMAKE_SOURCE_DIR}/deps/zlib-1.3.1")
add_library(sill_zlib STATIC
  "${SILL_ZLIB_DIR}/adler32.c"
  "${SILL_ZLIB_DIR}/crc32.c"
  "${SILL_ZLIB_DIR}/inffast.c"
  "${SILL_ZLIB_DIR}/inflate.c"
  "${SILL_ZLIB_DIR}/inftrees.c"
  "${SILL_ZLIB_DIR}/zutil.c")
target_include_directories(sill_zlib SYSTEM PUBLIC "${SILL_ZLIB_DIR}")
target_compile_options(sill_zlib PRIVATE -w -O2 -march=x86-64-v2 -ffunction-sections -fdata-sections)
target_link_libraries(sill_core PUBLIC sill_options PRIVATE sill_zlib)

if(WIN32)
  add_library(sill_platform STATIC
    platform/win/audio_label.cpp
    platform/browser_import.cpp
    platform/win/browser_import.cpp
    platform/win/consent.cpp
    platform/win/crypto.cpp
    platform/win/file.cpp
    platform/win/http.cpp
    platform/win/mapped_file.cpp
    platform/win/shell.cpp
    platform/unzip.cpp
    platform/win/ui_thread.cpp)
else()
  add_library(sill_platform STATIC
    platform/linux/audio_label.cpp
    platform/browser_import.cpp
    platform/linux/browser_import.cpp
    platform/linux/consent.cpp
    platform/linux/crypto.cpp
    platform/linux/file.cpp
    platform/linux/http.cpp
    platform/linux/mapped_file.cpp
    platform/linux/shell.cpp
    platform/unzip.cpp
    platform/linux/ui_thread.cpp)
endif()
target_include_directories(sill_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(WIN32)
  target_link_libraries(sill_platform PUBLIC sill_core sill_options PRIVATE bcrypt crypt32 ole32 runtimeobject shell32 shlwapi uuid winhttp)
else()
  # glib and NSS come from the sysroot in deps/, never from the host.
  set(SILL_SYSROOT "${CMAKE_SYSROOT}")
  target_include_directories(sill_platform SYSTEM PRIVATE
    "${SILL_SYSROOT}/usr/include/glib-2.0"
    "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/glib-2.0/include"
    "${SILL_SYSROOT}/usr/include/nss"
    "${SILL_SYSROOT}/usr/include/nspr")
  target_link_libraries(sill_platform PUBLIC sill_core sill_options
    PRIVATE "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/libglib-2.0.so"
            "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/libgio-2.0.so"
            "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/libgobject-2.0.so"
            "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/libnss3.so"
            "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/libnspr4.so" ${CMAKE_DL_LIBS})

  # CEF's C++ wrapper over its C API, from the pinned release in deps/. Its own flags, as sill_zlib.
  set(SILL_CEF_VERSION "158.0.7")
  set(SILL_CEF_DIR "${CMAKE_SOURCE_DIR}/deps/cef-linux-x86_64-${SILL_CEF_VERSION}")
  file(GLOB_RECURSE SILL_CEF_WRAPPER_SOURCES CONFIGURE_DEPENDS "${SILL_CEF_DIR}/libcef_dll/*.cc")
  list(FILTER SILL_CEF_WRAPPER_SOURCES EXCLUDE REGEX "(_dylib|_mac|_win)\\.cc$")
  add_library(sill_cef STATIC ${SILL_CEF_WRAPPER_SOURCES})
  target_include_directories(sill_cef SYSTEM PUBLIC "${SILL_CEF_DIR}")
  # NDEBUG is PUBLIC: CEF's headers change class layout with DCHECK_IS_ON, so users must match the wrapper.
  target_compile_definitions(sill_cef PUBLIC NDEBUG PRIVATE WRAPPING_CEF_SHARED)
  target_compile_options(sill_cef PRIVATE -w -Wno-unused-command-line-argument -O2 -std=c++20 -stdlib=libc++ -march=x86-64-v2
    -fno-exceptions -fno-rtti -fno-strict-aliasing -ffunction-sections -fdata-sections)
  target_link_libraries(sill_cef PUBLIC "${SILL_CEF_DIR}/Release/libcef.so")
  target_compile_definitions(sill_cef INTERFACE USING_CEF_SHARED)

  add_library(sill_engine STATIC
    engine/cef/engine_controller.cpp
    engine/cef/environment.cpp
    engine/cef/tab_view.cpp)
  target_link_libraries(sill_engine PUBLIC sill_core sill_platform
    PRIVATE sill_cef "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/libX11.so")

  # The files that libcef.so finds by the real path of the library sit beside the executables, as
  # hard links (symbolic links would send it to deps/). Only a Linux host can make them; the
  # cross-build from Windows does not run what it builds. The chrome-sandbox helper is not needed:
  # the sandbox uses user namespaces.
  if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    file(GLOB SILL_CEF_RELEASE_FILES RELATIVE "${SILL_CEF_DIR}/Release" "${SILL_CEF_DIR}/Release/*")
    list(REMOVE_ITEM SILL_CEF_RELEASE_FILES chrome-sandbox)
    foreach(file IN LISTS SILL_CEF_RELEASE_FILES)
      file(CREATE_LINK "${SILL_CEF_DIR}/Release/${file}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${file}" COPY_ON_ERROR)
    endforeach()
    file(GLOB_RECURSE SILL_CEF_RESOURCE_FILES RELATIVE "${SILL_CEF_DIR}/Resources" "${SILL_CEF_DIR}/Resources/*")
    foreach(file IN LISTS SILL_CEF_RESOURCE_FILES)
      get_filename_component(folder "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${file}" DIRECTORY)
      file(MAKE_DIRECTORY "${folder}")
      file(CREATE_LINK "${SILL_CEF_DIR}/Resources/${file}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${file}" COPY_ON_ERROR)
    endforeach()
  endif()

  # For an executable that uses the engine: finds libcef.so beside itself, and nothing in deps/.
  function(sill_uses_engine target)
    set_target_properties(${target} PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
  endfunction()

  # The window, its painter and the address field: X11 for the window, Cairo and Pango for what is
  # seen. All from the sysroot, by full path as glib is.
  set(SILL_SYSROOT_LIB "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu")
  add_library(sill_ui STATIC
    ui/linux/address_field.cpp
    ui/linux/clipboard.cpp
    ui/linux/main_window.cpp
    ui/linux/painter.cpp)
  target_include_directories(sill_ui SYSTEM PRIVATE
    "${SILL_SYSROOT}/usr/include/glib-2.0"
    "${SILL_SYSROOT}/usr/lib/x86_64-linux-gnu/glib-2.0/include"
    "${SILL_SYSROOT}/usr/include/cairo"
    "${SILL_SYSROOT}/usr/include/pango-1.0"
    "${SILL_SYSROOT}/usr/include/harfbuzz")
  target_link_libraries(sill_ui PUBLIC sill_core sill_platform
    PRIVATE "${SILL_SYSROOT_LIB}/libX11.so"
            "${SILL_SYSROOT_LIB}/libcairo.so"
            "${SILL_SYSROOT_LIB}/libpango-1.0.so"
            "${SILL_SYSROOT_LIB}/libpangocairo-1.0.so"
            "${SILL_SYSROOT_LIB}/libfontconfig.so"
            "${SILL_SYSROOT_LIB}/libgobject-2.0.so"
            "${SILL_SYSROOT_LIB}/libglib-2.0.so")

  add_executable(sill
    app/linux/browser.cpp
    app/linux/main.cpp)
  target_link_libraries(sill PRIVATE sill_ui sill_engine)
  sill_uses_engine(sill)
  add_custom_command(TARGET sill POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/resources/fonts/Nunito.ttf" "$<TARGET_FILE_DIR:sill>")
  return()
endif()

add_library(sill_engine STATIC
  engine/blocker.cpp
  engine/webview2/dev_tools.cpp
  engine/webview2/download_operation.cpp
  engine/downloads.cpp
  engine/engine.cpp
  engine/webview2/engine_store.cpp
  engine/webview2/environment.cpp
  engine/webview2/environment_options.cpp
  engine/extension_events.cpp
  engine/webview2/extension_view.cpp
  engine/extensions.cpp
  engine/webview2/new_window_request.cpp
  engine/webview2/page_notice.cpp
  engine/webview2/page_pickers.cpp
  engine/webview2/store_extensions.cpp
  engine/permissions.cpp
  engine/webview2/permissions.cpp
  engine/webview2/prompts.cpp
  engine/tab_host.cpp
  engine/webview2/tab_view.cpp)
target_link_libraries(sill_engine PUBLIC sill_core sill_platform PRIVATE sill_webview2 advapi32 gdi32 user32)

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
