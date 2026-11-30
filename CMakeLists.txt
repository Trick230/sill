cmake_minimum_required(VERSION 4.0)
project(sill LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(WEBVIEW2 "${CMAKE_SOURCE_DIR}/deps/webview2-1.0.4370.26/build/native")

# x86-64-v2 is the Windows 11 24H2 baseline, so one binary runs on every PC.
add_compile_options(-O3 -flto -march=x86-64-v2 -mtune=generic -fno-rtti -fno-exceptions
                    -ffunction-sections -fdata-sections -Wall -Wextra)
add_link_options(-flto -fuse-ld=lld -static -municode -mwindows -Wl,--gc-sections -s)

add_executable(smoke tools/smoke/smoke.cpp)
target_compile_definitions(smoke PRIVATE UNICODE _UNICODE)
target_include_directories(smoke SYSTEM PRIVATE "${WEBVIEW2}/include")
target_link_libraries(smoke PRIVATE "${WEBVIEW2}/x64/WebView2Loader.dll.lib" ole32)
add_custom_command(TARGET smoke POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${WEBVIEW2}/x64/WebView2Loader.dll" "$<TARGET_FILE_DIR:smoke>")
