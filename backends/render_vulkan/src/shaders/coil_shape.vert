#version 450

layout(location = 0) in vec2 corner;
layout(location = 1) in vec4 quad;
layout(location = 2) in vec4 box;
layout(location = 3) in vec4 radii;
layout(location = 4) in vec4 inner;
layout(location = 5) in vec4 innerRadii;
layout(location = 6) in vec4 color;
layout(location = 7) in vec4 clip;
layout(location = 8) in vec4 params;

layout(push_constant) uniform Push {
    vec2 targetSize;
    float scale;
    float pad;
} pc;

layout(location = 0) flat out vec4 vBox;
layout(location = 1) flat out vec4 vRadii;
layout(location = 2) flat out vec4 vInner;
layout(location = 3) flat out vec4 vInnerRadii;
layout(location = 4) flat out vec4 vColor;
layout(location = 5) flat out vec4 vClip;
layout(location = 6) flat out float vKind;
layout(location = 7) flat out float vPaint;

void main() {
    vec2 p = mix(quad.xy, quad.zw, corner);
    gl_Position = vec4(p.x / pc.targetSize.x * 2.0 - 1.0, p.y / pc.targetSize.y * 2.0 - 1.0, 0.0, 1.0);
    vBox = box;
    vRadii = radii;
    vInner = inner;
    vInnerRadii = innerRadii;
    vColor = color;
    vClip = clip;
    vKind = params.x;
    vPaint = params.z;
}
