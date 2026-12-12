#pragma once

#include <string_view>

namespace coil::render_opengl::detail {

// The shape shader (ADR-0020 decision 7). Coverage is computed per pixel with render_software's
// formulas (rasterizer.cpp), on the pixel's integer corner (px, py) with y down from the top, so
// both renderers agree within rounding. Attribute locations match ShapeInstance's fields.

inline constexpr std::string_view kShapeVertexShader = R"(#version 410 core
layout(location = 0) in vec2 corner;
layout(location = 1) in vec4 quad;
layout(location = 2) in vec4 box;
layout(location = 3) in vec4 radii;
layout(location = 4) in vec4 inner;
layout(location = 5) in vec4 innerRadii;
layout(location = 6) in vec4 color;
layout(location = 7) in vec4 clip;
layout(location = 8) in vec4 params;

uniform vec2 targetSize;

flat out vec4 vBox;
flat out vec4 vRadii;
flat out vec4 vInner;
flat out vec4 vInnerRadii;
flat out vec4 vColor;
flat out vec4 vClip;
flat out float vKind;

void main() {
    vec2 p = mix(quad.xy, quad.zw, corner);
    gl_Position = vec4(p.x / targetSize.x * 2.0 - 1.0, 1.0 - p.y / targetSize.y * 2.0, 0.0, 1.0);
    vBox = box;
    vRadii = radii;
    vInner = inner;
    vInnerRadii = innerRadii;
    vColor = color;
    vClip = clip;
    vKind = params.x;
}
)";

inline constexpr std::string_view kShapeFragmentShader = R"(#version 410 core
uniform vec2 targetSize;
uniform sampler2D atlas;
uniform sampler2D surface;

flat in vec4 vBox;
flat in vec4 vRadii;
flat in vec4 vInner;
flat in vec4 vInnerRadii;
flat in vec4 vColor;
flat in vec4 vClip;
flat in float vKind;

layout(location = 0) out vec4 fragColor;

bool isEmpty(vec4 b) {
    return !(b.z > b.x) || !(b.w > b.y);
}

// Area of pixel p's unit square inside b.
float areaCoverage(vec4 b, vec2 p) {
    float width = max(0.0, min(p.x + 1.0, b.z) - max(p.x, b.x));
    float height = max(0.0, min(p.y + 1.0, b.w) - max(p.y, b.y));
    return width * height;
}

// Signed distance from q to the outline of b with rounded corners (negative inside).
float roundedBoxDistance(vec4 b, vec4 r, vec2 q) {
    float halfWidth = (b.z - b.x) / 2.0;
    float halfHeight = (b.w - b.y) / 2.0;
    float x = q.x - (b.x + halfWidth);
    float y = q.y - (b.y + halfHeight);
    float raw = x > 0.0 ? (y > 0.0 ? r.z : r.y) : (y > 0.0 ? r.w : r.x);
    float radius = clamp(raw, 0.0, min(halfWidth, halfHeight));
    float qx = abs(x) - halfWidth + radius;
    float qy = abs(y) - halfHeight + radius;
    float outside = length(vec2(max(qx, 0.0), max(qy, 0.0)));
    float inside = min(max(qx, qy), 0.0);
    return outside + inside - radius;
}

float roundedCoverage(vec4 b, vec4 r, vec2 p) {
    if (isEmpty(b)) {
        return 0.0;
    }
    return clamp(0.5 - roundedBoxDistance(b, r, p + 0.5), 0.0, 1.0);
}

void main() {
    vec2 p = vec2(floor(gl_FragCoord.x), targetSize.y - 1.0 - floor(gl_FragCoord.y));
    float coverage;
    vec4 color = vColor;
    if (vKind < 0.5) {
        coverage = areaCoverage(vBox, p);
    } else if (vKind < 1.5) {
        coverage = roundedCoverage(vBox, vRadii, p);
    } else if (vKind < 2.5) {
        coverage = max(0.0, roundedCoverage(vBox, vRadii, p) - roundedCoverage(vInner, vInnerRadii, p));
    } else if (vKind < 3.5) {
        // Glyph: the bitmap's texel for this pixel (SPEC-0033 rule 5).
        coverage = texelFetch(atlas, ivec2(vInner.xy + (p - vBox.xy)), 0).r;
    } else {
        // Surface: the texel the pixel's centre maps to (DrawSurface); GL rows go up, so the
        // surface's top row is its last.
        coverage = areaCoverage(vBox, p);
        vec2 uv = floor((p + 0.5 - vBox.xy) / (vBox.zw - vBox.xy) * vInner.zw);
        ivec2 texel = ivec2(clamp(uv, vec2(0.0), vInner.zw - 1.0));
        vec4 straight = texelFetch(surface, ivec2(texel.x, int(vInner.w) - 1 - texel.y), 0);
        color = vec4(straight.rgb * straight.a, straight.a);
    }
    float amount = coverage * areaCoverage(vClip, p);
    if (amount <= 0.0) {
        discard;
    }
    fragColor = color * amount;
}
)";

} // namespace coil::render_opengl::detail
