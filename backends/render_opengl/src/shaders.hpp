#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace coil::render_opengl::detail {

// A pixel's paint, as render::paintAt gives it at the pixel's centre (SPEC-0054 rule 7). `row` is
// 0 for the solid colour, or 1 + the gradient's row in `paints`: texel 0 holds (kind, a, b, c),
// texel 1 (d, stop count, 0, 0), then each stop takes two texels, (offset, 0, 0, 0) and its
// straight colour. Kinds: 0 linear (start a,b; end c,d), 1 radial (centre a,b; radius c), 2 sweep
// (centre a,b; start angle c). Spliced into both fragment shaders by withPaintFunctions.
inline constexpr std::string_view kPaintFunctions = R"(uniform sampler2D paints;
uniform float scale;

vec4 premultiplied(vec4 straight) {
    vec4 c = clamp(straight, 0.0, 1.0);
    return vec4(c.rgb * c.a, c.a);
}

vec4 paintColor(vec4 solid, float row, vec2 p) {
    if (row < 0.5) {
        return solid;
    }
    int r = int(row + 0.5) - 1;
    vec4 head = texelFetch(paints, ivec2(0, r), 0);
    vec4 more = texelFetch(paints, ivec2(1, r), 0);
    vec2 q = (p + 0.5) / scale;
    float t;
    if (head.x < 0.5) {
        vec2 d = vec2(head.w, more.x) - head.yz;
        float squared = dot(d, d);
        t = squared > 0.0 ? dot(q - head.yz, d) / squared : 0.0;
    } else if (head.x < 1.5) {
        t = head.w > 0.0 ? length(q - head.yz) / head.w : 1.0;
    } else {
        const float turn = 6.28318530717958647692;
        t = mod(atan(q.y - head.z, q.x - head.y) - head.w, turn) / turn;
    }
    t = clamp(t, 0.0, 1.0);
    int count = int(more.y + 0.5);
    int after = count;
    for (int i = 0; i < count; ++i) {
        if (texelFetch(paints, ivec2(2 + 2 * i, r), 0).x > t) {
            after = i;
            break;
        }
    }
    if (after == 0) {
        return premultiplied(texelFetch(paints, ivec2(3, r), 0));
    }
    if (after == count) {
        return premultiplied(texelFetch(paints, ivec2(1 + 2 * count, r), 0));
    }
    float lowOffset = texelFetch(paints, ivec2(2 * after, r), 0).x;
    float highOffset = texelFetch(paints, ivec2(2 + 2 * after, r), 0).x;
    vec4 low = texelFetch(paints, ivec2(1 + 2 * after, r), 0);
    vec4 high = texelFetch(paints, ivec2(3 + 2 * after, r), 0);
    float f = (t - lowOffset) / (highOffset - lowOffset);
    vec4 a = vec4(low.rgb * low.a, low.a);
    vec4 b = vec4(high.rgb * high.a, high.a);
    vec4 mixed = a + (b - a) * f;
    vec4 straight = mixed.a > 0.0 ? vec4(mixed.rgb / mixed.a, mixed.a) : vec4(0.0);
    return premultiplied(straight);
}
)";

/// `shader` with kPaintFunctions spliced in after its #version line.
[[nodiscard]] inline std::string withPaintFunctions(std::string_view shader) {
    const std::size_t line = shader.find('\n') + 1;
    std::string spliced{shader.substr(0, line)};
    spliced += kPaintFunctions;
    spliced += shader.substr(line);
    return spliced;
}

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
flat out float vPaint;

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
    vPaint = params.z;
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
flat in float vPaint;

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

// The same with the outline blurred over `softness` pixels.
float softCoverage(vec4 b, vec4 r, float softness, vec2 p) {
    if (isEmpty(b)) {
        return 0.0;
    }
    float share = clamp(0.5 - roundedBoxDistance(b, r, p + 0.5) / (softness + 1.0), 0.0, 1.0);
    return share * share * (3.0 - 2.0 * share);
}

// The surface's texel (x, y) counted from its top, premultiplied; GL rows go up, so the top row is
// the last one. Texels outside the part shown are replaced by the nearest inside it.
vec4 surfaceTexel(vec2 texel) {
    ivec2 inside = ivec2(clamp(texel, floor(vInner.xy), ceil(vInner.zw) - 1.0));
    vec4 straight = texelFetch(surface, ivec2(inside.x, int(vInnerRadii.x) - 1 - inside.y), 0);
    return vec4(straight.rgb * straight.a, straight.a);
}

void main() {
    vec2 p = vec2(floor(gl_FragCoord.x), targetSize.y - 1.0 - floor(gl_FragCoord.y));
    float coverage;
    vec4 color = paintColor(vColor, vPaint, p);
    if (vKind < 0.5) {
        coverage = areaCoverage(vBox, p);
    } else if (vKind < 1.5) {
        coverage = vInner.x > 0.0 ? softCoverage(vBox, vRadii, vInner.x, p)
                                  : roundedCoverage(vBox, vRadii, p);
    } else if (vKind < 2.5) {
        coverage = max(0.0, roundedCoverage(vBox, vRadii, p) - roundedCoverage(vInner, vInnerRadii, p));
    } else if (vKind < 3.5) {
        // Glyph: the bitmap's texel for this pixel (SPEC-0033 rule 5).
        vec2 at = p - vBox.xy;
        if (vInner.z > 0.5) {
            // Colours of its own, a component per texel, at the alpha of the text's colour.
            ivec2 first = ivec2(vInner.xy + vec2(at.x * 4.0, at.y));
            vec4 own = vec4(0.0);
            for (int i = 0; i < 4; ++i) {
                own[i] = texelFetch(atlas, first + ivec2(i, 0), 0).r;
            }
            coverage = 1.0;
            color = vec4(own.rgb * own.a, own.a) * color.a;
        } else {
            coverage = texelFetch(atlas, ivec2(vInner.xy + at), 0).r;
        }
    } else {
        // Surface: the texel the pixel's centre maps to, or a mix of four (DrawSurface), tinted.
        coverage = areaCoverage(vBox, p);
        vec2 at = vInner.xy + (p + 0.5 - vBox.xy) / (vBox.zw - vBox.xy) * (vInner.zw - vInner.xy);
        if (vInnerRadii.y > 0.5) {
            vec2 corner = floor(at - 0.5);
            vec2 share = at - 0.5 - corner;
            vec4 top = mix(surfaceTexel(corner), surfaceTexel(corner + vec2(1.0, 0.0)), share.x);
            vec4 bottom = mix(surfaceTexel(corner + vec2(0.0, 1.0)),
                              surfaceTexel(corner + vec2(1.0, 1.0)), share.x);
            color *= mix(top, bottom, share.y);
        } else {
            color *= surfaceTexel(floor(at));
        }
    }
    float amount = coverage * areaCoverage(vClip, p);
    if (amount <= 0.0) {
        discard;
    }
    fragColor = color * amount;
}
)";

// The mesh shader (SPEC-0054 rule 5): triangles whose corners are already in pixels (y down from
// the target's top) with their coverage, paint row, colour and clip; coverage is interpolated
// across each triangle and sampled at pixel centres like render_software.
inline constexpr std::string_view kMeshVertexShader = R"(#version 410 core
layout(location = 0) in vec4 point;
layout(location = 1) in vec4 color;
layout(location = 2) in vec4 clip;

uniform vec2 targetSize;

out float vCoverage;
flat out vec4 vColor;
flat out vec4 vClip;
flat out float vPaint;

void main() {
    gl_Position = vec4(point.x / targetSize.x * 2.0 - 1.0, 1.0 - point.y / targetSize.y * 2.0, 0.0, 1.0);
    vCoverage = point.z;
    vColor = color;
    vClip = clip;
    vPaint = point.w;
}
)";

inline constexpr std::string_view kMeshFragmentShader = R"(#version 410 core
uniform vec2 targetSize;

in float vCoverage;
flat in vec4 vColor;
flat in vec4 vClip;
flat in float vPaint;

layout(location = 0) out vec4 fragColor;

float areaCoverage(vec4 b, vec2 p) {
    float width = max(0.0, min(p.x + 1.0, b.z) - max(p.x, b.x));
    float height = max(0.0, min(p.y + 1.0, b.w) - max(p.y, b.y));
    return width * height;
}

void main() {
    vec2 p = vec2(floor(gl_FragCoord.x), targetSize.y - 1.0 - floor(gl_FragCoord.y));
    float amount = vCoverage * areaCoverage(vClip, p);
    if (amount <= 0.0) {
        discard;
    }
    fragColor = paintColor(vColor, vPaint, p) * amount;
}
)";

} // namespace coil::render_opengl::detail
