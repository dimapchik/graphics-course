#version 450

layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform samplerCube sky;

layout(push_constant) uniform View
{
    mat4 inverseViewProjection;
    vec4 eye;
    vec4 inverseExtent;
} view;

void main()
{
    vec2 ndc = gl_FragCoord.xy * view.inverseExtent.xy * 2.0 - 1.0;
    vec4 world = view.inverseViewProjection * vec4(ndc, 1.0, 1.0);
    outColor = vec4(texture(sky, world.xyz - view.eye.xyz * world.w).rgb, 1.0);
}
