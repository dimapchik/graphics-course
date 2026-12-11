layout(push_constant) uniform Bake {
    vec4 sun;       // World direction towards the light, then intensity.
    vec4 sunColor;  // Linear RGB.
    float coverage;
    float density;
    float scale;
    float bottom;
    float top;
    int viewSteps;
    int shadowSteps;
} sky;
