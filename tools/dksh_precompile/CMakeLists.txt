# FH1-nx: dksh_precompile, the deko3d DKSH cache made on the PC (main.cpp). Needs the host uam (docs/building.md,
# section 3: out/host/uam/libuamlib.a) and libzstd.
#
#   cmake -S tools/dksh_precompile -B out/host/dksh_precompile -G Ninja -DCMAKE_BUILD_TYPE=Release
#   ninja -C out/host/dksh_precompile
cmake_minimum_required(VERSION 3.20)
project(dksh_precompile CXX)

set(FH1_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(FH1_UAM_HOST_LIBRARY "${FH1_ROOT}/out/host/uam/libuamlib.a" CACHE FILEPATH "uam built for the PC")
set(FH1_XXHASH_DIR "$ENV{HOME}/Port/sdk-fh1nx/thirdparty/xxHash" CACHE PATH "xxhash.h")

find_package(PkgConfig REQUIRED)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)

add_executable(dksh_precompile
    main.cpp
    "${FH1_ROOT}/src/renderer/fh1_dk_shaders.cpp"
    "${FH1_ROOT}/src/renderer/nfsmw_dk_cache_dksh.cpp")
target_compile_features(dksh_precompile PRIVATE cxx_std_20)
target_include_directories(dksh_precompile PRIVATE
    "${FH1_ROOT}/src/renderer" "${FH1_ROOT}/thirdparty/uam" "${FH1_XXHASH_DIR}")
target_link_libraries(dksh_precompile PRIVATE "${FH1_UAM_HOST_LIBRARY}" PkgConfig::ZSTD pthread)
