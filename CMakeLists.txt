cmake_minimum_required(VERSION 3.25)
project(ideOverlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: one portable .exe with no VC++ redistributable needed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(ideOverlay WIN32
    src/main.cpp
    src/app/App.cpp
    src/app/FakeSource.cpp
    src/overlay/Effects.cpp
    src/overlay/Layout.cpp
    src/overlay/OverlayWindow.cpp
    src/overlay/Renderer.cpp
    src/sensors/CpuSensor.cpp
    src/sensors/GpuSensor.cpp
    src/sensors/SensorThread.cpp
    src/sys/Monitors.cpp
    src/sys/Tray.cpp
    res/app.manifest
)

target_include_directories(ideOverlay PRIVATE src)

target_compile_definitions(ideOverlay PRIVATE
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00
)

# AVX2 lets the per-pixel effect loops vectorize (any CPU from the last decade has it).
target_compile_options(ideOverlay PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus /arch:AVX2)

target_link_libraries(ideOverlay PRIVATE
    d2d1 dwrite user32 gdi32 shell32 shcore ole32 pdh
)

target_link_options(ideOverlay PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)
