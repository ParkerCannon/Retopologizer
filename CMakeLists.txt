cmake_minimum_required(VERSION 3.20)
project(Retopologizer VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(MSVC)
    add_compile_options(/bigobj)
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
endif()

option(RETOPOLOGIZER_BUILD_CLI "Build the headless CLI" ON)
option(RETOPOLOGIZER_BUILD_APP "Build the Qt desktop app (requires Qt)" OFF)

# --------------------------------------------------------------------------- #
# Pinned AutoRemesher core (MIT). Fetched by scripts/fetch-deps.ps1.
# --------------------------------------------------------------------------- #
set(AR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/autoremesher")
if(NOT EXISTS "${AR_DIR}/src/AutoRemesher/autoremesher.cpp")
    message(FATAL_ERROR
        "AutoRemesher sources not found at ${AR_DIR}.\n"
        "Run: powershell -ExecutionPolicy Bypass -File scripts/fetch-deps.ps1")
endif()

# Bundled oneTBB, built statically in-tree.
set(TBB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(TBB_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(TBB_BUILD_TBBMALLOC OFF CACHE BOOL "" FORCE)
set(TBB_BUILD_TBBMALLOC_PROXY OFF CACHE BOOL "" FORCE)
set(TBB_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${AR_DIR}/thirdparty/tbb" "${CMAKE_BINARY_DIR}/tbb" EXCLUDE_FROM_ALL)

# Bundled oneTBB (2020) predates C++17: its `byte` collides with `std::byte` in
# the Windows SDK. Build TBB as C++14 and disable std::byte for its units.
if(TARGET tbb_static)
    set_target_properties(tbb_static PROPERTIES
        CXX_STANDARD 14
        CXX_STANDARD_REQUIRED ON)
    target_compile_definitions(tbb_static PRIVATE _HAS_STD_BYTE=0)
endif()

add_library(autoremesher_core STATIC
    "${AR_DIR}/src/AutoRemesher/autoremesher.cpp"
    "${AR_DIR}/src/AutoRemesher/isotropicremesher.cpp"
    "${AR_DIR}/src/AutoRemesher/parameterizer.cpp"
    "${AR_DIR}/src/AutoRemesher/surfacemesh.cpp"
    "${AR_DIR}/src/AutoRemesher/singularitysimplifier.cpp"
    "${AR_DIR}/src/AutoRemesher/constrainedleastsquares.cpp"
    "${AR_DIR}/src/AutoRemesher/mixedintegerleastsquares.cpp"
    "${AR_DIR}/src/AutoRemesher/framefield.cpp"
    "${AR_DIR}/src/AutoRemesher/quadparameterizer.cpp"
    "${AR_DIR}/src/AutoRemesher/quadextractor.cpp"
    "${AR_DIR}/src/AutoRemesher/positionkey.cpp"
    "${AR_DIR}/src/AutoRemesher/meshseparator.cpp"
    "${AR_DIR}/thirdparty/isotropicremesher/isotropicremesher.cpp"
    "${AR_DIR}/thirdparty/isotropicremesher/isotropichalfedgemesh.cpp"
    "${AR_DIR}/thirdparty/isotropicremesher/axisalignedboundingboxtree.cpp"
    "${AR_DIR}/thirdparty/meshoptimizer/src/simplifier.cpp"
    "${AR_DIR}/thirdparty/meshoptimizer/src/indexgenerator.cpp"
)

target_include_directories(autoremesher_core PUBLIC
    "${AR_DIR}/include"
    "${AR_DIR}/thirdparty/eigen"
    "${AR_DIR}/thirdparty/isotropicremesher"
    "${AR_DIR}/thirdparty/meshoptimizer/src"
    "${AR_DIR}/thirdparty/tbb/include"
)

# We link the static TBB explicitly; stop TBB headers from auto-emitting tbb.lib.
target_compile_definitions(autoremesher_core PUBLIC __TBB_NO_IMPLICIT_LINKAGE=1)

target_link_libraries(autoremesher_core PUBLIC tbb_static)

# --------------------------------------------------------------------------- #
# Retopologizer core: IO, engines, pipeline, evaluation (engine-agnostic).
# --------------------------------------------------------------------------- #
add_library(retopologizer_core STATIC
    core/src/io/obj_io.cpp
    core/src/eval/mesh_stats.cpp
    core/src/eval/fidelity.cpp
    core/src/engines/autoremesher_engine.cpp
    core/src/engines/external_command_engine.cpp
    core/src/pipeline/remesh_pipeline.cpp
    core/src/repair/mesh_repair.cpp
    core/src/update/version.cpp
)

target_include_directories(retopologizer_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
)

# The application version lives in one place (the project() call above) and is
# compiled into every target that links the core. The GUI shows it and the
# update checker compares release manifests against it.
target_compile_definitions(retopologizer_core PUBLIC
    RETOPOLOGIZER_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(retopologizer_core PUBLIC autoremesher_core)

# --------------------------------------------------------------------------- #
# CLI
# --------------------------------------------------------------------------- #
if(RETOPOLOGIZER_BUILD_CLI)
    add_executable(retopologizer cli/src/main.cpp)
    # The desktop app owns the user-facing "Retopologizer.exe" name. Because
    # Windows filesystems are case-insensitive, the CLI must use a distinct
    # file name or the two targets would overwrite each other.
    set_target_properties(retopologizer PROPERTIES OUTPUT_NAME "retopologizer-cli")
    target_link_libraries(retopologizer PRIVATE retopologizer_core)
endif()

# --------------------------------------------------------------------------- #
# Unit tests
# --------------------------------------------------------------------------- #
option(RETOPOLOGIZER_BUILD_TESTS "Build unit tests" ON)
if(RETOPOLOGIZER_BUILD_TESTS)
    enable_testing()
    add_executable(retopologizer_tests tests/mesh_stats_test.cpp)
    target_link_libraries(retopologizer_tests PRIVATE retopologizer_core)
    add_test(NAME mesh_stats COMMAND retopologizer_tests)

    add_executable(retopologizer_repair_tests tests/repair_test.cpp)
    target_link_libraries(retopologizer_repair_tests PRIVATE retopologizer_core)
    add_test(NAME mesh_repair COMMAND retopologizer_repair_tests)

    add_executable(retopologizer_version_tests tests/version_test.cpp)
    target_link_libraries(retopologizer_version_tests PRIVATE retopologizer_core)
    add_test(NAME version_compare COMMAND retopologizer_version_tests)

    add_executable(retopologizer_pipeline_tests tests/pipeline_test.cpp)
    target_link_libraries(retopologizer_pipeline_tests PRIVATE retopologizer_core)
    add_test(NAME pipeline_select COMMAND retopologizer_pipeline_tests)

    add_executable(retopologizer_fidelity_tests tests/fidelity_test.cpp)
    target_link_libraries(retopologizer_fidelity_tests PRIVATE retopologizer_core)
    add_test(NAME fidelity COMMAND retopologizer_fidelity_tests)
endif()

# --------------------------------------------------------------------------- #
# Desktop app (M4+, requires Qt)
# --------------------------------------------------------------------------- #
if(RETOPOLOGIZER_BUILD_APP)
    add_subdirectory(app)
endif()
