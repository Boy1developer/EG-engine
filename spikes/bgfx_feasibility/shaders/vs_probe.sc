$input a_position, a_normal, a_texcoord0
$output v_normal, v_texcoord0, v_lightspace

#include <bgfx_shader.sh>

uniform mat4 u_lightViewProj;

void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_normal = a_normal;
    v_texcoord0 = a_texcoord0;
    v_lightspace = mul(u_lightViewProj, vec4(a_position, 1.0));
}
