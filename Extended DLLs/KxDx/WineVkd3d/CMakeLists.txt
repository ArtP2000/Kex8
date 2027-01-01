cmake_minimum_required(VERSION 3.28)
project(Kex8WineVkd3d LANGUAGES C)

if(NOT WIN32 OR NOT CMAKE_C_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "Build the Wine VKD3D backend with MinGW-w64 GCC.")
endif()

include(FetchContent)
FetchContent_Declare(WineVkd3d
    URL https://dl.winehq.org/vkd3d/source/vkd3d-2.2.tar.xz
    URL_HASH SHA256=6f8cdbfc52e36eb74ab6aff42b1e958c3d9af912ab8f23d16d63711f2bab051b
    SOURCE_SUBDIR unused
)
FetchContent_Declare(VulkanHeaders
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG ca4ece43971296ea761ab4d80425b2bdc142db71
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(SpirvHeaders
    URL https://codeload.github.com/KhronosGroup/SPIRV-Headers/tar.gz/refs/tags/vulkan-sdk-1.4.335.0
    URL_HASH SHA256=1c47ca6342ebe86f57b46b8dbeb266fa655a1ca8e10d07e45370ff2d9c36312e
    SOURCE_SUBDIR unused
)
FetchContent_MakeAvailable(WineVkd3d VulkanHeaders SpirvHeaders)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vkd3d_version.h"
    CONTENT "#define VKD3D_VCS_ID \"\"\n")

find_package(BISON 3.8 REQUIRED)
find_package(FLEX 2.6 REQUIRED)
set(shader_dir "${winevkd3d_SOURCE_DIR}/libs/vkd3d-shader")
foreach(grammar hlsl preproc)
    BISON_TARGET(${grammar}_parser "${shader_dir}/${grammar}.y"
        "${CMAKE_CURRENT_BINARY_DIR}/${grammar}.tab.c")
    FLEX_TARGET(${grammar}_lexer "${shader_dir}/${grammar}.l"
        "${CMAKE_CURRENT_BINARY_DIR}/${grammar}.yy.c")
    ADD_FLEX_BISON_DEPENDENCY(${grammar}_lexer ${grammar}_parser)
endforeach()

set(common blob.c debug.c error.c memory.c string.c)
set(shader checksum.c d3d_asm.c d3dbc.c dxbc.c dxil.c fx.c glsl.c hlsl.c hlsl_codegen.c
    hlsl_constant_ops.c ir.c msl.c spirv.c tpf.c vkd3d_shader_main.c)
set(core cache.c command.c device.c resource.c state.c utils.c vkd3d_main.c)
list(TRANSFORM common PREPEND "${winevkd3d_SOURCE_DIR}/libs/vkd3d-common/")
list(TRANSFORM shader PREPEND "${shader_dir}/")
list(TRANSFORM core PREPEND "${winevkd3d_SOURCE_DIR}/libs/vkd3d/")

add_library(libvkd3d SHARED ${common} ${shader} ${core}
    ${BISON_hlsl_parser_OUTPUTS} ${FLEX_hlsl_lexer_OUTPUTS}
    ${BISON_preproc_parser_OUTPUTS} ${FLEX_preproc_lexer_OUTPUTS})
target_compile_features(libvkd3d PRIVATE c_std_11)
target_compile_definitions(libvkd3d PRIVATE
    _WIN32_WINNT=0x0603 WINVER=0x0603
    LIBVKD3D_SOURCE LIBVKD3D_SHADER_SOURCE)
set_source_files_properties(${shader} ${BISON_hlsl_parser_OUTPUTS} ${FLEX_hlsl_lexer_OUTPUTS}
    ${BISON_preproc_parser_OUTPUTS} ${FLEX_preproc_lexer_OUTPUTS}
    PROPERTIES COMPILE_DEFINITIONS VKD3D_DEBUG_ENV=VKD3D_SHADER_DEBUG)
set_source_files_properties("${winevkd3d_SOURCE_DIR}/libs/vkd3d-common/debug.c"
    PROPERTIES COMPILE_OPTIONS -U_WIN32_WINNT)
target_include_directories(libvkd3d PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" "${shader_dir}"
    "${winevkd3d_SOURCE_DIR}/include" "${winevkd3d_SOURCE_DIR}/include/private"
    "${spirvheaders_SOURCE_DIR}/include")
target_link_libraries(libvkd3d PRIVATE Vulkan::Headers uuid)
target_link_options(libvkd3d PRIVATE -static-libgcc LINKER:--kill-at)
set_target_properties(libvkd3d PROPERTIES PREFIX "")

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(runtime_directory x64)
else()
    set(runtime_directory x86)
endif()
install(TARGETS libvkd3d RUNTIME DESTINATION "${runtime_directory}")
install(FILES
    "${winevkd3d_SOURCE_DIR}/include/vkd3d.h"
    "${winevkd3d_SOURCE_DIR}/include/vkd3d_types.h"
    DESTINATION VKD3D/include)
install(FILES
    "${vulkanheaders_SOURCE_DIR}/include/vulkan/vk_platform.h"
    "${vulkanheaders_SOURCE_DIR}/include/vulkan/vulkan.h"
    "${vulkanheaders_SOURCE_DIR}/include/vulkan/vulkan_core.h"
    "${vulkanheaders_SOURCE_DIR}/include/vulkan/vulkan_win32.h"
    DESTINATION VKD3D/include/vulkan)
install(DIRECTORY "${vulkanheaders_SOURCE_DIR}/include/vk_video"
    DESTINATION VKD3D/include)
install(FILES
    "${winevkd3d_SOURCE_DIR}/AUTHORS"
    "${winevkd3d_SOURCE_DIR}/COPYING"
    "${winevkd3d_SOURCE_DIR}/LICENSE"
    DESTINATION VKD3D/licenses)
install(DIRECTORY "${vulkanheaders_SOURCE_DIR}/LICENSES/"
    DESTINATION VKD3D/licenses/Vulkan-Headers)
install(FILES "${spirvheaders_SOURCE_DIR}/LICENSE"
    DESTINATION VKD3D/licenses/SPIRV-Headers)
install(DIRECTORY "${spirvheaders_SOURCE_DIR}/LICENSES/"
    DESTINATION VKD3D/licenses/SPIRV-Headers)

include(CTest)
if(BUILD_TESTING)
    add_executable(Kex8WineVkd3dSmoke smoke.c)
    target_include_directories(Kex8WineVkd3dSmoke PRIVATE "${winevkd3d_SOURCE_DIR}/include")
    target_link_options(Kex8WineVkd3dSmoke PRIVATE -municode -static-libgcc)
    target_link_libraries(Kex8WineVkd3dSmoke PRIVATE dxguid uuid)
endif()
