#version 450

layout(binding = 0) uniform sampler2D shadowDepth;
layout(location = 0) out vec2 moments;

void main() {
    // Each moment texel summarizes a 2x2 block of the full-resolution depth map.
    ivec2 base = 2 * ivec2(gl_FragCoord.xy);
    moments = vec2(0);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            float d = 1.0 - texelFetch(shadowDepth, base + ivec2(x, y), 0).r;
            moments += vec2(d, d * d) * 0.25;
        }
    }
}
