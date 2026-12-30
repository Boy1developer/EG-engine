cmake_minimum_required(VERSION 3.24)

project(EGEngine VERSION 0.1.2 LANGUAGES CXX)
enable_language(C)

find_package(Threads REQUIRED)

if(NOT WIN32)
    message(STATUS "EG Engine: building the Linux editor (Vulkan in progress, null renderer today), the portable engine, editor panels and tests.")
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
    src/engine/EventRowSerialization.cpp
    src/engine/EventClipboard.cpp
    src/engine/EventDropMath.cpp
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
    src/engine/StringExpression.cpp
    src/engine/ObjectMetrics.cpp
    src/engine/RayMath.cpp
    src/engine/CursorLockPolicy.cpp
    src/engine/MaterialProperties.cpp
    src/engine/MaterialKey.cpp
    src/engine/MaterialBindingCache.cpp
    src/engine/KeyCode.cpp
    src/engine/EventRuntime.cpp
    src/engine/SceneRuntime.cpp
    src/engine/SceneReferences.cpp
    src/engine/AssetPreloader.cpp
    src/engine/AssetCopy.cpp
    src/engine/AtomicFile.cpp
    src/engine/Recovery.cpp
)
target_include_directories(eg_engine_core PUBLIC include)
eg_engine_enable_strict_warnings(eg_engine_core)

add_library(eg_renderer_interface INTERFACE)
target_include_directories(eg_renderer_interface INTERFACE include)
target_link_libraries(eg_renderer_interface INTERFACE eg_engine_core)

# A renderer that draws nothing: keeps the editor host loop usable without a
# GPU (CI smoke runs) and on platforms before a real backend is wired.
add_library(eg_null_renderer STATIC
    src/render/NullRenderer.cpp
)
target_link_libraries(eg_null_renderer PUBLIC eg_renderer_interface)
eg_engine_enable_strict_warnings(eg_null_renderer)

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

    add_executable(eg_engine_event_clipboard_tests
        tests/EventClipboardTests.cpp
    )
    target_link_libraries(eg_engine_event_clipboard_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_event_clipboard_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_event_clipboard_tests)
    add_test(NAME eg_engine_event_clipboard_tests COMMAND eg_engine_event_clipboard_tests)

    add_executable(eg_engine_event_hierarchy_tests
        tests/EventHierarchyTests.cpp
    )
    target_link_libraries(eg_engine_event_hierarchy_tests PRIVATE eg_engine_core)
    target_include_directories(eg_engine_event_hierarchy_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_event_hierarchy_tests)
    add_test(NAME eg_engine_event_hierarchy_tests COMMAND eg_engine_event_hierarchy_tests)

    add_executable(eg_engine_robustness_tests
        tests/RobustnessTests.cpp
        src/editor/EditorHistory.cpp
        src/editor/ModelCache.cpp
    )
    target_link_libraries(eg_engine_robustness_tests PRIVATE eg_engine_core eg_null_renderer Threads::Threads)
    target_include_directories(eg_engine_robustness_tests PRIVATE include)
    target_compile_definitions(eg_engine_robustness_tests PRIVATE
        EG_ENGINE_TEST_DATA_DIR="${EG_ENGINE_TEST_DATA_DIR}")
    eg_engine_enable_strict_warnings(eg_engine_robustness_tests)
    add_test(NAME eg_engine_robustness_tests COMMAND eg_engine_robustness_tests)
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

# Diligent Engine: Direct3D on Windows, Vulkan on Linux (the only graphics
# API available there). One renderer code base, one shader source.
set(DILIGENT_BUILD_TOOLS ON CACHE BOOL "Build DiligentTools for the editor integration" FORCE)
set(DILIGENT_BUILD_FX OFF CACHE BOOL "Do not build unused DiligentFX" FORCE)
set(DILIGENT_BUILD_SAMPLES OFF CACHE BOOL "Do not build Diligent samples" FORCE)
set(DILIGENT_BUILD_TESTS OFF CACHE BOOL "Do not build Diligent tests" FORCE)
set(DILIGENT_NO_OPENGL ON CACHE BOOL "Do not build the unused OpenGL backend" FORCE)
set(DILIGENT_NO_METAL ON CACHE BOOL "Do not build the unused Metal backend" FORCE)
set(DILIGENT_NO_WEBGPU ON CACHE BOOL "Do not build the unused WebGPU backend" FORCE)
set(DILIGENT_NO_ARCHIVER ON CACHE BOOL "Do not build the unused Diligent archiver" FORCE)
set(DILIGENT_NO_RENDER_STATE_PACKAGER ON CACHE BOOL "Do not build the unused render-state packager" FORCE)
set(DILIGENT_INSTALL_CORE OFF CACHE BOOL "Do not install fetched DiligentCore" FORCE)
set(DILIGENT_INSTALL_TOOLS OFF CACHE BOOL "Do not install fetched DiligentTools" FORCE)
if(WIN32)
    set(DILIGENT_NO_DIRECT3D11 OFF CACHE BOOL "Build the Diligent D3D11 backend" FORCE)
    set(DILIGENT_NO_DIRECT3D12 OFF CACHE BOOL "Build the Diligent D3D12 backend" FORCE)
    set(DILIGENT_NO_VULKAN ON CACHE BOOL "Do not build the unused Vulkan backend on Windows" FORCE)
else()
    set(DILIGENT_NO_DIRECT3D11 ON CACHE BOOL "Direct3D does not exist on Linux" FORCE)
    set(DILIGENT_NO_DIRECT3D12 ON CACHE BOOL "Direct3D does not exist on Linux" FORCE)
    set(DILIGENT_NO_VULKAN OFF CACHE BOOL "Build the Diligent Vulkan backend" FORCE)
endif()
# HLSL stays enabled (DILIGENT_NO_HLSL and DILIGENT_NO_GLSLANG default OFF):
# the Vulkan backend consumes SPIR-V compiled from the same HLSL shader source.
FetchContent_Declare(
    DiligentEngine
    GIT_REPOSITORY https://github.com/DiligentGraphics/DiligentEngine.git
    GIT_TAG 5301bfd3bb36fe231fee31ae2a28a4e5175a7551
    GIT_SUBMODULES_RECURSE TRUE
    GIT_SHALLOW FALSE
)

if(WIN32)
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
if(NOT WIN32)
    # D6: the portable DirectXMath setup lives on the target itself so every
    # consumer (engine, editor panels, renderer, tests) gets it from one place.
    # <sal.h> comes from compat/sal outside the Windows SDK, and the SSE
    # intrinsics path produces wrong matrix results under GCC, so the
    # reference scalar path is used.
    target_include_directories(DirectXMath INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/compat/sal>")
    target_compile_definitions(DirectXMath INTERFACE _XM_NO_INTRINSICS_)
endif()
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
endif()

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
target_include_directories(eg_platform PUBLIC include)
target_link_libraries(eg_platform PUBLIC eg_engine_core glfw)
eg_engine_enable_strict_warnings(eg_platform)

# ImGui's GLFW backend lives in its own target so eg_platform stays free of
# UI dependencies.
add_library(eg_ui_glfw STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    src/platform/GlfwUiBackend.cpp
)
target_link_libraries(eg_ui_glfw PUBLIC eg_imgui eg_platform)
# The ImGui backend must not pull in the OpenGL headers: the platform runs
# GLFW_NO_API and the renderer owns the graphics API.
target_compile_definitions(eg_ui_glfw PRIVATE GLFW_INCLUDE_NONE)
target_include_directories(eg_ui_glfw PUBLIC ${imgui_SOURCE_DIR}/backends)
eg_engine_enable_strict_warnings(eg_ui_glfw)

if(BUILD_TESTING)
    add_executable(eg_engine_platform_tests tests/PlatformTests.cpp)
    target_link_libraries(eg_engine_platform_tests PRIVATE eg_platform)
    target_include_directories(eg_engine_platform_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_platform_tests)
    add_test(NAME eg_engine_platform_tests COMMAND eg_engine_platform_tests)
endif()

# The editor panels are portable UI code: they build on every platform.
add_library(eg_editor_panels STATIC
    src/editor/EditorApp.cpp
    src/editor/EditorCamera.cpp
    src/editor/EditorHistory.cpp
    src/editor/EditorPanels.cpp
    src/editor/EditorPanelsInternal.cpp
    src/editor/EditorPanelsModels.cpp
    src/editor/EditorPanelsProject.cpp
    src/editor/EditorPanelsViewport.cpp
    src/editor/EventInputMap.cpp
    src/editor/EventIcons.cpp
    src/editor/EventPickerDialog.cpp
    src/editor/EventSheetPanel.cpp
    src/editor/ModelCache.cpp
    src/editor/ModelImportDialog.cpp
    src/editor/NullUiBackend.cpp
    src/editor/SceneViewportRenderer.cpp
)
target_include_directories(eg_editor_panels PUBLIC include)
target_compile_definitions(eg_editor_panels PRIVATE
    EG_ENGINE_BUILD_COMMIT="${EG_ENGINE_BUILD_COMMIT}")
target_link_libraries(eg_editor_panels PUBLIC eg_engine_core eg_imgui imguizmo DirectXMath Threads::Threads)
eg_engine_enable_strict_warnings(eg_editor_panels)

# Fetch Diligent after ImGui/GLFW: DiligentTools' ImGui integration links them.
FetchContent_MakeAvailable(DiligentEngine)

add_library(eg_diligent_renderer STATIC
    src/render/DiligentRenderer.cpp
)
target_include_directories(eg_diligent_renderer
    PUBLIC include
    PRIVATE ${DiligentEngine_SOURCE_DIR}/DiligentCore/Common/interface
)
target_link_libraries(eg_diligent_renderer PUBLIC eg_renderer_interface)
if(WIN32)
    target_sources(eg_diligent_renderer PRIVATE src/render/DiligentGlue_d3d.cpp)
    target_include_directories(eg_diligent_renderer PRIVATE
        ${DiligentEngine_SOURCE_DIR}/DiligentCore/Platforms/Win32/interface)
    target_link_libraries(eg_diligent_renderer
        PRIVATE
            Diligent-GraphicsEngineD3D11-static
            Diligent-GraphicsEngineD3D12-static
            Diligent-Imgui
            DirectXMath
    )
else()
    # The ImGui renderer integration from DiligentTools without its stale X11/
    # XCB platform files: the editor feeds ImGui input through imgui_impl_glfw.
    add_library(eg_imgui_diligent STATIC
        ${DiligentEngine_SOURCE_DIR}/DiligentTools/Imgui/src/ImGuiDiligentRenderer.cpp
        ${DiligentEngine_SOURCE_DIR}/DiligentTools/Imgui/src/ImGuiImplDiligent.cpp
        ${DiligentEngine_SOURCE_DIR}/DiligentTools/Imgui/src/ImGuiUtils.cpp
    )
    target_include_directories(eg_imgui_diligent PUBLIC
        ${DiligentEngine_SOURCE_DIR}/DiligentTools/Imgui/interface)
    target_link_libraries(eg_imgui_diligent PUBLIC
        eg_imgui
        Diligent-Common
        Diligent-PlatformInterface
        Diligent-GraphicsEngineInterface
        Diligent-GraphicsAccessories
        Diligent-GraphicsTools)

    target_sources(eg_diligent_renderer PRIVATE src/render/DiligentGlue_vulkan.cpp)
    target_link_libraries(eg_diligent_renderer
        PRIVATE
            Diligent-GraphicsEngineVk-static
            eg_imgui_diligent
            DirectXMath
            X11
            X11-xcb
    )
endif()
eg_engine_enable_strict_warnings(eg_diligent_renderer)

if(WIN32)
add_executable(eg_engine_editor WIN32
    src/editor/WinMain.cpp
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
target_compile_definitions(eg_engine_editor PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN EG_ENGINE_HAS_D3D=1)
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

get_target_property(editor_links eg_engine_editor LINK_LIBRARIES)
if(NOT "eg_diligent_renderer" IN_LIST editor_links)
    message(FATAL_ERROR "The Windows editor must link the sole Diligent renderer.")
endif()

if(BUILD_TESTING)
    add_executable(eg_engine_renderer_guard_tests tests/RendererGuardTests.cpp)
    target_include_directories(eg_engine_renderer_guard_tests PRIVATE include)
    eg_engine_enable_strict_warnings(eg_engine_renderer_guard_tests)
    add_test(NAME eg_engine_renderer_guard_tests COMMAND eg_engine_renderer_guard_tests)
endif()

if(NOT EG_ENGINE_SHADER_FILES)
    message(FATAL_ERROR "No runtime shader sources were found under assets/shaders.")
endif()
endif() # WIN32: editor, Diligent renderer and the Windows-only tests.

if(NOT WIN32)
    # The Linux editor host: GLFW window, null renderer today (Diligent
    # Vulkan arrives in the next steps of the Linux port).
    add_executable(eg_engine_editor
        src/editor/LinuxMain.cpp
        src/editor/NativeFileDialog_linux.cpp
    )
    target_include_directories(eg_engine_editor PRIVATE include)
    target_link_libraries(eg_engine_editor PRIVATE
        eg_editor_panels
        eg_diligent_renderer
        eg_null_renderer
        eg_platform
        eg_ui_glfw
        eg_imgui
    )
    target_compile_definitions(eg_engine_editor PRIVATE
        EG_ENGINE_BUILD_COMMIT="${EG_ENGINE_BUILD_COMMIT}"
        EG_ENGINE_HAS_VULKAN=1)
    eg_engine_enable_strict_warnings(eg_engine_editor)
    set_target_properties(eg_engine_editor PROPERTIES OUTPUT_NAME "EGEngine")
    # GTK3 gives the native file dialogs and the startup error box; without it
    # the editor still builds and the dialogs report "cancelled".
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(GTK3 QUIET gtk+-3.0)
    endif()
    if(GTK3_FOUND)
        target_compile_definitions(eg_engine_editor PRIVATE EG_ENGINE_HAS_GTK=1)
        target_include_directories(eg_engine_editor PRIVATE ${GTK3_INCLUDE_DIRS})
        target_link_directories(eg_engine_editor PRIVATE ${GTK3_LIBRARY_DIRS})
        target_link_libraries(eg_engine_editor PRIVATE ${GTK3_LIBRARIES})
        target_compile_options(eg_engine_editor PRIVATE ${GTK3_CFLAGS_OTHER})
    else()
        message(STATUS "EG Engine: GTK3 not found; the Linux file dialogs will be no-ops.")
    endif()
    # Runtime assets (shaders) next to the executable, like the Windows editor.
    add_custom_command(TARGET eg_engine_editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:eg_engine_editor>/assets/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders"
            "$<TARGET_FILE_DIR:eg_engine_editor>/assets/shaders"
        VERBATIM
    )

    foreach(required_target IN ITEMS
        Diligent-GraphicsEngineVk-static
        eg_imgui_diligent
        eg_diligent_renderer
    )
        if(NOT TARGET ${required_target})
            message(FATAL_ERROR "Required Linux renderer target '${required_target}' is missing.")
        endif()
    endforeach()

    if(BUILD_TESTING)
        # Brings up the real Vulkan device and swap chain on the platform
        # window and clears a few frames; runs under Xvfb with lavapipe in CI.
        add_executable(eg_engine_vulkan_tests
            tests/VulkanSmokeTests.cpp
            src/editor/EditorCamera.cpp
        )
        target_include_directories(eg_engine_vulkan_tests PRIVATE include)
        target_link_libraries(eg_engine_vulkan_tests PRIVATE
            eg_diligent_renderer
            eg_platform
            eg_imgui
        )
        eg_engine_enable_strict_warnings(eg_engine_vulkan_tests)
        add_test(NAME eg_engine_vulkan_tests COMMAND eg_engine_vulkan_tests)
    endif()
endif()

