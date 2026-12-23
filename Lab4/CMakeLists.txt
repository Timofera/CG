    cmake_minimum_required(VERSION 3.20)
include(FetchContent)

project(vulkan-starter-app LANGUAGES C CXX)

add_executable(${PROJECT_NAME} source/main.cpp source/graphics_internal.cpp source/application.cpp)

set_target_properties(${PROJECT_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_include_directories(${PROJECT_NAME} PRIVATE third_party)

if(LINUX)
        target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
elseif(APPLE)
        target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
elseif(WIN32)
        if(MSVC)
                target_compile_options(${PROJECT_NAME} PRIVATE /W4 /wd4201)
                target_link_options(${PROJECT_NAME} PRIVATE /subsystem:windows /entry:mainCRTStartup)
        else()
                target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
                target_link_options(${PROJECT_NAME} PRIVATE
                        -mwindows
                        -static
                        -static-libgcc
                        -static-libstdc++)
        endif()
        target_compile_definitions(${PROJECT_NAME} PRIVATE -D_USE_MATH_DEFINES)
else()
        message(FATAL_ERROR "${CMAKE_SYSTEM_NAME} is not supported")
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES CXX_STANDARD_REQUIRED TRUE CXX_STANDARD 20)

# Локальные пути к зависимостям (скачаны вручную в C:/deps).
set(DEPS_DIR "C:/deps")

FetchContent_Declare(
        glfw
        SOURCE_DIR ${DEPS_DIR}/glfw
)

FetchContent_Declare(
        vk-bootstrap
        SOURCE_DIR ${DEPS_DIR}/vk-bootstrap
)

FetchContent_Declare(
        VulkanMemoryAllocator
        SOURCE_DIR ${DEPS_DIR}/VulkanMemoryAllocator
)

FetchContent_Declare(
        imgui
        SOURCE_DIR ${DEPS_DIR}/imgui
)

FetchContent_Declare(
        glm
        SOURCE_DIR ${DEPS_DIR}/glm
)

find_package(Vulkan REQUIRED)

set(GLFW_LIBRARY_TYPE STATIC)
set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_DOCS OFF)

FetchContent_MakeAvailable(
        glfw
        vk-bootstrap
        VulkanMemoryAllocator
        imgui
        glm
)

target_link_libraries(${PROJECT_NAME} PRIVATE
        glfw
        Vulkan::Vulkan
        vk-bootstrap::vk-bootstrap
        GPUOpen::VulkanMemoryAllocator
        glm::glm
)

target_include_directories(${PROJECT_NAME} PRIVATE ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_sources(${PROJECT_NAME} PRIVATE
        ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/imgui_demo.cpp
)

# Compile GLSL shaders to SPIR-V
find_program(
    GLSLC_EXECUTABLE
    NAMES glslc glslc.exe
    HINTS
        "$ENV{VULKAN_SDK}/Bin"
        "$ENV{VULKAN_SDK}/bin"
        "F:/VulkanSDK/1.4.321.1/Bin"
    REQUIRED
)

set(_SHADER_BINARIES)

macro(compile_shader SHADER_FILE)
    set(SHADER_SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SHADER_FILE}"
    )

    get_filename_component(SHADER_NAME "${SHADER_FILE}" NAME_WE)

    set(SHADER_BINARY_PATH
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SHADER_NAME}.spv"
    )

    add_custom_command(
        OUTPUT "${SHADER_BINARY_PATH}"
        COMMAND "${GLSLC_EXECUTABLE}"
                "${SHADER_SOURCE}"
                -o "${SHADER_BINARY_PATH}"
        DEPENDS "${SHADER_SOURCE}"
        COMMENT "Compiling shader ${SHADER_FILE}"
        VERBATIM
    )

    list(APPEND _SHADER_BINARIES "${SHADER_BINARY_PATH}")
endmacro()

compile_shader(vert.vert)
compile_shader(frag.frag)
compile_shader(shadow.vert)

add_custom_target(shaders DEPENDS ${_SHADER_BINARIES})
add_dependencies(${PROJECT_NAME} shaders)