# Original Xbox static recompilation: xbe_recomp, the host runtime and add_xbe_image()
include_guard(GLOBAL)

get_filename_component(XBE_SDK_DIR ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
# build scripts find the SDK's xdk folder and THIRD_PARTY.txt through this
file(TO_NATIVE_PATH "${XBE_SDK_DIR}" XBE_SDK_DIR_NATIVE)
file(WRITE ${CMAKE_BINARY_DIR}/sdk_dir.txt "${XBE_SDK_DIR_NATIVE}\n")

include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git GIT_TAG v4.1.1 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
# SDL3 for controllers, static so it links into the exe
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
# guest threads read the pads, which SDL's debug-only main thread checks reject
set(SDL_ASSERTIONS release CACHE STRING "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.16 GIT_SHALLOW TRUE)
# the Vulkan renderer loads vulkan-1.dll at run time: the headers alone
FetchContent_Declare(vulkan_headers GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git GIT_TAG v1.4.304
    GIT_SHALLOW TRUE)
# DXC as Microsoft releases it: SPIR-V for Vulkan, which the Windows SDK's build leaves out
FetchContent_Declare(dxc
    URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/dxc_2025_07_14.zip
    URL_HASH SHA256=9ad895a6b039e3a8f8c22a1009f866800b840a74b50db9218d13319e215ea8a4
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(zydis tomlplusplus imgui SDL3 vulkan_headers dxc)
# the shader compiler the Vulkan renderer runs, dxcompiler.dll: the release's unless XBE_DXC_DIR says. Its dxil.dll only
# signs Direct3D 12 shaders, which nothing here makes with it
if(NOT XBE_DXC_DIR)
    set(XBE_DXC_DIR ${dxc_SOURCE_DIR}/bin/x64)
endif()

# AMD's FSR 3 and frame generation for the Direct3D 12 renderer (runtime/gpu/temporal.h), signed by AMD, MIT license
set(XBE_FFX_DLL ${CMAKE_BINARY_DIR}/fidelityfx/amd_fidelityfx_dx12.dll)
file(DOWNLOAD
    https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v1.1.4/PrebuiltSignedDLL/amd_fidelityfx_dx12.dll
    ${XBE_FFX_DLL} EXPECTED_HASH SHA256=12a5081257ec95b0b53ad51b4a87fb3c03f97fe0bbb59f9496968f8d50ef93a6)

# What the game needs to build its code on the player's PC (runtime/app/game_code.cpp), beside the executables: the
# recompiler, clang and lld from the toolchain building this, the game's configs, the XDK layouts they include and the
# headers the generated code includes
set(XBE_COMPILER_DIR ${CMAKE_BINARY_DIR}/compiler)
get_filename_component(XBE_LLVM_BIN ${CMAKE_CXX_COMPILER} DIRECTORY)
file(GLOB XBE_GAME_CONFIGS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/*.toml)
set(XBE_COMPILER_HEADERS ${XBE_SDK_DIR}/runtime/cpu/x86_ops.h ${XBE_SDK_DIR}/runtime/cpu/x86_context.h)
file(GLOB XBE_FREESTANDING_HEADERS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/cpu/freestanding/*)
file(GLOB XBE_LAYOUTS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/xdk/*/layout.toml)
set(XBE_COPY_LAYOUTS)
foreach(layout ${XBE_LAYOUTS})
    get_filename_component(build_dir ${layout} DIRECTORY)
    get_filename_component(build ${build_dir} NAME)
    list(APPEND XBE_COPY_LAYOUTS COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/xdk/${build}
         COMMAND ${CMAKE_COMMAND} -E copy_if_different ${layout} ${XBE_COMPILER_DIR}/xdk/${build})
endforeach()
add_custom_target(compiler_files ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/config ${XBE_COMPILER_DIR}/include/cpu
            ${XBE_COMPILER_DIR}/include/freestanding
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_LLVM_BIN}/clang.exe ${XBE_LLVM_BIN}/lld-link.exe
            ${XBE_SDK_DIR}/tools/LLVM-LICENSE.txt ${XBE_COMPILER_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_GAME_CONFIGS} ${XBE_COMPILER_DIR}/config
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_COMPILER_HEADERS} ${XBE_COMPILER_DIR}/include/cpu
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_FREESTANDING_HEADERS} ${XBE_COMPILER_DIR}/include/freestanding
    ${XBE_COPY_LAYOUTS}
    VERBATIM)

# x86 to C++ recompiler
file(GLOB XBE_RECOMP_SOURCES CONFIGURE_DEPENDS ${XBE_SDK_DIR}/tools/recomp/*.cpp)
add_executable(xbe_recomp ${XBE_RECOMP_SOURCES})
set_target_properties(xbe_recomp PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
target_include_directories(xbe_recomp PRIVATE ${XBE_SDK_DIR}/runtime ${XBE_SDK_DIR}/tools/recomp)
target_compile_definitions(xbe_recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_recomp PRIVATE Zydis tomlplusplus::tomlplusplus)

# XDK signature scanner that writes a new title's config
add_executable(xbe_symbols ${XBE_SDK_DIR}/tools/symbols/main.cpp)
target_include_directories(xbe_symbols PRIVATE ${XBE_SDK_DIR}/runtime)
target_compile_definitions(xbe_symbols PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_symbols PRIVATE Zydis tomlplusplus::tomlplusplus)

set(XBE_IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp)

file(GLOB XBE_RUNTIME_SOURCES CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/*/*.cpp)
list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX "/gpu/(d3d11|d3d12|vulkan|vulkan_api|spirv|raytracing|motion|temporal|renderer_module)\\.cpp$")

# The renderers, a DLL each that the executable loads when it is installed (runtime/gpu/renderer_module.h). They take the
# runtime's functions from the executable, so its export list is made from what their objects lack. One source hash of the
# headers they share, compiled into both, keeps a DLL of another build out.
set(XBE_RENDERERS d3d11 d3d12 vulkan)
set(XBE_RENDERER_d3d11 ${XBE_SDK_DIR}/runtime/gpu/d3d11.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
set(XBE_RENDERER_d3d12 ${XBE_SDK_DIR}/runtime/gpu/d3d12.cpp ${XBE_SDK_DIR}/runtime/gpu/raytracing.cpp
    ${XBE_SDK_DIR}/runtime/gpu/motion.cpp ${XBE_SDK_DIR}/runtime/gpu/temporal.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp)
set(XBE_RENDERER_vulkan ${XBE_SDK_DIR}/runtime/gpu/vulkan.cpp ${XBE_SDK_DIR}/runtime/gpu/vulkan_api.cpp
    ${XBE_SDK_DIR}/runtime/gpu/spirv.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
set(XBE_RENDERER_LIBS_d3d11 d3d11 dxgi dxguid d3dcompiler user32)
set(XBE_RENDERER_LIBS_d3d12 d3d12 dxgi dxguid d3dcompiler user32)
set(XBE_RENDERER_LIBS_vulkan dxgi dxguid d3dcompiler user32)
set(XBE_RENDERER_CREATE_d3d11 CreateD3D11Backend)
set(XBE_RENDERER_CREATE_d3d12 CreateBackend)
set(XBE_RENDERER_CREATE_vulkan CreateVulkanBackend)
set(XBE_RENDERER_SUPPORTED_d3d11 D3D11Supported)
set(XBE_RENDERER_SUPPORTED_d3d12 D3D12Supported)
set(XBE_RENDERER_SUPPORTED_vulkan VulkanSupported)
# whether the files beside its DLL are there
set(XBE_RENDERER_COMPLETE_vulkan SpirvReady)
file(GLOB XBE_SHARED_HEADERS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/app/*.h ${XBE_SDK_DIR}/runtime/core/*.h
     ${XBE_SDK_DIR}/runtime/gpu/*.h ${XBE_SDK_DIR}/runtime/kernel/*.h)
set(XBE_RENDERER_BUILD ${CMAKE_BINARY_DIR}/renderer_build)
add_custom_command(OUTPUT ${XBE_RENDERER_BUILD}/renderer_build.h
    COMMAND ${CMAKE_COMMAND} "-DFILES=${XBE_SHARED_HEADERS}" -DOUT=${XBE_RENDERER_BUILD}/renderer_build.h
            -P ${XBE_SDK_DIR}/cmake/renderer_build.cmake
    DEPENDS ${XBE_SHARED_HEADERS} ${XBE_SDK_DIR}/cmake/renderer_build.cmake VERBATIM)
add_custom_target(xbe_renderer_build DEPENDS ${XBE_RENDERER_BUILD}/renderer_build.h)
set(XBE_RENDERER_OBJECTS)
foreach(renderer ${XBE_RENDERERS})
    add_library(xbe_renderer_${renderer} OBJECT ${XBE_RENDERER_${renderer}} ${XBE_SDK_DIR}/runtime/gpu/renderer_module.cpp)
    add_dependencies(xbe_renderer_${renderer} xbe_renderer_build)
    target_include_directories(xbe_renderer_${renderer} PRIVATE ${XBE_SDK_DIR}/runtime ${XBE_RENDERER_BUILD})
    target_include_directories(xbe_renderer_${renderer} SYSTEM PRIVATE ${imgui_SOURCE_DIR})
    target_link_libraries(xbe_renderer_${renderer} PRIVATE Vulkan::Headers)
    target_compile_options(xbe_renderer_${renderer} PRIVATE -fno-strict-aliasing)
    target_compile_definitions(xbe_renderer_${renderer} PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS
        IMGUI_IMPL_VULKAN_NO_PROTOTYPES XBE_RENDERER_MODULE XBE_RENDERER_CREATE=${XBE_RENDERER_CREATE_${renderer}}
        XBE_RENDERER_SUPPORTED=${XBE_RENDERER_SUPPORTED_${renderer}})
    if(DEFINED XBE_RENDERER_COMPLETE_${renderer})
        target_compile_definitions(xbe_renderer_${renderer} PRIVATE XBE_RENDERER_COMPLETE=${XBE_RENDERER_COMPLETE_${renderer}})
    endif()
    list(APPEND XBE_RENDERER_OBJECTS $<TARGET_OBJECTS:xbe_renderer_${renderer}>)
endforeach()
set(XBE_RENDERER_EXPORTS ${XBE_RENDERER_BUILD}/renderer_exports.def)
add_custom_command(OUTPUT ${XBE_RENDERER_EXPORTS}
    COMMAND ${CMAKE_COMMAND} -DNM=${XBE_LLVM_BIN}/llvm-nm.exe "-DOBJECTS=${XBE_RENDERER_OBJECTS}"
            -DOUT=${XBE_RENDERER_EXPORTS} -P ${XBE_SDK_DIR}/cmake/renderer_exports.cmake
    DEPENDS ${XBE_RENDERER_OBJECTS} ${XBE_SDK_DIR}/cmake/renderer_exports.cmake VERBATIM)
add_custom_target(xbe_renderer_exports DEPENDS ${XBE_RENDERER_EXPORTS})

# renderer_store/<name> as a release carries them, renderers/<name> as they are installed: here all of them
function(add_renderers target)
    set(all)
    foreach(renderer ${XBE_RENDERERS})
        set(dll ${target}_${renderer})
        set(store ${CMAKE_BINARY_DIR}/renderer_store/${renderer})
        set(installed ${CMAKE_BINARY_DIR}/renderers/${renderer})
        add_library(${dll} SHARED $<TARGET_OBJECTS:xbe_renderer_${renderer}>)
        set_target_properties(${dll} PROPERTIES PREFIX "" LINKER_LANGUAGE CXX RUNTIME_OUTPUT_DIRECTORY ${store}
            ARCHIVE_OUTPUT_DIRECTORY ${XBE_RENDERER_BUILD} PDB_OUTPUT_DIRECTORY ${XBE_RENDERER_BUILD})
        target_link_libraries(${dll} PRIVATE ${target} ${XBE_RENDERER_LIBS_${renderer}})
        target_link_options(${dll} PRIVATE -fuse-ld=lld -g)
        set(files $<TARGET_FILE:${dll}>)
        set(library_vulkan ${XBE_DXC_DIR}/dxcompiler.dll)
        set(library_d3d12 ${XBE_FFX_DLL})
        if(DEFINED library_${renderer})
            list(APPEND files ${library_${renderer}})
            add_custom_command(TARGET ${dll} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${library_${renderer}} ${store})
        endif()
        add_custom_command(TARGET ${dll} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory ${installed}
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${files} ${installed}
            VERBATIM)
        list(APPEND all ${dll})
    endforeach()
    # the executable alone does not run without them
    add_custom_target(${target}_renderers)
    add_dependencies(${target}_renderers ${all})
endfunction()

# SDL's headers go to the input code alone (it is linked LINK_ONLY)
set_source_files_properties(${XBE_SDK_DIR}/runtime/core/input.cpp PROPERTIES INCLUDE_DIRECTORIES "${sdl3_SOURCE_DIR}/include")
# a library for what only some games use, the rest never link it
list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX "/app/(panel|focus_pause)\\.cpp$")
add_library(xbe_optional STATIC ${XBE_SDK_DIR}/runtime/app/panel.cpp ${XBE_SDK_DIR}/runtime/app/focus_pause.cpp)
target_include_directories(xbe_optional PRIVATE ${XBE_SDK_DIR}/runtime)
target_include_directories(xbe_optional SYSTEM PRIVATE ${imgui_SOURCE_DIR})
target_compile_options(xbe_optional PRIVATE -fno-strict-aliasing)
target_compile_definitions(xbe_optional PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)

# The folder a config's [xbe] path keeps the game in: assets, or another when one repository holds two games.
function(xbe_assets_dir out config)
    set(dir assets)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/${config})
        file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/config/${config} line REGEX "^path *=" LIMIT_COUNT 1)
        if(line MATCHES "\"([^/\"]+)/")
            set(dir ${CMAKE_MATCH_1})
        endif()
    endif()
    set(${out} ${CMAKE_CURRENT_SOURCE_DIR}/${dir} PARENT_SCOPE)
endfunction()

# One executable per recompiled image: the SDK runtime, XBE_HOST_SOURCES shared by every image of the game, and
# src/<game_dir> hooks only this image has. The image's code goes to <target>.dll beside it, which the executable delay
# loads: built here from config/<config> (partitions as that config sets them, library = "<target>.dll"), while a
# release leaves it out and the executable builds it from the player's xbe (runtime/app/game_code.cpp, which compiles
# with the same flags). Expects <xbe> in the folder of the config's [xbe] path and its out = "generated/<game_dir>".
# At run time the game may be a disc image instead.
# A game with more code than its xbe holds sets, before this call:
#   XBE_PREPARE_TOOL    a target built into XBE_COMPILER_DIR, run as <tool> <game folder or .iso> <out folder>: writes
#                       <xbe>, the image to translate, and <xbe>.entries.toml, its further entry points. The config's
#                       [prepare] names it for the executable's own build.
#   XBE_PREPARE_INPUTS  the game files it reads besides the xbe
#   XBE_CODE_SOURCES    the game's own sources for the DLL, which may include what the tool wrote
function(add_xbe_image target xbe config partitions game_dir)
    set(GEN ${CMAKE_CURRENT_SOURCE_DIR}/generated/${game_dir})
    xbe_assets_dir(assets ${config})
    set(GEN_SOURCES ${GEN}/x86_func_mapping.cpp)
    math(EXPR last "${partitions} - 1")
    foreach(i RANGE ${last})
        list(APPEND GEN_SOURCES ${GEN}/x86_recomp.${i}.cpp)
    endforeach()
    file(GLOB configs CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/*.toml ${XBE_SDK_DIR}/xdk/*/*.toml)
    set(image)
    set(image_ready)
    if(XBE_PREPARE_TOOL)
        set(image ${GEN}/${xbe} --include ${GEN}/${xbe}.entries.toml)
        set(image_ready ${GEN}/prepare.stamp)
        add_custom_command(
            OUTPUT ${image_ready}
            COMMAND ${XBE_PREPARE_TOOL} ${assets} ${GEN}
            COMMAND ${CMAKE_COMMAND} -E touch ${image_ready}
            DEPENDS ${XBE_PREPARE_TOOL} ${assets}/${xbe} ${XBE_PREPARE_INPUTS}
            COMMENT "Preparing ${xbe}"
            VERBATIM)
    endif()
    add_custom_command(
        OUTPUT ${GEN}/codegen.stamp
        BYPRODUCTS ${GEN_SOURCES} ${GEN}/x86_recomp_shared.h ${GEN}/image_symbols.h ${GEN}/hook_exports.h
                   ${GEN}/exports.def ${GEN}/imports.def ${GEN}/code.lib
        COMMAND xbe_recomp config/${config} --xdk ${XBE_SDK_DIR}/xdk ${image}
        COMMAND ${XBE_LLVM_BIN}/lld-link.exe /lib /machine:x64 /def:${GEN}/imports.def /out:${GEN}/code.lib
        COMMAND ${CMAKE_COMMAND} -E touch ${GEN}/codegen.stamp
        DEPENDS xbe_recomp ${configs} ${assets}/${xbe} ${image_ready}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Recompiling ${xbe}"
        VERBATIM)
    add_custom_target(recompile_${target} DEPENDS ${GEN}/codegen.stamp)
    file(GLOB GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/${game_dir}/*.cpp)
    # the xbe's SHA-1: the executable checks the game it finds is the release it was made from
    set(xbe_file ${assets}/${xbe})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${xbe_file})
    file(SHA1 ${xbe_file} xbe_sha1)
    set(XBE_HASH ${CMAKE_CURRENT_BINARY_DIR}/${target}_xbe.cpp)
    file(CONFIGURE OUTPUT ${XBE_HASH} CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
    add_executable(${target} WIN32 ${XBE_RUNTIME_SOURCES} ${XBE_HOST_SOURCES} ${GAME_SOURCES} ${XBE_IMGUI_SOURCES} ${XBE_HASH})
    add_dependencies(${target} recompile_${target} compiler_files xbe_renderer_build xbe_renderer_exports)
    # the import library of what the executable exports to its DLL goes to the compiler folder
    set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON ARCHIVE_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${XBE_SDK_DIR}/runtime ${GEN}
        ${XBE_RENDERER_BUILD})
    target_include_directories(${target} SYSTEM PRIVATE ${imgui_SOURCE_DIR})
    target_compile_options(${target} PRIVATE -fno-strict-aliasing)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(${target} PRIVATE xbe_optional tomlplusplus::tomlplusplus $<LINK_ONLY:SDL3::SDL3-static> d3d11 dxgi dxguid d3dcompiler xaudio2 ole32 windowscodecs dbghelp winmm dwmapi ws2_32)
    target_link_libraries(${target} PRIVATE ${GEN}/code.lib delayimp)
    target_link_options(${target} PRIVATE -fuse-ld=lld -g -Wl,/delayload:${target}.dll -Wl,/def:${XBE_RENDERER_EXPORTS})
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${XBE_RENDERER_EXPORTS})
    add_renderers(${target})

    # without a C runtime: the executable passes on what the code calls
    add_library(${target}_code SHARED ${GEN_SOURCES} ${XBE_CODE_SOURCES})
    set_target_properties(${target}_code PROPERTIES OUTPUT_NAME ${target} CXX_EXTENSIONS OFF)
    set_source_files_properties(${GEN_SOURCES} PROPERTIES GENERATED TRUE)
    add_dependencies(${target}_code recompile_${target})
    target_include_directories(${target}_code PRIVATE ${XBE_SDK_DIR}/runtime ${GEN})
    target_include_directories(${target}_code SYSTEM PRIVATE ${XBE_SDK_DIR}/runtime/cpu/freestanding)
    target_compile_definitions(${target}_code PRIVATE X86_GAME_CODE)
    target_compile_options(${target}_code PRIVATE -fms-compatibility-version=19.40 -O2 -fno-strict-aliasing -nostdinc
        -nostdinc++ -w)
    target_link_libraries(${target}_code PRIVATE ${target})
    target_link_options(${target}_code PRIVATE -fuse-ld=lld -Wl,/noentry,/nodefaultlib,/opt:noicf
        -Wl,/def:${GEN}/exports.def)
    # a stamp from an earlier build on the executable's first start would outrank this DLL
    add_custom_command(TARGET ${target}_code POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:${target}_code>/${target}_built.txt)
    if(XBE_CODE_SOURCES)
        add_custom_command(TARGET ${target}_code POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf ${XBE_COMPILER_DIR}/code
            COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/code
            COMMAND ${CMAKE_COMMAND} -E copy ${XBE_CODE_SOURCES} ${XBE_COMPILER_DIR}/code)
    endif()
endfunction()
