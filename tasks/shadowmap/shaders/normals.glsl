// Store a unit vector in two UNORM channels using an octahedral projection.
vec2 signNotZero(vec2 v) { return mix(vec2(-1), vec2(1), greaterThanEqual(v, vec2(0))); }

vec2 packNormal(vec3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    vec2 p = n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * signNotZero(n.xy);
    return p * 0.5 + 0.5;
}

vec3 unpackNormal(vec2 packed) {
    vec2 p = packed * 2.0 - 1.0;
    vec3 n = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * signNotZero(n.xy);
    return normalize(n);
}
