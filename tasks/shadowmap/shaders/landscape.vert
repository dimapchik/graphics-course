#version 450
#extension GL_GOOGLE_include_directive : require
#include "rocks.glsl"

layout(push_constant) uniform View { mat4 viewProjection; } camera;
layout(location = 0) out vec3 world;
layout(location = 1) out vec3 normal;
layout(location = 2) flat out int rock;

float ground(vec2 p) {
    float hills = sin(p.x * 0.032 + p.y * 0.016) + 0.6 * sin(p.y * 0.046 - p.x * 0.013);
    float ridge = 0.5 + 0.5 * sin(p.x * 0.024 + p.y * 0.014 + sin(p.y * 0.029));
    float highlands = smoothstep(25.0, 170.0, length(p));
    return 2.8 * hills + 0.55 * sin(p.x * 0.13 + p.y * 0.09)
         + highlands * (8.0 + 34.0 * ridge * ridge + 3.5 * sin(p.y * 0.115));
}

void main() {
    int col = gl_VertexIndex / 2;
    int row = gl_VertexIndex % 2;
    rock = int(gl_InstanceIndex >= LAND_CELLS);
    if (rock == 0) {
        vec2 p = (vec2(col, gl_InstanceIndex + row) / float(LAND_CELLS) - 0.5) * LAND_WIDTH;
        world = vec3(p.x, ground(p), p.y);
        vec2 d = vec2(0.7, 0.0);
        normal = normalize(vec3(ground(p-d.xy) - ground(p+d.xy), 2.0*d.x,
                                ground(p-d.yx) - ground(p+d.yx)));
    } else {
        int strip = gl_InstanceIndex - LAND_CELLS;
        int index = strip / ROCK_RINGS;
        ivec2 cell = ivec2(index % ROCK_GRID, index / ROCK_GRID);
        uint seed = rockSeed(cell);
        vec3 footprint = rockFootprint(cell);
        vec2 p = footprint.xy;
        float radius = footprint.z;
        int ring = strip % ROCK_RINGS + row;
        // Repeat the first longitude at the seam, including its displacement.
        int side = col % ROCK_SIDES;
        float az = 6.2831853 * (float(side) / float(ROCK_SIDES) + hash(seed + 4u));
        float el = 3.1415927 * (float(ring) / float(ROCK_RINGS) - 0.5);
        vec3 n = vec3(cos(el)*cos(az), sin(el), cos(el)*sin(az));
        float bump = 0.80 + 0.35 * hash(seed + uint(ring * ROCK_SIDES + side));
        if (ring == 0 || ring == ROCK_RINGS) bump = 1.0;
        vec3 axes = radius * vec3(1.25, 0.72 + 0.4*hash(seed + 5u), 0.9);
        world = vec3(p.x, ground(p), p.y) + axes * (n * bump + vec3(0, 0.15, 0));
        normal = normalize(n / axes);
    }
    gl_Position = camera.viewProjection * vec4(world, 1);
}
