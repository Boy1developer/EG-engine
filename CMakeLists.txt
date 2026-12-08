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

add_library(eg_engine_core
    src/engine/PhysicsWorld.cpp
    src/engine/Scene.cpp
    src/engine/SceneSerializer.cpp
)
target_include_directories(eg_engine_core PUBLIC include)
target_link_libraries(eg_engine_core PRIVATE nlohmann_json::nlohmann_json Jolt::Jolt)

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

if(EG_ENGINE_FETCH_IMGUI)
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
