cmake_minimum_required(VERSION 3.24)

project(EGEngine VERSION 0.1.0 LANGUAGES CXX)

set(EG_ENGINE_AR "" CACHE FILEPATH "Optional archiver executable, such as Zig's ar wrapper")
set(EG_ENGINE_RANLIB "" CACHE FILEPATH "Optional archive indexer, such as Zig's ranlib wrapper")
if(EG_ENGINE_AR)
    set(CMAKE_AR "${EG_ENGINE_AR}")
endif()
if(EG_ENGINE_RANLIB)
    set(CMAKE_RANLIB "${EG_ENGINE_RANLIB}")
endif()

option(EG_ENGINE_FETCH_IMGUI "Fetch Dear ImGui for the editor panels" ON)
# Branch "core": build the editor on top of Wicked Engine (extern/WickedEngine submodule).
# Wicked bundles its own Jolt, so this mode skips EG's separate Jolt and the old D3D11 editor.
option(EG_ENGINE_USE_WICKED "Build the Wicked Engine based editor instead of the legacy D3D11 editor" OFF)
# Evaluation spike: also build Wicked's own Editor target exactly as upstream ships it.
# Nothing in extern/WickedEngine is modified or copied; we only turn the target on.
option(EG_ENGINE_BUILD_WICKED_EDITOR "Build Wicked's own editor target (unmodified) next to the EG editor" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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

include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

if(NOT EG_ENGINE_USE_WICKED)
    # Jolt Physics. Dynamic MSVC runtime like the rest of the project, and no AVX so the
    # editor runs on older CPUs.
    foreach(jolt_option USE_STATIC_MSVC_RUNTIME_LIBRARY OVERRIDE_CXX_FLAGS INTERPROCEDURAL_OPTIMIZATION
            ENABLE_ALL_WARNINGS DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE
            USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD)
        set(${jolt_option} OFF CACHE BOOL "" FORCE)
    endforeach()
    FetchContent_Declare(
        JoltPhysics
        GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
        GIT_TAG v5.6.0
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR Build
    )
    FetchContent_MakeAvailable(JoltPhysics)
    # Zig enables undefined-behaviour traps in unoptimised builds; leave them off for Jolt.
    if(NOT MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(Jolt PRIVATE -fno-sanitize=undefined)
    endif()
endif()

add_library(eg_engine_core
    src/engine/Scene.cpp
    src/engine/SceneSerializer.cpp
)
target_include_directories(eg_engine_core PUBLIC include)
target_link_libraries(eg_engine_core PRIVATE nlohmann_json::nlohmann_json)
if(EG_ENGINE_USE_WICKED)
    # The legacy PhysicsWorld is replaced by Wicked's physics.
    target_compile_definitions(eg_engine_core PUBLIC EG_NO_LEGACY_PHYSICS)
else()
    target_sources(eg_engine_core PRIVATE src/engine/PhysicsWorld.cpp)
    target_link_libraries(eg_engine_core PRIVATE Jolt::Jolt)
endif()

option(EG_ENGINE_BUILD_TESTS "Build the core and history tests" ON)
if(EG_ENGINE_BUILD_TESTS)
    enable_testing()
    add_executable(eg_engine_tests
        tests/CoreTests.cpp
        src/editor/EditorHistory.cpp
    )
    target_link_libraries(eg_engine_tests PRIVATE eg_engine_core)
    add_test(NAME eg_engine_tests COMMAND eg_engine_tests)
endif()

if(EG_ENGINE_FETCH_IMGUI AND NOT EG_ENGINE_USE_WICKED)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.8-docking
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

    add_library(eg_editor_panels STATIC
        src/editor/EditorCamera.cpp
        src/editor/EditorHistory.cpp
        src/editor/EditorPanels.cpp
        src/editor/EditorTheme.cpp
        src/editor/SceneViewportRenderer.cpp
    )
    target_include_directories(eg_editor_panels PUBLIC include)
    target_link_libraries(eg_editor_panels PUBLIC eg_engine_core eg_imgui imguizmo DirectXMath)

    if(WIN32)
        add_executable(eg_engine_editor WIN32
            src/editor/WinMain.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
        )
        target_include_directories(eg_engine_editor PRIVATE ${imgui_SOURCE_DIR})
        target_link_libraries(eg_engine_editor PRIVATE
            eg_editor_panels
            d3d11
            dxgi
            dwmapi
            imm32
            comdlg32
            gdi32
        )
        if(MSVC)
            target_link_libraries(eg_engine_editor PRIVATE d3dcompiler)
        else()
            target_link_libraries(eg_engine_editor PRIVATE d3dcompiler_47)
        endif()
        target_compile_definitions(eg_engine_editor PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
        set_target_properties(eg_engine_editor PROPERTIES OUTPUT_NAME "EGEngine")
        if(NOT MSVC)
            target_link_options(eg_engine_editor PRIVATE -municode)
        endif()

        if(MSVC)
            eg_engine_set_app_icon(eg_engine_editor)
        endif()
    endif()
endif()

if(EG_ENGINE_USE_WICKED AND WIN32)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/WickedEngine/CMakeLists.txt")
        message(FATAL_ERROR "Wicked Engine is missing. Run: git submodule update --init extern/WickedEngine")
    endif()

    # Only the engine library by default; Wicked's own editor, tests, samples and templates stay off.
    foreach(wicked_option WICKED_TESTS WICKED_IMGUI_EXAMPLE WICKED_WINDOWS_TEMPLATE)
        set(${wicked_option} OFF CACHE BOOL "" FORCE)
    endforeach()
    if(EG_ENGINE_BUILD_WICKED_EDITOR)
        set(WICKED_EDITOR ON CACHE BOOL "" FORCE)
    else()
        set(WICKED_EDITOR OFF CACHE BOOL "" FORCE)
    endif()
    set(WICKED_ENABLE_SYMLINKS OFF CACHE BOOL "" FORCE)
    # Embed the shaders into the engine library so the built exe does not depend on the
    # submodule's shader sources (and their absolute build-machine path) at run time.
    set(WICKED_EMBED_SHADERS ON CACHE BOOL "" FORCE)
    add_subdirectory(extern/WickedEngine)

    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.8-docking
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR cmake-unused
    )
    FetchContent_MakeAvailable(imgui)

    add_library(eg_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    )
    target_include_directories(eg_imgui PUBLIC ${imgui_SOURCE_DIR})

    add_executable(eg_wicked_editor WIN32
        src/wicked/WinMain.cpp
        src/wicked/BootLog.cpp
        src/wicked/EGApp.cpp
        src/wicked/EditorTheme.cpp
        src/wicked/WickedImGui.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    )
    target_include_directories(eg_wicked_editor PRIVATE src/wicked ${imgui_SOURCE_DIR})
    target_link_libraries(eg_wicked_editor PRIVATE WickedEngine eg_imgui dwmapi imm32)
    # Wicked is built as C++17; keep the editor on the same standard.
    set_target_properties(eg_wicked_editor PROPERTIES OUTPUT_NAME "EGEngine" CXX_STANDARD 17)
    target_compile_definitions(eg_wicked_editor PRIVATE UNICODE _UNICODE
        "EG_WICKED_SHADER_SOURCE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/extern/WickedEngine/WickedEngine/shaders/\"")

    # EG's fork of Wicked's editor (editor/). The ImGui shell above is kept until the fork
    # fully replaces it.
    option(EG_ENGINE_BUILD_WICKED_FORK "Build the EG editor forked from Wicked's editor (target eg_editor)" ON)
    if(EG_ENGINE_BUILD_WICKED_FORK)
        add_subdirectory(editor)
    endif()

    # Runtime files next to EGEngine.exe: DXC (shader compiler), the ImGui shaders and the icon font.
    add_custom_command(TARGET eg_wicked_editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/extern/WickedEngine/WickedEngine/dxcompiler.dll"
            "$<TARGET_FILE_DIR:eg_wicked_editor>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/src/wicked/shaders/ImGuiVS.hlsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/wicked/shaders/ImGuiPS.hlsl"
            "$<TARGET_FILE_DIR:eg_wicked_editor>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/fa-solid-900.ttf"
            "$<TARGET_FILE_DIR:eg_wicked_editor>"
    )
endif()
