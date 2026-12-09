cmake_minimum_required(VERSION 3.25)
project(ideOverlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: one portable .exe with no VC++ redistributable needed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Intel PresentMon's PresentData (MIT), vendored unmodified at v2.6.1, plus a few of its
# CommonUtilities. Its logging/exception framework is replaced by small shims; see
# third_party/presentmon/README.md.
set(PM third_party/presentmon)
add_library(presentdata STATIC
    ${PM}/PresentData/Debug.cpp
    ${PM}/PresentData/GpuTrace.cpp
    ${PM}/PresentData/InterPresentActivity.cpp
    ${PM}/PresentData/NvidiaTraceConsumer.cpp
    ${PM}/PresentData/PresentMonTraceConsumer.cpp
    ${PM}/PresentData/PresentMonTraceSession.cpp
    ${PM}/PresentData/TraceConsumer.cpp
    ${PM}/PresentData/TraceLogging.cpp
    ${PM}/IntelPresentMon/CommonUtilities/Hash.cpp
    ${PM}/IntelPresentMon/CommonUtilities/Qpc.cpp
)
target_include_directories(presentdata PUBLIC ${PM})
target_compile_definitions(presentdata PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_compile_options(presentdata PRIVATE /W1 /utf-8 /Zc:__cplusplus /arch:AVX2)
target_link_libraries(presentdata PUBLIC advapi32 tdh)

# Dear ImGui (MIT), vendored unmodified at v1.93.1, for the settings window only.
# See third_party/imgui/README.md.
set(IG third_party/imgui)
add_library(imgui STATIC
    ${IG}/imgui.cpp
    ${IG}/imgui_draw.cpp
    ${IG}/imgui_tables.cpp
    ${IG}/imgui_widgets.cpp
    ${IG}/backends/imgui_impl_win32.cpp
    ${IG}/backends/imgui_impl_dx11.cpp
)
target_include_directories(imgui PUBLIC ${IG})
# No demo or debug windows, no gamepad, no IME (nothing to type into), no shell calls.
target_compile_definitions(imgui PUBLIC
    IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS IMGUI_DISABLE_OBSOLETE_FUNCTIONS
    IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
    IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
target_compile_definitions(imgui PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(imgui PRIVATE /W1 /utf-8)
target_link_libraries(imgui PUBLIC d3d11 dxgi d3dcompiler dwmapi)

add_executable(ideOverlay WIN32
    src/main.cpp
    src/app/App.cpp
    src/frames/FrameHistory.cpp
    src/frames/FrameTracker.cpp
    src/frames/Session.cpp
    src/overlay/Effects.cpp
    src/overlay/Layout.cpp
    src/overlay/OverlayWindow.cpp
    src/overlay/Renderer.cpp
    src/sensors/CpuSensor.cpp
    src/sensors/CpuTemp.cpp
    src/sensors/GpuSensor.cpp
    src/sensors/SensorThread.cpp
    src/settings/Hotkey.cpp
    src/settings/SettingsFile.cpp
    src/settings/SettingsDrawer.cpp
    src/sys/Autostart.cpp
    src/sys/Elevation.cpp
    src/sys/GetPawnIo.cpp
    src/sys/PickExe.cpp
    src/sys/Monitors.cpp
    src/sys/Tray.cpp
    src/sys/Update.cpp
    src/ui/ImGuiWindow.cpp
    src/ui/SummaryWindow.cpp
    src/ui/Widgets.cpp
    res/app.manifest
    res/app.rc  # PawnIO's AMD module (third_party/pawnio-modules)
)

target_include_directories(ideOverlay PRIVATE src)
target_link_libraries(ideOverlay PRIVATE presentdata imgui)

target_compile_definitions(ideOverlay PRIVATE
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00
)

# AVX2 lets the per-pixel effect loops vectorize (any CPU from the last decade has it).
target_compile_options(ideOverlay PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus /arch:AVX2)

target_link_libraries(ideOverlay PRIVATE
    d2d1 dwrite user32 gdi32 shell32 shcore ole32 oleaut32 pdh taskschd winhttp bcrypt
)

target_link_options(ideOverlay PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)

# The settings window's graphics DLLs load only when it first opens, not at startup, and
# the download helper's (WinHTTP, CNG hashing) only in that helper.
target_link_libraries(ideOverlay PRIVATE delayimp)
target_link_options(ideOverlay PRIVATE
    /DELAYLOAD:d3d11.dll /DELAYLOAD:dxgi.dll /DELAYLOAD:d3dcompiler_47.dll /DELAYLOAD:dwmapi.dll
    /DELAYLOAD:winhttp.dll /DELAYLOAD:bcrypt.dll
    /DELAY:UNLOAD)
