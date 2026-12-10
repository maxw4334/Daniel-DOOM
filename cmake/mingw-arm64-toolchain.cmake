# Cross-compile for Windows on ARM64 with llvm-mingw:
#   cmake -B build-winarm -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-arm64-toolchain.cmake ...
# LLVM_MINGW names the llvm-mingw folder (its bin holds aarch64-w64-mingw32-clang).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR ARM64)
if(NOT LLVM_MINGW)
    set(LLVM_MINGW $ENV{LLVM_MINGW})
endif()
set(CMAKE_C_COMPILER ${LLVM_MINGW}/bin/aarch64-w64-mingw32-clang)
set(CMAKE_CXX_COMPILER ${LLVM_MINGW}/bin/aarch64-w64-mingw32-clang++)
set(CMAKE_RC_COMPILER ${LLVM_MINGW}/bin/aarch64-w64-mingw32-windres)
set(CMAKE_AR ${LLVM_MINGW}/bin/llvm-ar CACHE FILEPATH "")
set(CMAKE_RANLIB ${LLVM_MINGW}/bin/llvm-ranlib CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH ${LLVM_MINGW}/aarch64-w64-mingw32 ${CMAKE_CURRENT_LIST_DIR}/../win-deps-arm64)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
