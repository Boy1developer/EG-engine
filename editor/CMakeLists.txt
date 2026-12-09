# EG Engine editor: a fork of Wicked Engine's editor (MIT, see LICENSE-WickedEngine.txt).
# It is built from the files in this folder; extern/WickedEngine stays untouched.
# Compared with upstream's Editor/CMakeLists.txt: Windows only, own target name, no Content
# target (only the terrain tool needs it), and the compile flags that Wicked sets in its own
# directory scope are repeated here, because they do not reach this target.

file(GLOB EG_EDITOR_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER EG_EDITOR_SOURCES EXCLUDE REGEX "/stdafx\\.cpp$")
list(FILTER EG_EDITOR_SOURCES EXCLUDE REGEX "/main_[^/]*$")
list(APPEND EG_EDITOR_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/main_Windows.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Editor.rc"
    "${CMAKE_CURRENT_SOURCE_DIR}/Editor.manifest"
)

add_executable(eg_editor WIN32 ${EG_EDITOR_SOURCES})
target_link_libraries(eg_editor PRIVATE WickedEngine)
set_target_properties(eg_editor PROPERTIES
    OUTPUT_NAME "EGEditor"
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:eg_editor>"
)

if(MSVC)
    target_compile_options(eg_editor PRIVATE
        /utf-8 /W3 /MP /bigobj
        /EHsc-    # exceptions off, like the engine
        /GR-      # RTTI off, like the engine
        $<$<CONFIG:Release>:/GS->
    )
endif()

target_precompile_headers(eg_editor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/stdafx.h")

# The editor reads config.ini, startup.lua, languages/ and fonts/ from its working directory.
set(EG_EDITOR_DXC "${PROJECT_SOURCE_DIR}/extern/WickedEngine/WickedEngine/dxcompiler.dll")
add_custom_command(TARGET eg_editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${EG_EDITOR_DXC}" "$<TARGET_FILE_DIR:eg_editor>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/config.ini" "${CMAKE_CURRENT_SOURCE_DIR}/startup.lua"
        "$<TARGET_FILE_DIR:eg_editor>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/languages" "$<TARGET_FILE_DIR:eg_editor>/languages"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/fonts" "$<TARGET_FILE_DIR:eg_editor>/fonts"
)
