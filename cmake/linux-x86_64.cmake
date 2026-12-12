# Cross-compiles core and its unit tests for x86-64 Linux from Windows, with the
# clang in deps/, the Chromium Debian 11 sysroot (glibc 2.31) and LLVM's libc++.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(_deps "${CMAKE_CURRENT_LIST_DIR}/../deps")
cmake_path(NORMAL_PATH _deps)
set(_sysroot "${_deps}/sysroot-linux-x86_64-bullseye")
set(_cxx "${_deps}/libcxx-linux-x86_64-23.1.6")

set(CMAKE_SYSROOT "${_sysroot}")
set(CMAKE_CXX_COMPILER_TARGET x86_64-linux-gnu)
set(CMAKE_C_COMPILER_TARGET x86_64-linux-gnu)
set(CMAKE_AR "${_deps}/llvm-20261117/bin/llvm-ar.exe")
set(CMAKE_RANLIB "${_deps}/llvm-20261117/bin/llvm-ranlib.exe")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# libc++ headers come from deps/, never from the sysroot's GCC 10 libstdc++.
set(CMAKE_CXX_FLAGS_INIT
  "-Wno-unused-command-line-argument -nostdinc++ -isystem ${_cxx}/include/x86_64-unknown-linux-gnu/c++/v1 -isystem ${_cxx}/include/c++/v1")
set(CMAKE_EXE_LINKER_FLAGS_INIT
  "-Wno-unused-command-line-argument -fuse-ld=lld -rtlib=libgcc -unwindlib=none -nostdlib++ -L${_cxx}/lib/x86_64-unknown-linux-gnu")
# libc++, libc++abi and libunwind are static; glibc stays dynamic.
set(CMAKE_CXX_STANDARD_LIBRARIES "-l:libc++.a -l:libc++abi.a -l:libunwind.a -lpthread -ldl -lm -lrt" CACHE STRING "")
