# Retopologizer desktop app (Qt 6 Widgets + Concurrent).
#
# Configured by the top-level CMakeLists.txt with CMAKE_PREFIX_PATH pointing at
# a Qt 6 SDK (scripts/build.ps1 reads qt.json for this).

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Concurrent Network)

set(CMAKE_AUTOMOC ON)

add_executable(retopologizer_app WIN32
    src/app_main.cpp
    src/main_window.cpp
    src/mesh_view.cpp
    src/update_checker.cpp
)

target_link_libraries(retopologizer_app PRIVATE
    retopologizer_core
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::Network
)

# The core app target on Windows is a GUI subsystem binary, so a console is not
# attached. Keep a distinct name (retopologizer_app) so it never collides with
# the CLI (retopologizer).
set_target_properties(retopologizer_app PROPERTIES
    OUTPUT_NAME "Retopologizer"
)
