#version 440
// Farbberechnung (Bayer), Kontrast und Zoom für den hochgeladenen Ausschnitt.
layout(std140, binding = 0) uniform Params {
    mat4 clip;
    vec4 view;
    vec4 image;
    vec4 excerpt;
    vec4 kind;
    vec4 tone;
    vec4 red;
    vec4 cross;
};
layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 pixel;
layout(location = 0) out vec4 color;

const vec4 background = vec4(0.11, 0.12, 0.13, 1.0);

// Spiegelt am Rand, damit das Bayer-Muster dort weiter stimmt.
float raw(ivec2 p) {
    ivec2 last = ivec2(kind.xy) - 1;
    p = abs(p);
    p = last - abs(last - p);
    return texelFetch(source, p, 0).r;
}

vec3 texel(ivec2 p) {
    p = clamp(p, ivec2(0), ivec2(kind.xy) - 1);
    if (kind.z > 1.5) return texelFetch(source, p, 0).rgb;
    float c = raw(p);
    if (kind.z < 0.5) return vec3(c);
    float h = (raw(p + ivec2(-1, 0)) + raw(p + ivec2(1, 0))) * 0.5;
    float v = (raw(p + ivec2(0, -1)) + raw(p + ivec2(0, 1))) * 0.5;
    float d = (raw(p + ivec2(-1, -1)) + raw(p + ivec2(1, -1)) + raw(p + ivec2(-1, 1)) + raw(p + ivec2(1, 1))) * 0.25;
    ivec2 phase = (p + ivec2(red.xy)) & 1;
    if (phase == ivec2(0, 0)) return vec3(c, (h + v) * 0.5, d);
    if (phase == ivec2(1, 1)) return vec3(d, (h + v) * 0.5, c);
    if (phase.y == 0) return vec3(h, c, v);
    return vec3(v, c, h);
}

// Dieselben Näherungen wie in src/colormap.h
vec3 viridis(float t) {
    return vec3(0.2777273, 0.0054073, 0.3340998) + t * (vec3(0.1050930, 1.4046135, 1.3845902) + t * (vec3(-0.3308618, 0.2148476, 0.0950952)
        + t * (vec3(-4.6342305, -5.7991010, -19.3324410) + t * (vec3(6.2282699, 14.1799334, 56.6905526) + t * (vec3(4.7763850, -13.7451454, -65.3530326)
        + t * vec3(-5.4354559, 4.6458526, 26.3124352))))));
}

vec3 inferno(float t) {
    return vec3(0.0002189, 0.0016510, -0.0194809) + t * (vec3(0.1065134, 0.5639564, 3.9327124) + t * (vec3(11.6024931, -3.9728540, -15.9423941)
        + t * (vec3(-41.7039961, 17.4363989, 44.3541452) + t * (vec3(77.1629357, -33.4023589, -81.8073093) + t * (vec3(-71.3194282, 32.6260643, 73.2095199)
        + t * vec3(25.1311262, -12.2426690, -23.0703250))))));
}

vec4 imageColor() {
    vec2 p = view.xy + pixel * view.z;
    vec2 e = (p - excerpt.xy) / excerpt.z;
    // Unvollständige Blöcke am Bildrand fehlen im Ausschnitt, dort wird das letzte Pixel wiederholt.
    if (kind.z < 0.0 || any(lessThan(p, vec2(0.0))) || any(greaterThanEqual(p, image.xy)) || any(lessThan(e, vec2(0.0))) || any(greaterThanEqual(e, kind.xy + 2.0))) {
        return background;
    }
    vec3 c;
    if (image.w > 0.5) {
        vec2 f = e - 0.5;
        ivec2 i = ivec2(floor(f));
        f -= vec2(i);
        c = mix(mix(texel(i), texel(i + ivec2(1, 0)), f.x), mix(texel(i + ivec2(0, 1)), texel(i + ivec2(1, 1)), f.x), f.y);
    } else {
        c = texel(ivec2(floor(e)));
    }
    c *= excerpt.w;
    if (red.z > 0.5) {
        if (max(c.r, max(c.g, c.b)) >= 0.9995) {
            return vec4(1.0, 0.1, 0.1, 1.0);
        }
        if (max(c.r, max(c.g, c.b)) <= 0.00001) {
            return vec4(0.15, 0.35, 1.0, 1.0);
        }
    }
    if (tone.w > 0.5) c = vec3(dot(c, vec3(0.299, 0.587, 0.114)));
    c = pow(clamp((c - tone.x) * tone.y, 0.0, 1.0), vec3(tone.z));
    if (tone.w > 1.5) c = inferno(c.r);
    else if (tone.w > 0.5) c = viridis(c.r);
    return vec4(clamp(c, 0.0, 1.0), 1.0);
}

void main() {
    color = imageColor();
    if (cross.w < 0.5) return;
    const vec3 accent = vec3(1.0, 0.69, 0.19);
    vec2 d = abs(pixel - cross.xy);
    float nearest = min(d.x, d.y);
    if (cross.z > 1.0 && nearest < cross.z) color.rgb = mix(color.rgb, accent, 0.11);
    // Dunkler Rand, damit die Linien auf jedem Bild zu sehen sind
    if (nearest < 0.5) color.rgb = accent;
    else if (nearest < 1.5) color.rgb *= 0.5;
}
