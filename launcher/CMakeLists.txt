# The launcher (AlterEchoLauncher.exe): first-time setup, settings, launch options, crash reports, updates.
# Builds alone (cmake -S launcher -B out/build/launcher -G Ninja) or from the root project with add_subdirectory.
cmake_minimum_required(VERSION 3.25)
project(AlterEchoLauncher LANGUAGES C CXX)

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LAUNCHER_VERSION "0.1.0" CACHE STRING "The port's version, compared with the release tags of the update repository")
set(LAUNCHER_UPDATE_REPO "glhj2814/Alter-Echo-PC-Port" CACHE STRING "owner/name written into a new launcher.toml, empty: updates are not set up")
option(LAUNCHER_TESTS "Build the launcher's tests" ${PROJECT_IS_TOP_LEVEL})

# the libraries the game's build already downloaded; from the root project its own targets are used
set(LAUNCHER_DEPS ${CMAKE_CURRENT_SOURCE_DIR}/../out/build/release/_deps CACHE PATH "Folder with imgui-src, sdl3-src, tomlplusplus-src and vulkan_headers-src")
foreach(dep imgui sdl3 tomlplusplus vulkan_headers)
    if(NOT ${dep}_SOURCE_DIR)
        set(${dep}_SOURCE_DIR ${LAUNCHER_DEPS}/${dep}-src)
    endif()
    if(NOT EXISTS ${${dep}_SOURCE_DIR})
        message(FATAL_ERROR "${${dep}_SOURCE_DIR} is missing: configure the game first (build.bat), it downloads the libraries")
    endif()
endforeach()
if(NOT TARGET SDL3::SDL3-static)
    foreach(off SHARED TEST_LIBRARY AUDIO VIDEO GPU RENDER CAMERA DIALOG TRAY SENSOR POWER INSTALL)
        set(SDL_${off} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    add_subdirectory(${sdl3_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/sdl3 EXCLUDE_FROM_ALL SYSTEM)
endif()

set(KERNEL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../sdk/runtime/kernel)

# everything but the window, so the tests run the same code
add_library(launcher_core STATIC
    src/core/util.cpp src/core/toml_edit.cpp src/core/settings.cpp src/core/game_source.cpp src/core/launch.cpp
    src/core/crash.cpp src/core/json.cpp src/core/http.cpp src/core/download.cpp src/core/updater.cpp
    src/core/components.cpp src/core/display.cpp src/core/renderers.cpp src/core/pc_check.cpp src/core/game_look.cpp src/core/game_icon.cpp src/core/hd_textures.cpp src/core/hd_audio.cpp src/core/hd_movies.cpp
    ${KERNEL_DIR}/../app/presets.cpp  # the graphics presets: the game picks the same
    ${KERNEL_DIR}/disc.cpp)  # the game's own disc image reader: what it accepts here, the game opens
target_include_directories(launcher_core PUBLIC src ${KERNEL_DIR}/..)
target_include_directories(launcher_core SYSTEM PUBLIC ${tomlplusplus_SOURCE_DIR}/include
    PRIVATE ${vulkan_headers_SOURCE_DIR}/include)  # it loads the driver when it asks it
target_compile_definitions(launcher_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    LAUNCHER_VERSION="${LAUNCHER_VERSION}" LAUNCHER_UPDATE_REPO="${LAUNCHER_UPDATE_REPO}")
target_link_libraries(launcher_core PUBLIC bcrypt winhttp shell32 ole32 uuid user32 advapi32 d3d11 dxgi dxguid windowscodecs mfuuid)

add_library(launcher_ui STATIC
    src/ui/app.cpp src/ui/pages.cpp src/ui/wizard.cpp src/ui/widgets.cpp src/ui/gamepad.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/common/button_art.cpp  # the port's own button pictures, as the game shows them
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
target_include_directories(launcher_ui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
target_include_directories(launcher_ui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(launcher_ui PUBLIC launcher_core SDL3::SDL3-static)

add_executable(AlterEchoLauncher WIN32 src/main.cpp res/launcher.manifest
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
target_compile_definitions(AlterEchoLauncher PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
target_link_libraries(AlterEchoLauncher PRIVATE launcher_ui d3d11 d3dcompiler dwmapi winmm)

if(LAUNCHER_TESTS)
    enable_testing()
    add_executable(stub_game tests/stub_game.cpp)
    target_compile_definitions(stub_game PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_executable(core_tests tests/core_tests.cpp)
    target_link_libraries(core_tests PRIVATE launcher_core ws2_32)
    add_executable(hd_run tests/hd_run.cpp)  # by hand: the HD textures from a real copy of the game
    target_link_libraries(hd_run PRIVATE launcher_core)
    add_executable(update_run tests/update_run.cpp)  # by hand: the updater with a real release
    target_link_libraries(update_run PRIVATE launcher_core)
    add_executable(setup_run tests/setup_run.cpp)  # by hand: the wizard's work with a real copy of the game
    target_link_libraries(setup_run PRIVATE launcher_core)
    add_executable(icon_run tests/icon_run.cpp)  # by hand: the desktop icon from a real copy of the game
    target_link_libraries(icon_run PRIVATE launcher_core)
    add_executable(hd_audio_tests tests/hd_audio_tests.cpp)
    target_compile_definitions(hd_audio_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(hd_audio_tests PRIVATE launcher_core)
    add_test(NAME hd_audio_tests COMMAND hd_audio_tests ${CMAKE_CURRENT_BINARY_DIR}/hd_audio_work)
    add_executable(hd_movies_tests tests/hd_movies_tests.cpp)
    target_link_libraries(hd_movies_tests PRIVATE launcher_core mfplat mfreadwrite)
    add_test(NAME hd_movies_tests COMMAND hd_movies_tests ${CMAKE_CURRENT_BINARY_DIR}/hd_movies_tests_work)
    add_executable(renderer_tests tests/renderer_tests.cpp)
    target_compile_definitions(renderer_tests PRIVATE _CRT_SECURE_NO_WARNINGS
        RENDERER_DOC="${CMAKE_CURRENT_SOURCE_DIR}/../docs/renderer_choice.md")
    target_link_libraries(renderer_tests PRIVATE launcher_core)
    add_test(NAME renderer_tests COMMAND renderer_tests ${CMAKE_CURRENT_BINARY_DIR}/renderer_tests_work)
    add_executable(ui_tests tests/ui_tests.cpp)
    target_link_libraries(ui_tests PRIVATE launcher_ui)
    foreach(t core_tests ui_tests)
        target_compile_definitions(${t} PRIVATE _CRT_SECURE_NO_WARNINGS STUB_GAME="$<TARGET_FILE:stub_game>"
            CRASH_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/../tools/push_crash_logs.ps1"
            REAL_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/../assets")
        add_dependencies(${t} stub_game)
        add_test(NAME ${t} COMMAND ${t} ${CMAKE_CURRENT_BINARY_DIR}/${t}_work)
    endforeach()
endif()
