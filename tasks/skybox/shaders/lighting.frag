#version 450
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(binding = 0) uniform sampler2D albedoBuffer;
layout(binding = 1) uniform sampler2D normalBuffer;
layout(binding = 2) uniform sampler2D depthBuffer;
layout(binding = 3) uniform samplerCube sky;
layout(push_constant) uniform Frame {
    mat4 inverseViewProjection;
    vec4 eye;
    vec4 sun;
    vec4 sunColor; // Linear RGB, then 1 if the swapchain needs manual sRGB encoding.
} frame;

vec3 displayColor(vec3 hdr) {
    vec3 linear = hdr / (1.0 + hdr);
    if (frame.sunColor.a == 0.0) return linear;
    return mix(12.92 * linear, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055,
               greaterThan(linear, vec3(0.0031308)));
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float d = texelFetch(depthBuffer, pixel, 0).r;
    vec4 world = frame.inverseViewProjection * vec4(2.0 * uv - 1.0, d, 1);
    vec3 hdr;
    if (d == 1.0) {
        vec3 direction = normalize(world.xyz - frame.eye.xyz * world.w);
        hdr = texture(sky, direction).rgb;
    } else {
        vec4 material = texelFetch(albedoBuffer, pixel, 0);
        vec3 n = normalize(texelFetch(normalBuffer, pixel, 0).xyz * 2.0 - 1.0);
        float diffuse = max(dot(n, frame.sun.xyz), 0.0);
        vec3 skylight = vec3(0.32, 0.40, 0.54) * (0.6 + 0.4 * n.y);
        hdr = material.rgb * (material.a * skylight + frame.sunColor.rgb * frame.sun.w * diffuse);
        float distance = length(world.xyz / world.w - frame.eye.xyz);
        hdr = mix(vec3(0.36, 0.68, 1.17), hdr, exp(-distance * 0.00090));
    }
    color = vec4(displayColor(hdr), 1);
}
