// Invert the Vulkan samplerCube face selection at texel centers (+X, -X, +Y, -Y, +Z, -Z).
vec3 cubeDirection(ivec3 pixel, int side) {
    vec2 p = (vec2(pixel.xy) + 0.5) * (2.0 / float(side)) - 1.0;
    vec3 dir;
    switch (pixel.z) {
        case 0: dir = vec3( 1.0, -p.y, -p.x); break;
        case 1: dir = vec3(-1.0, -p.y,  p.x); break;
        case 2: dir = vec3( p.x,  1.0,  p.y); break;
        case 3: dir = vec3( p.x, -1.0, -p.y); break;
        case 4: dir = vec3( p.x, -p.y,  1.0); break;
        default: dir = vec3(-p.x, -p.y, -1.0); break;
    }
    return normalize(dir);
}
