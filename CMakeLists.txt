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

if(WIN32)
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
)
target_include_directories(eg_engine_core PUBLIC include)

if(EG_ENGINE_FETCH_IMGUI)
    include(FetchContent)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.8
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

    add_library(eg_editor_panels STATIC
        src/editor/EditorPanels.cpp
    )
    target_include_directories(eg_editor_panels PUBLIC include)
    target_link_libraries(eg_editor_panels PUBLIC eg_engine_core eg_imgui)
endif()
