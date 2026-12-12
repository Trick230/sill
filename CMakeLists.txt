cmake_minimum_required(VERSION 4.0)
project(sill VERSION 0.1.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()

option(SILL_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(WEBVIEW2_DIR "${CMAKE_SOURCE_DIR}/deps/webview2-1.0.4370.26/build/native")

add_library(sill_options INTERFACE)
if(WIN32)
  target_compile_definitions(sill_options INTERFACE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
else()
  # libc++ and libc++abi from the deps LLVM, linked statically; glibc stays dynamic.
  target_compile_options(sill_options INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++>)
  target_link_options(sill_options INTERFACE
    -stdlib=libc++ -static-libstdc++ -static-libgcc -l:libc++abi.a -l:libunwind.a -lpthread -ldl -lm -lrt)
endif()
# x86-64-v2 is the Windows 11 24H2 baseline, so one binary runs on every PC.
target_compile_options(sill_options INTERFACE $<$<COMPILE_LANGUAGE:CXX>:
  -march=x86-64-v2 -mtune=generic -fno-rtti -fno-exceptions
  -Wall -Wextra -Wconversion -Wshadow -Werror=return-type>)
if(SILL_SANITIZE)
  target_compile_options(sill_options INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-O1 -g -fsanitize=address,undefined>)
  target_link_options(sill_options INTERFACE -fuse-ld=lld -fsanitize=address,undefined)
else()
  target_compile_options(sill_options INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-O3 -flto -ffunction-sections -fdata-sections>)
  target_link_options(sill_options INTERFACE -flto -fuse-ld=lld -Wl,--gc-sections -s)
  if(WIN32)
    target_link_options(sill_options INTERFACE -static)
  endif()
endif()

if(WIN32)
  add_library(sill_webview2 INTERFACE)
  target_include_directories(sill_webview2 SYSTEM INTERFACE "${WEBVIEW2_DIR}/include")
  target_link_libraries(sill_webview2 INTERFACE
    "${WEBVIEW2_DIR}/x64/WebView2Loader.dll.lib" ole32 uuid)
endif()

add_subdirectory(src)
add_subdirectory(tests)
if(WIN32)
  add_subdirectory(tools/smoke)
endif()
