cmake_minimum_required(VERSION 3.24)
project(eg_bgfx_feasibility LANGUAGES C CXX)

# Standalone spike (not part of the engine build). Verifies the assumptions the
# bgfx migration plan rests on. See RESULTS.md.
include(FetchContent)

set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS ON CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_SHADER ON CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_BIN2C OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_GEOMETRY OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_TEXTURE OFF CACHE BOOL "" FORCE)
set(BGFX_WITH_WAYLAND OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    bgfx_cmake
    GIT_REPOSITORY https://github.com/bkaradzic/bgfx.cmake.git
    # v1.178.9699-627; pinned by commit so caches stay valid.
    GIT_TAG bde764cb5c705241fb9cb1bab22cc9e7327e61cb
    GIT_SHALLOW FALSE
)
FetchContent_MakeAvailable(bgfx_cmake)

# Compile the probe shaders for every profile this platform can build. The
# probe fragment shader uses 19 textures (11 material + 8 shadow maps with
# comparison samplers) and gl_FrontFacing, the same shape as the engine's
# scene shader. Direct3D profiles need the Windows compiler, so dxbc is only
# attempted on Windows.
set(EG_SPIKE_BGFX_SRC "${FETCHCONTENT_BASE_DIR}/bgfx-src/src")
set(EG_SPIKE_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(EG_SPIKE_OUT "${CMAKE_CURRENT_BINARY_DIR}/shader_out")
file(MAKE_DIRECTORY "${EG_SPIKE_OUT}")

set(EG_SPIKE_COMMANDS "")
function(eg_spike_compile name type file platform profile)
    add_custom_command(OUTPUT "${EG_SPIKE_OUT}/${name}.bin"
        COMMAND shaderc -f "${EG_SPIKE_SHADER_DIR}/${file}" -o "${EG_SPIKE_OUT}/${name}.bin"
                --type ${type} --varyingdef "${EG_SPIKE_SHADER_DIR}/varying.def.sc"
                -i "${EG_SPIKE_BGFX_SRC}" --platform ${platform} -p ${profile}
        DEPENDS shaderc "${EG_SPIKE_SHADER_DIR}/${file}"
                "${EG_SPIKE_SHADER_DIR}/varying.def.sc"
        VERBATIM)
    set(EG_SPIKE_OUTPUTS ${EG_SPIKE_OUTPUTS} "${EG_SPIKE_OUT}/${name}.bin" PARENT_SCOPE)
endfunction()

eg_spike_compile(vs_spirv vertex vs_probe.sc linux spirv)
eg_spike_compile(fs_spirv fragment fs_probe.sc linux spirv)
eg_spike_compile(vs_glsl430 vertex vs_probe.sc linux 430)
eg_spike_compile(fs_glsl430 fragment fs_probe.sc linux 430)
if(WIN32)
    eg_spike_compile(vs_dxbc vertex vs_probe.sc windows s_5_0)
    eg_spike_compile(fs_dxbc fragment fs_probe.sc windows s_5_0)
endif()
add_custom_target(verify_shaders ALL DEPENDS ${EG_SPIKE_OUTPUTS})
