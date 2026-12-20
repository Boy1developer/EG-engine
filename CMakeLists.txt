cmake_minimum_required(VERSION 3.24)

project(EGEngine VERSION 0.1.1 LANGUAGES CXX)
enable_language(C)

if(NOT WIN32)
    message(STATUS "EG Engine: the Diligent editor executable is Windows-only; building the portable engine, editor panels and tests.")
endif()

include(CTest)

# Short commit stamped into the editor title so downloaded artifacts are
# identifiable at a glance.
execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE EG_ENGINE_BUILD_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT EG_ENGINE_BUILD_COMMIT)
    set(EG_ENGINE_BUILD_COMMIT "unknown")
else()
    execute_process(
        COMMAND git status --porcelain
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE EG_ENGINE_GIT_STATUS
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(EG_ENGINE_GIT_STATUS)
        string(APPEND EG_ENGINE_BUILD_COMMIT "-dirty")
    endif()
endif()

set(EG_ENGINE_AR "" CACHE FILEPATH "Optional archiver executable, such as Zig's ar wrapper")
set(EG_ENGINE_RANLIB "" CACHE FILEPATH "Optional archive indexer, such as Zig's ranlib wrapper")
if(EG_ENGINE_AR)
    set(CMAKE_AR "${EG_ENGINE_AR}")
endif()
if(EG_ENGINE_RANLIB)
    set(CMAKE_RANLIB "${EG_ENGINE_RANLIB}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

function(eg_engine_enable_strict_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

if(WIN32 AND MSVC)
    configure_file(resources/EGEngineIcon.rc.in
                   "${CMAKE_CURRENT_BINARY_DIR}/EGEngineIcon.rc" @ONLY)
    function(eg_engine_set_app_icon target_name)
        if(NOT TARGET ${target_name})
            message(FATAL_ERROR "eg_engine_set_app_icon: target '${target_name}' does not exist")
        endif()
        target_sources(${target_name} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/EGEngineIcon.rc")
    endfunction()
endif()

add_library(eg_engine_core
    src/engine/Scene.cpp
    src/engine/Light.cpp
    src/engine/SceneSerializer.cpp
    src/engine/ImageData.cpp
    src/engine/ModelImporter.cpp
    src/engine/ProjectPaths.cpp
    src/engine/Project.cpp
    src/engine/ProjectSerializer.cpp
    src/engine/ProjectCopy.cpp
    src/engine/EventSheet.cpp
    src/engine/EventCatalog.cpp
    src/engine/EventAnalysis.cpp
    src/engine/CollisionMath.cpp
    src/engine/CollisionMesh.cpp
    src/engine/Expression.cpp
    src/engine/ObjectMetrics.cpp
    src/engine/RayMath.cpp
    src/engine/CursorLockPolicy.cpp
    src/engine/MaterialProperties.cpp
    src/engine/MaterialKey.cpp
    src/engine/MaterialBindingCache.cpp
    src/engine/KeyCode.cpp
    src/engine/EventRuntime.cpp
)
target_include_directories(eg_engine_core PUBLIC include)
eg_engine_enable_strict_warnings(eg_engine_core)

add_library(eg_renderer_interface INTERFACE)
target_include_directories(eg_renderer_interface INTERFACE include)
target_link_libraries(eg_renderer_interface INTERFACE eg_engine_core)

if(BUILD_TESTING)
    add_executable(eg_engine_smoke_tests
        tests/SceneSmokeTests.cpp
        src/editor/EditorCamera.cpp
        src/editor/EditorHistory.cpp
        src/editor/EventInputMap.cpp
        src/editor/SceneViewportRenderer.cpp
    )
    target_link_libraries(eg_engine_smoke_tests PRIVATE eg_engine_core eg_renderer_interface)
    target_include_directories(eg_engine_smoke_tests PRIVATE include)
    file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets" EG_ENGINE_TEST_ASSET_DIR)
    file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/tests" EG_ENGINE_TEST_DATA_DIR)
    target_compile_definitions(eg_engine_smoke_tests PRIVATE
        EG_ENGINE_TEST_ASSET_DIR="${EG_ENGINE_TEST_ASSET_DIR}"
        EG_ENGINE_TEST_DATA_DIR="${EG_ENGINE_TEST_DATA_DIR}")
    eg_engine_enable_strict_warnings(eg_engine_smoke_tests)
    add_test(NAME eg_engine_smoke_tests COMMAND eg_engine_smoke_tests)

    add_executable(eg_engine_event_tests
        tests/EventSheetTests.cpp
        src/editor/EditorHistory.cpp
    )
    target_link_libraries(eg_engine_event_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_event_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_event_tests)
    add_test(NAME eg_engine_event_tests COMMAND eg_engine_event_tests)

    add_executable(eg_engine_angle_tests
        tests/AngleMathTests.cpp
    )
    target_link_libraries(eg_engine_angle_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_angle_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_angle_tests)
    add_test(NAME eg_engine_angle_tests COMMAND eg_engine_angle_tests)

    add_executable(eg_engine_math_safety_tests
        tests/MathSafetyTests.cpp
    )
    target_link_libraries(eg_engine_math_safety_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_math_safety_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_math_safety_tests)
    add_test(NAME eg_engine_math_safety_tests COMMAND eg_engine_math_safety_tests)

    add_executable(eg_engine_collision_tests
        tests/CollisionTests.cpp
    )
    target_link_libraries(eg_engine_collision_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_collision_tests PRIVATE include)
    target_compile_definitions(eg_engine_collision_tests PRIVATE
        EG_ENGINE_TEST_DATA_DIR="${EG_ENGINE_TEST_DATA_DIR}")
    eg_engine_enable_strict_warnings(eg_engine_collision_tests)
    add_test(NAME eg_engine_collision_tests COMMAND eg_engine_collision_tests)

    add_executable(eg_engine_material_property_tests
        tests/MaterialPropertyTests.cpp
    )
    target_link_libraries(eg_engine_material_property_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_material_property_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_material_property_tests)
    add_test(NAME eg_engine_material_property_tests COMMAND eg_engine_material_property_tests)

    add_executable(eg_engine_bench_scene_tests
        tests/BenchSceneTests.cpp
    )
    target_link_libraries(eg_engine_bench_scene_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_bench_scene_tests PRIVATE include)
    target_compile_definitions(eg_engine_bench_scene_tests PRIVATE
        EG_ENGINE_TEST_DATA_DIR="${EG_ENGINE_TEST_DATA_DIR}")
    eg_engine_enable_strict_warnings(eg_engine_bench_scene_tests)
    add_test(NAME eg_engine_bench_scene_tests COMMAND eg_engine_bench_scene_tests)

    add_executable(eg_engine_renderer_guard_tests tests/RendererGuardTests.cpp)
    target_link_libraries(eg_engine_renderer_guard_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_renderer_guard_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_renderer_guard_tests)
    add_test(NAME eg_engine_renderer_guard_tests COMMAND eg_engine_renderer_guard_tests)
endif()

include(FetchContent)

FetchContent_Declare(
    stb_image_source
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799
    GIT_SHALLOW FALSE
)
FetchContent_GetProperties(stb_image_source)
if(NOT stb_image_source_POPULATED)
    FetchContent_Populate(stb_image_source)
endif()
target_include_directories(eg_engine_core PRIVATE "${stb_image_source_SOURCE_DIR}")

FetchContent_Declare(
    ufbx
    GIT_REPOSITORY https://github.com/ufbx/ufbx.git
    GIT_TAG 11d3539f95bd65216549f2a961fb3f087c6df800
    GIT_SHALLOW FALSE
)
FetchContent_GetProperties(ufbx)
if(NOT ufbx_POPULATED)
    FetchContent_Populate(ufbx)
endif()
add_library(ufbx STATIC ${ufbx_SOURCE_DIR}/ufbx.c)
target_include_directories(ufbx PUBLIC ${ufbx_SOURCE_DIR})
target_link_libraries(eg_engine_core PRIVATE ufbx)

if(WIN32)
set(DILIGENT_BUILD_TOOLS ON CACHE BOOL "Build DiligentTools for the editor integration" FORCE)
set(DILIGENT_BUILD_FX OFF CACHE BOOL "Do not build unused DiligentFX" FORCE)
set(DILIGENT_BUILD_SAMPLES OFF CACHE BOOL "Do not build Diligent samples" FORCE)
set(DILIGENT_BUILD_TESTS OFF CACHE BOOL "Do not build Diligent tests" FORCE)
set(DILIGENT_NO_DIRECT3D11 OFF CACHE BOOL "Build the Diligent D3D11 backend" FORCE)
set(DILIGENT_NO_DIRECT3D12 OFF CACHE BOOL "Build the Diligent D3D12 backend" FORCE)
set(DILIGENT_NO_OPENGL ON CACHE BOOL "Do not build the unused OpenGL backend" FORCE)
set(DILIGENT_NO_VULKAN ON CACHE BOOL "Do not build the unused Vulkan backend" FORCE)
set(DILIGENT_NO_WEBGPU ON CACHE BOOL "Do not build the unused WebGPU backend" FORCE)
set(DILIGENT_NO_ARCHIVER ON CACHE BOOL "Do not build the unused Diligent archiver" FORCE)
set(DILIGENT_NO_RENDER_STATE_PACKAGER ON CACHE BOOL "Do not build the unused render-state packager" FORCE)
set(DILIGENT_INSTALL_CORE OFF CACHE BOOL "Do not install fetched DiligentCore" FORCE)
set(DILIGENT_INSTALL_TOOLS OFF CACHE BOOL "Do not install fetched DiligentTools" FORCE)
FetchContent_Declare(
    DiligentEngine
    GIT_REPOSITORY https://github.com/DiligentGraphics/DiligentEngine.git
    GIT_TAG 5301bfd3bb36fe231fee31ae2a28a4e5175a7551
    GIT_SUBMODULES_RECURSE TRUE
    GIT_SHALLOW FALSE
)

# Diligent's default Release flags enable AVX2, which is unavailable on some supported x64 CPUs.
# Keep its normal /O2 optimization while building the renderer for the baseline x64 instruction set.
set(DILIGENT_MSVC_RELEASE_COMPILE_OPTIONS "" CACHE STRING
    "Additional Diligent MSVC Release options (AVX2 is disabled for CPU compatibility)" FORCE)
endif()

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.8
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake-unused
)
FetchContent_MakeAvailable(imgui)

FetchContent_Declare(
    directxmath
    GIT_REPOSITORY https://github.com/microsoft/DirectXMath.git
    GIT_TAG oct2024
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(directxmath)
if(BUILD_TESTING)
    target_link_libraries(eg_engine_smoke_tests PRIVATE DirectXMath)
endif()

FetchContent_Declare(
    imguizmo
    GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
    GIT_TAG 1.10
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imguizmo)

target_link_libraries(imguizmo PUBLIC eg_imgui)

add_library(eg_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
)
target_include_directories(eg_imgui PUBLIC ${imgui_SOURCE_DIR})
# DiligentTools v2.5.6 expects ImTextureID to be a pointer type.
target_compile_definitions(eg_imgui PUBLIC ImTextureID=void*)
add_library(imgui ALIAS eg_imgui)
if(BUILD_TESTING)
    # SceneViewportRenderer.cpp (used by smoke tests) needs ImGui/ImGuizmo.
    target_link_libraries(eg_engine_smoke_tests PRIVATE eg_imgui imguizmo)
    if(NOT WIN32)
        # DirectXMath includes <sal.h>, which only the Windows SDK provides.
        target_include_directories(eg_engine_smoke_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/compat/sal")
        # Its SSE intrinsics path produces wrong matrix results under GCC,
        # so the portable test build uses the scalar reference path.
        target_compile_definitions(eg_engine_smoke_tests PRIVATE _XM_NO_INTRINSICS_)
    endif()
endif()
# bgfx: the cross-platform renderer that replaces Diligent. Only the shader
# tool is built; the renderer itself comes from the bgfx target.
FetchContent_Declare(
    bgfx_cmake
    GIT_REPOSITORY https://github.com/bkaradzic/bgfx.cmake.git
    # v1.178.9699-627; pinned by commit so caches stay valid.
    GIT_TAG bde764cb5c705241fb9cb1bab22cc9e7327e61cb
    GIT_SHALLOW FALSE
)
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "Do not build bgfx examples" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "Do not build bgfx tests" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "Do not install bgfx" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "Do not add bgfx custom targets" FORCE)
set(BGFX_BUILD_TOOLS ON CACHE BOOL "Build the bgfx shader tools" FORCE)
set(BGFX_BUILD_TOOLS_SHADER ON CACHE BOOL "Build shaderc" FORCE)
set(BGFX_BUILD_TOOLS_BIN2C OFF CACHE BOOL "Do not build bin2c" FORCE)
set(BGFX_BUILD_TOOLS_GEOMETRY OFF CACHE BOOL "Do not build geometryc" FORCE)
set(BGFX_BUILD_TOOLS_TEXTURE OFF CACHE BOOL "Do not build texturec" FORCE)
set(BGFX_WITH_WAYLAND OFF CACHE BOOL "X11 only for now" FORCE)
FetchContent_MakeAvailable(bgfx_cmake)

# The BgfxRenderer starts in D2 with init, resize, clear and shutdown.
add_library(eg_renderer_bgfx STATIC
    src/render/bgfx/BgfxRenderer.cpp
)
target_include_directories(eg_renderer_bgfx PUBLIC include)
# bgfx.cmake does not propagate the source include dirs on every generator;
# the renderer includes <bgfx/bgfx.h> and <bgfx/platform.h> directly.
target_include_directories(eg_renderer_bgfx PRIVATE
    "${FETCHCONTENT_BASE_DIR}/bgfx-src/include"
    "${FETCHCONTENT_BASE_DIR}/bx-src/include"
    "${FETCHCONTENT_BASE_DIR}/bimg-src/include"
)
target_link_libraries(eg_renderer_bgfx PUBLIC eg_renderer_interface PRIVATE bgfx bx bimg)
eg_engine_enable_strict_warnings(eg_renderer_bgfx)

# Platform abstraction: GLFW behind IPlatform. X11 only on Linux for now
# (it also runs under XWayland); native Wayland is a separate later step.
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE
)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "Do not build GLFW docs" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "Do not build GLFW tests" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "Do not build GLFW examples" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "Do not install GLFW" FORCE)
if(NOT WIN32)
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "X11 only for now" FORCE)
    set(GLFW_BUILD_X11 ON CACHE BOOL "X11 only for now" FORCE)
endif()
FetchContent_MakeAvailable(glfw)

add_library(eg_platform STATIC
    src/platform/GlfwPlatform.cpp
)
if(WIN32)
    target_sources(eg_platform PRIVATE src/platform/win32/ExecutablePath.cpp)
else()
    target_sources(eg_platform PRIVATE src/platform/ExecutablePath_linux.cpp)
endif()
target_include_directories(eg_platform PUBLIC include)
target_link_libraries(eg_platform PUBLIC eg_engine_core glfw)
eg_engine_enable_strict_warnings(eg_platform)

# ImGui's GLFW backend lives in its own target so eg_platform stays free of
# UI dependencies.
add_library(eg_ui_glfw STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
)
target_link_libraries(eg_ui_glfw PUBLIC eg_imgui eg_platform)
# The ImGui backend must not pull in the OpenGL headers: the platform runs
# GLFW_NO_API and the renderer owns the graphics API.
target_compile_definitions(eg_ui_glfw PRIVATE GLFW_INCLUDE_NONE)
target_include_directories(eg_ui_glfw PUBLIC ${imgui_SOURCE_DIR}/backends)
eg_engine_enable_strict_warnings(eg_ui_glfw)

# Renderer that draws nothing, for GPU-less CI runs and the Linux smoke test.
add_library(eg_renderer_null STATIC
    src/render/NullRenderer.cpp
)
target_include_directories(eg_renderer_null PUBLIC include)
target_link_libraries(eg_renderer_null PUBLIC eg_renderer_interface eg_imgui)
eg_engine_enable_strict_warnings(eg_renderer_null)

add_library(eg_renderer_factory STATIC
    src/render/RendererFactory.cpp
)
target_include_directories(eg_renderer_factory PUBLIC include)
target_link_libraries(eg_renderer_factory PUBLIC eg_renderer_interface)
target_link_libraries(eg_renderer_factory PRIVATE eg_renderer_null)
if(WIN32)
    target_compile_definitions(eg_renderer_factory PRIVATE EG_ENGINE_HAS_DILIGENT=1)
    target_link_libraries(eg_renderer_factory PRIVATE eg_diligent_renderer)
endif()
eg_engine_enable_strict_warnings(eg_renderer_factory)

if(NOT WIN32)
    # Linux editor: GLFW + ImGui + NullRenderer. The bgfx renderer replaces
    # the null one in D2/D12.
    add_executable(eg_engine_editor
        src/platform/linux/EditorMain.cpp
    )
    target_link_libraries(eg_engine_editor PRIVATE
        eg_editor_panels
        eg_ui_glfw
        eg_renderer_null
        eg_renderer_bgfx
    )
    eg_engine_enable_strict_warnings(eg_engine_editor)
    set_target_properties(eg_engine_editor PROPERTIES OUTPUT_NAME "EGEngine")
endif()

if(BUILD_TESTING)
    add_executable(eg_engine_platform_tests tests/PlatformTests.cpp)
    target_link_libraries(eg_engine_platform_tests PRIVATE eg_platform)
    target_include_directories(eg_engine_platform_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_platform_tests)
    add_test(NAME eg_engine_platform_tests COMMAND eg_engine_platform_tests)
endif()

# The editor panels are portable UI code: they build on every platform.
add_library(eg_editor_panels STATIC
    src/editor/BenchMode.cpp
    src/editor/EditorApp.cpp
    src/editor/EditorCamera.cpp
    src/editor/EditorHistory.cpp
    src/editor/EditorPanels.cpp
    src/editor/EventInputMap.cpp
    src/editor/EventIcons.cpp
    src/editor/EventPickerDialog.cpp
    src/editor/EventSheetPanel.cpp
    src/editor/ModelCache.cpp
    src/editor/ModelImportDialog.cpp
    src/editor/SceneViewportRenderer.cpp
)
target_include_directories(eg_editor_panels PUBLIC include)
target_compile_definitions(eg_editor_panels PRIVATE
    EG_ENGINE_BUILD_COMMIT="${EG_ENGINE_BUILD_COMMIT}")
target_link_libraries(eg_editor_panels PUBLIC eg_engine_core eg_platform eg_imgui imguizmo DirectXMath)
eg_engine_enable_strict_warnings(eg_editor_panels)
if(NOT WIN32)
    # DirectXMath includes <sal.h>, which only the Windows SDK provides.
    # PUBLIC: the panels' public headers include DirectXMath, so every
    # consumer (the editor executable) needs the same setup.
    target_include_directories(eg_editor_panels PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/compat/sal")
    # Its SSE intrinsics path produces wrong matrix results under GCC,
    # so the portable build uses the scalar reference path.
    target_compile_definitions(eg_editor_panels PUBLIC _XM_NO_INTRINSICS_)
endif()

if(NOT WIN32)
    # Native file dialogs on Linux (GTK3 backend). The Win32 implementation
    # lives in the editor executable and does its own UTF-8 conversion.
    FetchContent_Declare(
        nativefiledialog
        GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
        GIT_TAG v1.2.1
        GIT_SHALLOW TRUE
    )
    set(NFD_BUILD_TESTS OFF CACHE BOOL "Do not build NFD tests" FORCE)
    set(NFD_BUILD_EXAMPLES OFF CACHE BOOL "Do not build NFD examples" FORCE)
    set(NFD_PORTAL OFF CACHE BOOL "Use the GTK3 backend" FORCE)
    FetchContent_MakeAvailable(nativefiledialog)
    target_sources(eg_editor_panels PRIVATE src/editor/NativeFileDialog_linux.cpp)
    target_link_libraries(eg_editor_panels PRIVATE nfd)
endif()

if(WIN32)
FetchContent_MakeAvailable(DiligentEngine)

add_library(eg_diligent_renderer STATIC src/render/DiligentRenderer.cpp)
target_include_directories(eg_diligent_renderer
    PUBLIC include
    PRIVATE
        ${DiligentEngine_SOURCE_DIR}/DiligentCore/Platforms/Win32/interface
        ${DiligentEngine_SOURCE_DIR}/DiligentCore/Common/interface
)
target_link_libraries(eg_diligent_renderer
    PUBLIC eg_renderer_interface
    PRIVATE
        eg_platform
        eg_imgui
        Diligent-GraphicsEngineD3D11-static
        Diligent-GraphicsEngineD3D12-static
        Diligent-Imgui
        DirectXMath
)
eg_engine_enable_strict_warnings(eg_diligent_renderer)

add_executable(eg_engine_editor WIN32
    src/platform/win32/WinMain.cpp
    src/editor/NativeFileDialog_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
)
target_include_directories(eg_engine_editor PRIVATE ${imgui_SOURCE_DIR})
target_link_libraries(eg_engine_editor PRIVATE
    eg_editor_panels
    eg_diligent_renderer
    imm32
    ole32
    shell32
)
target_compile_definitions(eg_diligent_renderer PRIVATE ImTextureID=void*)
target_compile_definitions(eg_engine_editor PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
eg_engine_enable_strict_warnings(eg_engine_editor)
set_target_properties(eg_engine_editor PROPERTIES OUTPUT_NAME "EGEngine")
file(GLOB EG_ENGINE_SHADER_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*")
add_custom_command(TARGET eg_engine_editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:eg_engine_editor>/assets/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders"
        "$<TARGET_FILE_DIR:eg_engine_editor>/assets/shaders"
    VERBATIM
)
if(NOT MSVC)
    target_link_options(eg_engine_editor PRIVATE -municode)
endif()

if(MSVC)
    eg_engine_set_app_icon(eg_engine_editor)
endif()


foreach(required_target IN ITEMS
    Diligent-GraphicsEngineD3D11-static
    Diligent-GraphicsEngineD3D12-static
    Diligent-Imgui
    eg_diligent_renderer
)
    if(NOT TARGET ${required_target})
        message(FATAL_ERROR "Required Diligent renderer target '${required_target}' is missing.")
    endif()
endforeach()

get_target_property(renderer_links eg_diligent_renderer LINK_LIBRARIES)
foreach(required_link IN ITEMS
    Diligent-GraphicsEngineD3D11-static
    Diligent-GraphicsEngineD3D12-static
    Diligent-Imgui
)
    if(NOT required_link IN_LIST renderer_links)
        message(FATAL_ERROR "The Diligent renderer is missing required link '${required_link}'.")
    endif()
endforeach()

if(NOT EG_ENGINE_SHADER_FILES)
    message(FATAL_ERROR "No runtime shader sources were found under assets/shaders.")
endif()
endif() # WIN32: editor, Diligent renderer and the Windows-only tests.

