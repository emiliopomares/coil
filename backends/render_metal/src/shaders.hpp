#pragma once

#include <string_view>

namespace coil::render_metal::detail {

// MSL 2.4 shaders porting Coil's shape (rect, rounded/soft rect, border, glyph, surface) and
// triangulated mesh shaders. All fragment coordinates use Metal's native top-left pixel origin
// (y down from top) and top-left surface texture origin (no Y-flip).
inline constexpr std::string_view kMetalShadersSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct FrameUniforms {
    float2 targetSize;
    float scale;
    float _pad;
};

struct ShapeInstance {
    float4 quad;
    float4 box;
    float4 radii;
    float4 inner;
    float4 innerRadii;
    float4 color;
    float4 clip;
    float4 params;
};

struct MeshCorner {
    float4 point;
    float4 color;
    float4 clip;
};

struct ShapeVertexOut {
    float4 position [[position]];
    float4 box [[flat]];
    float4 radii [[flat]];
    float4 inner [[flat]];
    float4 innerRadii [[flat]];
    float4 color [[flat]];
    float4 clip [[flat]];
    float kind [[flat]];
    float paint [[flat]];
};

struct MeshVertexOut {
    float4 position [[position]];
    float coverage;
    float4 color [[flat]];
    float4 clip [[flat]];
    float paint [[flat]];
};

static inline float4 premultiplied(float4 straight) {
    float4 c = clamp(straight, 0.0f, 1.0f);
    return float4(c.rgb * c.a, c.a);
}

static inline float4 paintColor(texture2d<float> paints, float scale, float4 solid, float row, float2 p) {
    if (row < 0.5f) {
        return solid;
    }
    uint r = uint(int(row + 0.5f) - 1);
    float4 head = paints.read(uint2(0, r));
    float4 more = paints.read(uint2(1, r));
    float2 q = (p + 0.5f) / scale;
    float t;
    if (head.x < 0.5f) {
        float2 d = float2(head.w, more.x) - head.yz;
        float squared = dot(d, d);
        t = squared > 0.0f ? dot(q - head.yz, d) / squared : 0.0f;
    } else if (head.x < 1.5f) {
        t = head.w > 0.0f ? length(q - head.yz) / head.w : 1.0f;
    } else {
        constexpr float turn = 6.28318530717958647692f;
        float angle = atan2(q.y - head.z, q.x - head.y) - head.w;
        t = (angle - turn * floor(angle / turn)) / turn;
    }
    t = clamp(t, 0.0f, 1.0f);
    int count = int(more.y + 0.5f);
    int after = count;
    for (int i = 0; i < count; ++i) {
        if (paints.read(uint2(uint(2 + 2 * i), r)).x > t) {
            after = i;
            break;
        }
    }
    if (after == 0) {
        return premultiplied(paints.read(uint2(3, r)));
    }
    if (after == count) {
        return premultiplied(paints.read(uint2(uint(1 + 2 * count), r)));
    }
    float lowOffset = paints.read(uint2(uint(2 * after), r)).x;
    float highOffset = paints.read(uint2(uint(2 + 2 * after), r)).x;
    float4 low = paints.read(uint2(uint(1 + 2 * after), r));
    float4 high = paints.read(uint2(uint(3 + 2 * after), r));
    float f = (t - lowOffset) / (highOffset - lowOffset);
    float4 a = float4(low.rgb * low.a, low.a);
    float4 b = float4(high.rgb * high.a, high.a);
    float4 mixed = a + (b - a) * f;
    float4 straight = mixed.a > 0.0f ? float4(mixed.rgb / mixed.a, mixed.a) : float4(0.0f);
    return premultiplied(straight);
}

static inline bool isEmptyBox(float4 b) {
    return !(b.z > b.x) || !(b.w > b.y);
}

static inline float areaCoverage(float4 b, float2 p) {
    float width = max(0.0f, min(p.x + 1.0f, b.z) - max(p.x, b.x));
    float height = max(0.0f, min(p.y + 1.0f, b.w) - max(p.y, b.y));
    return width * height;
}

static inline float roundedBoxDistance(float4 b, float4 r, float2 q) {
    float halfWidth = (b.z - b.x) * 0.5f;
    float halfHeight = (b.w - b.y) * 0.5f;
    float x = q.x - (b.x + halfWidth);
    float y = q.y - (b.y + halfHeight);
    float raw = x > 0.0f ? (y > 0.0f ? r.z : r.y) : (y > 0.0f ? r.w : r.x);
    float radius = clamp(raw, 0.0f, min(halfWidth, halfHeight));
    float qx = abs(x) - halfWidth + radius;
    float qy = abs(y) - halfHeight + radius;
    float outside = length(float2(max(qx, 0.0f), max(qy, 0.0f)));
    float inside = min(max(qx, qy), 0.0f);
    return outside + inside - radius;
}

static inline float roundedCoverage(float4 b, float4 r, float2 p) {
    if (isEmptyBox(b)) {
        return 0.0f;
    }
    return clamp(0.5f - roundedBoxDistance(b, r, p + 0.5f), 0.0f, 1.0f);
}

static inline float softCoverage(float4 b, float4 r, float softness, float2 p) {
    if (isEmptyBox(b)) {
        return 0.0f;
    }
    float share = clamp(0.5f - roundedBoxDistance(b, r, p + 0.5f) / (softness + 1.0f), 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

// Metal textures have top-left origin (row 0 at top), matching Coil's Image and MetalViewportRenderer.
static inline float4 surfaceTexel(texture2d<float> surface, float4 part, float2 texel) {
    int2 lo = int2(floor(part.xy));
    int2 hi = max(lo, int2(ceil(part.zw)) - int2(1));
    int2 inside = clamp(int2(texel), lo, hi);
    float4 straight = surface.read(uint2(max(inside, int2(0))));
    return float4(straight.rgb * straight.a, straight.a);
}

vertex ShapeVertexOut shapeVertex(uint vid [[vertex_id]],
                                  uint iid [[instance_id]],
                                  const device ShapeInstance* instances [[buffer(0)]],
                                  constant FrameUniforms& uniforms [[buffer(1)]]) {
    constexpr float2 kCorners[4] = {
        float2(0.0f, 0.0f),
        float2(1.0f, 0.0f),
        float2(0.0f, 1.0f),
        float2(1.0f, 1.0f)
    };
    ShapeInstance inst = instances[iid];
    float2 p = mix(inst.quad.xy, inst.quad.zw, kCorners[vid]);

    ShapeVertexOut out;
    out.position = float4(p.x / uniforms.targetSize.x * 2.0f - 1.0f,
                          1.0f - p.y / uniforms.targetSize.y * 2.0f,
                          0.0f,
                          1.0f);
    out.box = inst.box;
    out.radii = inst.radii;
    out.inner = inst.inner;
    out.innerRadii = inst.innerRadii;
    out.color = inst.color;
    out.clip = inst.clip;
    out.kind = inst.params.x;
    out.paint = inst.params.z;
    return out;
}

fragment float4 shapeFragment(ShapeVertexOut in [[stage_in]],
                              constant FrameUniforms& uniforms [[buffer(1)]],
                              texture2d<float> atlas [[texture(0)]],
                              texture2d<float> paints [[texture(1)]],
                              texture2d<float> surface [[texture(2)]]) {
    float2 p = floor(in.position.xy);
    float coverage;
    float4 color = paintColor(paints, uniforms.scale, in.color, in.paint, p);

    if (in.kind < 0.5f) {
        coverage = areaCoverage(in.box, p);
    } else if (in.kind < 1.5f) {
        coverage = in.inner.x > 0.0f ? softCoverage(in.box, in.radii, in.inner.x, p)
                                     : roundedCoverage(in.box, in.radii, p);
    } else if (in.kind < 2.5f) {
        coverage = max(0.0f, roundedCoverage(in.box, in.radii, p) -
                             roundedCoverage(in.inner, in.innerRadii, p));
    } else if (in.kind < 3.5f) {
        float2 at = p - in.box.xy;
        if (in.inner.z > 0.5f) {
            uint2 first = uint2(max(int2(in.inner.xy + float2(at.x * 4.0f, at.y)), int2(0)));
            float4 own = float4(
                atlas.read(first + uint2(0, 0)).r,
                atlas.read(first + uint2(1, 0)).r,
                atlas.read(first + uint2(2, 0)).r,
                atlas.read(first + uint2(3, 0)).r
            );
            coverage = 1.0f;
            color = float4(own.rgb * own.a, own.a) * color.a;
        } else {
            uint2 pos = uint2(max(int2(in.inner.xy + at), int2(0)));
            coverage = atlas.read(pos).r;
        }
    } else {
        coverage = areaCoverage(in.box, p);
        float2 at = in.inner.xy + (p + 0.5f - in.box.xy) / (in.box.zw - in.box.xy) * (in.inner.zw - in.inner.xy);
        if (in.innerRadii.y > 0.5f) {
            float2 corner = floor(at - 0.5f);
            float2 share = at - 0.5f - corner;
            float4 top = mix(surfaceTexel(surface, in.inner, corner),
                             surfaceTexel(surface, in.inner, corner + float2(1.0f, 0.0f)),
                             share.x);
            float4 bottom = mix(surfaceTexel(surface, in.inner, corner + float2(0.0f, 1.0f)),
                                surfaceTexel(surface, in.inner, corner + float2(1.0f, 1.0f)),
                                share.x);
            color *= mix(top, bottom, share.y);
        } else {
            color *= surfaceTexel(surface, in.inner, floor(at));
        }
    }

    float amount = coverage * areaCoverage(in.clip, p);
    if (amount <= 0.0f) {
        discard_fragment();
    }
    return color * amount;
}

vertex MeshVertexOut meshVertex(uint vid [[vertex_id]],
                                const device MeshCorner* corners [[buffer(0)]],
                                constant FrameUniforms& uniforms [[buffer(1)]]) {
    MeshCorner c = corners[vid];
    MeshVertexOut out;
    out.position = float4(c.point.x / uniforms.targetSize.x * 2.0f - 1.0f,
                          1.0f - c.point.y / uniforms.targetSize.y * 2.0f,
                          0.0f,
                          1.0f);
    out.coverage = c.point.z;
    out.color = c.color;
    out.clip = c.clip;
    out.paint = c.point.w;
    return out;
}

fragment float4 meshFragment(MeshVertexOut in [[stage_in]],
                             constant FrameUniforms& uniforms [[buffer(1)]],
                             texture2d<float> paints [[texture(1)]]) {
    float2 p = floor(in.position.xy);
    float amount = in.coverage * areaCoverage(in.clip, p);
    if (amount <= 0.0f) {
        discard_fragment();
    }
    return paintColor(paints, uniforms.scale, in.color, in.paint, p) * amount;
}
)MSL";

} // namespace coil::render_metal::detail
