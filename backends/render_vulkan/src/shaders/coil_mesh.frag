#version 450

layout(set = 0, binding = 0) uniform sampler2D paints;

layout(push_constant) uniform Push {
    vec2 targetSize;
    float scale;
    float pad;
} pc;

layout(location = 0) in float vCoverage;
layout(location = 1) flat in vec4 vColor;
layout(location = 2) flat in vec4 vClip;
layout(location = 3) flat in float vPaint;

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

float areaCoverage(vec4 b, vec2 p) {
    float width = max(0.0, min(p.x + 1.0, b.z) - max(p.x, b.x));
    float height = max(0.0, min(p.y + 1.0, b.w) - max(p.y, b.y));
    return width * height;
}

void main() {
    vec2 p = vec2(floor(gl_FragCoord.x), floor(gl_FragCoord.y));
    float amount = vCoverage * areaCoverage(vClip, p);
    if (amount <= 0.0) {
        discard;
    }
    fragColor = paintColor(vColor, vPaint, p) * amount;
}
