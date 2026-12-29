cmake_minimum_required(VERSION 3.28)
project(Kex8VulkanSynchronization2 LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "Build this layer for Windows with MSVC.")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(_WIN32_WINNT=0x0603 WINVER=0x0603 NTDDI_VERSION=0x06030000)

include(FetchContent)

# Header and utility revisions follow the layer's scripts/known_good.json.
FetchContent_Declare(VulkanHeaders
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG ca4ece43971296ea761ab4d80425b2bdc142db71
    OVERRIDE_FIND_PACKAGE
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(VulkanUtilityLibraries
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Utility-Libraries.git
    GIT_TAG aefc25539c2546f67f1ec12c723d339e237e62a1
    OVERRIDE_FIND_PACKAGE
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(VulkanExtensionLayer
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-ExtensionLayer.git
    GIT_TAG e33542fd202affe37e9b90767ba2c79207caeb22
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(VulkanHeaders)

# Supply the actual version to find_package so upstream can generate api_version
# in the layer manifest. The default FetchContent redirect omits the version.
include(CMakePackageConfigHelpers)
get_directory_property(headers_version DIRECTORY "${vulkanheaders_SOURCE_DIR}" DEFINITION VULKAN_HEADERS_VERSION)
write_basic_package_version_file(
    "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/vulkanheaders-config-version.cmake"
    VERSION "${headers_version}"
    COMPATIBILITY AnyNewerVersion
    ARCH_INDEPENDENT
)
FetchContent_MakeAvailable(VulkanUtilityLibraries VulkanExtensionLayer)

set_target_properties(VkLayer_khronos_synchronization2 PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/layer/$<CONFIG>"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/layer/$<CONFIG>"
)
set(layer_licenses "$<TARGET_FILE_DIR:VkLayer_khronos_synchronization2>/licenses")
add_custom_target(Kex8VulkanSync2 ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${vulkanextensionlayer_SOURCE_DIR}/LICENSES" "${layer_licenses}/Vulkan-ExtensionLayer"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${vulkanheaders_SOURCE_DIR}/LICENSES" "${layer_licenses}/Vulkan-Headers"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${vulkanutilitylibraries_SOURCE_DIR}/LICENSES" "${layer_licenses}/Vulkan-Utility-Libraries"
    DEPENDS VkLayer_khronos_synchronization2
    VERBATIM
)

include(CTest)
if(BUILD_TESTING)
    add_executable(Kex8Sync2Smoke smoke.cpp)
    target_link_libraries(Kex8Sync2Smoke PRIVATE Vulkan::Headers)
    add_dependencies(Kex8Sync2Smoke VkLayer_khronos_synchronization2)
    add_test(NAME Kex8Sync2NativeProbe COMMAND Kex8Sync2Smoke --native)
    add_test(NAME Kex8Sync2Smoke COMMAND Kex8Sync2Smoke)
    add_test(NAME Kex8Sync2Environment COMMAND Kex8Sync2Smoke --environment)
    set_tests_properties(Kex8Sync2NativeProbe Kex8Sync2Smoke PROPERTIES
        ENVIRONMENT "VK_LAYER_PATH=$<TARGET_FILE_DIR:VkLayer_khronos_synchronization2>;VK_INSTANCE_LAYERS="
        TIMEOUT 30
    )
    set_tests_properties(Kex8Sync2Environment PROPERTIES
        ENVIRONMENT "VK_LAYER_PATH=$<TARGET_FILE_DIR:VkLayer_khronos_synchronization2>;VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_synchronization2"
        TIMEOUT 30
    )
endif()
