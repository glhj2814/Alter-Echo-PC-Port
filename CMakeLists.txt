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
