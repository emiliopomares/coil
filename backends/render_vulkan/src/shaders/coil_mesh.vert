#version 450

layout(location = 0) in vec4 point;
layout(location = 1) in vec4 color;
layout(location = 2) in vec4 clip;

layout(push_constant) uniform Push {
    vec2 targetSize;
    float scale;
    float pad;
} pc;

layout(location = 0) out float vCoverage;
layout(location = 1) flat out vec4 vColor;
layout(location = 2) flat out vec4 vClip;
layout(location = 3) flat out float vPaint;

void main() {
    gl_Position = vec4(point.x / pc.targetSize.x * 2.0 - 1.0, point.y / pc.targetSize.y * 2.0 - 1.0, 0.0, 1.0);
    vCoverage = point.z;
    vColor = color;
    vClip = clip;
    vPaint = point.w;
}
