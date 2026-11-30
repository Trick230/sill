add_executable(smoke EXCLUDE_FROM_ALL smoke.cpp)
target_link_libraries(smoke PRIVATE sill_options sill_webview2)
target_link_options(smoke PRIVATE -municode -mwindows)
set_target_properties(smoke PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/smoke")
add_custom_command(TARGET smoke POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${WEBVIEW2_DIR}/x64/WebView2Loader.dll" "$<TARGET_FILE_DIR:smoke>")
