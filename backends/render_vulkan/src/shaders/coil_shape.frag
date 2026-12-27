#version 450

layout(set = 0, binding = 0) uniform sampler2D paints;
layout(set = 0, binding = 1) uniform sampler2D atlas;
layout(set = 0, binding = 2) uniform sampler2D surface;

layout(push_constant) uniform Push {
    vec2 targetSize;
    float scale;
    float pad;
} pc;

layout(location = 0) flat in vec4 vBox;
layout(location = 1) flat in vec4 vRadii;
layout(location = 2) flat in vec4 vInner;
layout(location = 3) flat in vec4 vInnerRadii;
layout(location = 4) flat in vec4 vColor;
layout(location = 5) flat in vec4 vClip;
layout(location = 6) flat in float vKind;
layout(location = 7) flat in float vPaint;

layout(location = 0) out vec4 fragColor;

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
    vec2 q = (p + 0.5) / pc.scale;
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

// The surface's texel (x, y) counted from its top, premultiplied. Vulkan images have row 0 at the
// top, so no Y-flip is needed. Texels outside the part shown are replaced by the nearest inside it.
vec4 surfaceTexel(vec2 texel) {
    ivec2 inside = ivec2(clamp(texel, floor(vInner.xy), ceil(vInner.zw) - 1.0));
    vec4 straight = texelFetch(surface, inside, 0);
    return vec4(straight.rgb * straight.a, straight.a);
}

void main() {
    vec2 p = vec2(floor(gl_FragCoord.x), floor(gl_FragCoord.y));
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
