# Game Title (original Xbox), statically recompiled

cmake_minimum_required(VERSION 3.25)
project(AlterEcho LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# the SDK: sdk/ here, two folders up inside the SDK's templates, a checkout beside this repository, else downloaded
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../..)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp)
else()
    include(FetchContent)
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git GIT_TAG main)
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()
include(${SDK}/cmake/XbeRecomp.cmake)

# Everything that builds without the game, for .github/workflows/build.yml: the port's own code and the SDK's compiled
# but not linked, since the game's code they call is made from the player's copy, and the launcher with its tests
option(PORT_CHECK "Compile the port's code without the game, build the launcher and its tests" OFF)
if(PORT_CHECK)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(CHECK ${CMAKE_BINARY_DIR}/port_check)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/scripts/image_symbols.py ${CHECK}
        COMMAND_ERROR_IS_FATAL ANY)
    file(GLOB CHECK_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
    list(FILTER CHECK_SOURCES EXCLUDE REGEX "/src/code/")  # includes what script_image made of the game's scripts
    add_library(port_check OBJECT ${XBE_RUNTIME_SOURCES} ${CHECK_SOURCES})
    add_dependencies(port_check xbe_renderer_build)
    target_include_directories(port_check PRIVATE src ${XBE_SDK_DIR}/runtime ${CHECK} ${XBE_RENDERER_BUILD})
    target_include_directories(port_check SYSTEM PRIVATE ${imgui_SOURCE_DIR})
    target_compile_options(port_check PRIVATE -fno-strict-aliasing)
    target_compile_definitions(port_check PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(port_check PRIVATE tomlplusplus::tomlplusplus)
    enable_testing()
    set(LAUNCHER_TESTS ON)
    add_subdirectory(launcher)
    add_executable(orbit_camera_test tests/orbit_camera_test.cpp)
    target_include_directories(orbit_camera_test PRIVATE src)
    add_test(NAME orbit_camera_test COMMAND orbit_camera_test)
    add_executable(motion_match_test tests/motion_match_test.cpp)
    target_include_directories(motion_match_test PRIVATE sdk/runtime)
    add_test(NAME motion_match_test COMMAND motion_match_test)
    add_executable(crash_logger_test tests/crash_logger_test.cpp src/common/crash_logger.cpp)
    target_include_directories(crash_logger_test PRIVATE sdk/runtime)
    target_link_libraries(crash_logger_test PRIVATE dbghelp)
    add_executable(log_test tests/log_test.cpp sdk/runtime/core/log.cpp)
    target_include_directories(log_test PRIVATE sdk/runtime)
    target_compile_definitions(log_test PRIVATE NDEBUG)
    add_test(NAME log_without_folders COMMAND log_test ${CMAKE_CURRENT_BINARY_DIR}/log_test_files)
    add_test(NAME crash_report_specs COMMAND crash_logger_test ${CMAKE_CURRENT_BINARY_DIR}/crash_test specs)
    return()
endif()

file(GLOB XBE_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER XBE_HOST_SOURCES EXCLUDE REGEX "/src/(game|code)/")

# partitions as xbe_symbols wrote them into config/game.toml
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS config/game.toml)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/game.toml)
    file(STRINGS config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
endif()
# no config yet: build.bat writes it with xbe_symbols, the change reconfigures
if(NOT GAME_PARTITIONS)
    set(GAME_PARTITIONS 8)
endif()

# the level scripts, relocated and appended to default.xbe before xbe_recomp translates it: here, and by the first
# start on a player's PC (config/game.toml [prepare])
add_executable(script_image tools/scripts/script_image.cpp ${XBE_SDK_DIR}/runtime/kernel/disc.cpp)
target_include_directories(script_image PRIVATE ${XBE_SDK_DIR}/runtime)
target_compile_definitions(script_image PRIVATE _CRT_SECURE_NO_WARNINGS)
set_target_properties(script_image PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
set(XBE_PREPARE_TOOL script_image)
file(GLOB XBE_PREPARE_INPUTS CONFIGURE_DEPENDS "assets/ODB Data/ODB MEDIA/clf/*" "assets/ODB Data/ODB MEDIA/orf/*")
# compiled into the code DLL, not the executable: the scripts' addresses
file(GLOB XBE_CODE_SOURCES CONFIGURE_DEPENDS src/code/*.cpp)

# target name = GAME_EXE in build.bat, xbe = GAME_XBE
add_xbe_image(AlterEcho default.xbe game.toml ${GAME_PARTITIONS} game)

# setup, settings and updates, beside the game
add_subdirectory(launcher)
set_target_properties(AlterEchoLauncher PROPERTIES RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:AlterEcho>)

# the opt-in crash log push the game starts (src/common/crash_logger.cpp)
add_custom_command(TARGET AlterEcho POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:AlterEcho>/tools
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/tools/push_crash_logs.ps1
            $<TARGET_FILE_DIR:AlterEcho>/tools)

# the executable rebuilds the DLL at launch when the DLL is older: ninja relinks it whenever its imports change, so
# after a build that only relinked the executable the DLL is current and only its time is behind
add_custom_target(code_time ALL
    COMMAND ${CMAKE_COMMAND} -E touch $<TARGET_FILE:AlterEcho_code>
    DEPENDS AlterEcho AlterEcho_code VERBATIM)
