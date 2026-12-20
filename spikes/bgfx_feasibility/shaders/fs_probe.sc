$input v_normal, v_texcoord0, v_lightspace

#include <bgfx_shader.sh>

SAMPLER2D(s_tex0, 0);
SAMPLER2D(s_tex1, 1);
SAMPLER2D(s_tex2, 2);
SAMPLER2D(s_tex3, 3);
SAMPLER2D(s_tex4, 4);
SAMPLER2D(s_tex5, 5);
SAMPLER2D(s_tex6, 6);
SAMPLER2D(s_tex7, 7);
SAMPLER2D(s_tex8, 8);
SAMPLER2D(s_tex9, 9);
SAMPLER2D(s_tex10, 10);
SAMPLER2DSHADOW(s_shadow0, 11);
SAMPLER2DSHADOW(s_shadow1, 12);
SAMPLER2DSHADOW(s_shadow2, 13);
SAMPLER2DSHADOW(s_shadow3, 14);
SAMPLER2DSHADOW(s_shadow4, 15);
SAMPLER2DSHADOW(s_shadow5, 16);
SAMPLER2DSHADOW(s_shadow6, 17);
SAMPLER2DSHADOW(s_shadow7, 18);

void main()
{
    vec4 color = vec4_splat(0.0);
    color += texture2D(s_tex0, v_texcoord0);
    color += texture2D(s_tex1, v_texcoord0);
    color += texture2D(s_tex2, v_texcoord0);
    color += texture2D(s_tex3, v_texcoord0);
    color += texture2D(s_tex4, v_texcoord0);
    color += texture2D(s_tex5, v_texcoord0);
    color += texture2D(s_tex6, v_texcoord0);
    color += texture2D(s_tex7, v_texcoord0);
    color += texture2D(s_tex8, v_texcoord0);
    color += texture2D(s_tex9, v_texcoord0);
    color += texture2D(s_tex10, v_texcoord0);
    vec3 ls = v_lightspace.xyz / v_lightspace.w;
    vec3 coord = vec3(ls.xy * 0.5 + 0.5, ls.z);
    float lit = 0.0;
    lit += shadow2D(s_shadow0, coord);
    lit += shadow2D(s_shadow1, coord);
    lit += shadow2D(s_shadow2, coord);
    lit += shadow2D(s_shadow3, coord);
    lit += shadow2D(s_shadow4, coord);
    lit += shadow2D(s_shadow5, coord);
    lit += shadow2D(s_shadow6, coord);
    lit += shadow2D(s_shadow7, coord);
    float face = gl_FrontFacing ? 1.0 : -1.0;
    gl_FragColor = vec4(color.rgb * lit * face * 0.01 + v_normal * 0.0, 1.0);
}
