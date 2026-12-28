// Finds how things moved between two pictures of a game, and draws the picture halfway between them.
//
// 0. kKeep copies the game's picture, and counts for how many pictures a pixel has not changed. Around letters and numbers
//    of a game everything moves, so what stands still longer than the rest is most likely one of them.
// 1. kSmaller makes a brightness picture of half the size, again and again.
// 2. kMotion looks for motion, from the smallest pictures to larger ones. A cell of the picture halfway asks: which
//    motion v makes "before" at p - v/2 look like "after" at p + v/2? So every place halfway has an answer, without holes.
// 3. kSettle replaces a motion that nothing around it agrees with.
// 4. kBetween takes every pixel from both pictures along that motion.
//
// Motions are in pixels of the game's picture. These are fragment shaders, which every phone with OpenGL ES 3 has.
#pragma once

constexpr const char* kKeep = R"glsl(#version 300 es
precision highp float;
uniform sampler2D picture;  // of the game
uniform sampler2D kept;     // the one before it, as this shader left it
out vec4 color;
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec3 now = texelFetch(picture, at, 0).rgb;
    vec4 last = texelFetch(kept, at, 0);
    vec3 d = abs(now - last.rgb);
    color = vec4(now, max(d.r, max(d.g, d.b)) < 0.05 ? last.a + 1.0 / 12.0 : 0.0);
}
)glsl";

constexpr const char* kSmaller = R"glsl(#version 300 es
precision highp float;
uniform sampler2D picture;
uniform bool colors;
out vec4 light;
void main() {
    // The corner where four pixels meet, so the chip averages them.
    vec4 c = textureLod(picture, gl_FragCoord.xy * 2.0 / vec2(textureSize(picture, 0)), 0.0);
    light = vec4(colors ? dot(c.rgb, vec3(0.299, 0.587, 0.114)) : c.r);
}
)glsl";

constexpr const char* kMotion = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform sampler2D before, after;  // brightness, both of the same size
uniform sampler2D coarse;         // motion found in smaller pictures
uniform float unit;               // pixels of the game's picture in one pixel of these
uniform float cell;               // pixels of these pictures in one cell of motion
uniform int reach;                // how far to look around everywhere, for the smallest pictures
uniform float parent;             // pixels of the game's picture in one cell of "coarse", or 0 without
out vec2 motion;

const ivec2 kCross[5] = ivec2[5](ivec2(0), ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));

vec2 size;
vec2 place;
vec2 best;
float least;

float differs(vec2 v) {
    vec2 a = (place - v * 0.5) / size, b = (place + v * 0.5) / size, one = 1.0 / size;
    float sum = 0.0, seen = 0.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec2 o = vec2(x, y) * 2.0 * one, m = a + o, n = b + o;
        // Beyond the edge of a picture there is nothing to compare with.
        float inside = float(m == clamp(m, 0.0, 1.0) && n == clamp(n, 0.0, 1.0));
        sum += inside * abs(textureLod(before, m, 0.0).r - textureLod(after, n, 0.0).r);
        seen += inside;
    }
    return (sum + (9.0 - seen) * 0.06) / 9.0;
}

void attempt(vec2 v, float handicap) {
    float d = differs(v) + handicap;
    if (d < least) { least = d; best = v; }
}

void main() {
    size = vec2(textureSize(before, 0));
    place = gl_FragCoord.xy * cell;
    best = vec2(0.0);
    least = differs(best) - 0.002;
    if (reach > 0) {
        for (int y = -reach; y <= reach; y++) for (int x = -reach; x <= reach; x++) {
            attempt(vec2(x, y), 0.0004 * length(vec2(x, y)));
        }
    }
    if (parent > 0.0) {
        ivec2 last = textureSize(coarse, 0) - 1, at = ivec2(gl_FragCoord.xy * cell * unit / parent);
        for (int i = 0; i < 5; i++) {
            attempt(texelFetch(coarse, clamp(at + kCross[i], ivec2(0), last), 0).xy / unit, i == 0 ? 0.0 : 0.0005);
        }
    }
    for (float far = 1.0; far > 0.4; far *= 0.5) {
        vec2 middle = best;
        for (int i = 1; i < 5; i++) attempt(middle + far * vec2(kCross[i]), 0.0005);
        middle = best;
        for (int i = 1; i < 5; i++) attempt(middle + far * vec2(kCross[i]), 0.0005);
    }
    motion = best * unit;
}
)glsl";

constexpr const char* kSettle = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform sampler2D found;
out vec2 motion;
void main() {
    ivec2 last = textureSize(found, 0) - 1, at = ivec2(gl_FragCoord.xy);
    vec2 v[9];
    for (int i = 0; i < 9; i++) v[i] = texelFetch(found, clamp(at + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), last), 0).xy;
    float least = 1e9;
    for (int i = 0; i < 9; i++) {
        float sum = i == 4 ? -1.0 : 0.0;
        for (int j = 0; j < 9; j++) sum += distance(v[i], v[j]);
        if (sum < least) { least = sum; motion = v[i]; }
    }
}
)glsl";

constexpr const char* kBetween = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform sampler2D before, after;  // from kKeep
uniform sampler2D lightBefore, lightAfter;  // of half the size
uniform sampler2D motions;
uniform float cell;               // pixels of the game's picture in one cell of motion
out vec4 color;

vec2 size;
vec4 sum;

float light(sampler2D of, vec2 at) { return textureLod(of, at / size, 0.0).r; }

void add(vec2 v, float share) {
    vec2 a = gl_FragCoord.xy - v * 0.5, b = gl_FragCoord.xy + v * 0.5;
    vec4 from = textureLod(before, a / size, 0.0), to = textureLod(after, b / size, 0.0);
    // What comes in at an edge is only in one of them, and what is behind letters is not to be seen there either.
    bool hasFrom = a == clamp(a, vec2(0.0), size) && from.a < 0.9, hasTo = b == clamp(b, vec2(0.0), size) && to.a < 0.9;
    if (hasFrom != hasTo) {
        sum += vec4(hasFrom ? from.rgb : to.rgb, 1.0) * share * 0.1;
        return;
    }
    vec2 o = vec2(1.5, 0.5);
    float wrong = dot(abs(from.rgb - to.rgb), vec3(0.2)) + 0.2 * (abs(light(lightBefore, a + o) - light(lightAfter, b + o)) + abs(light(lightBefore, a - o) - light(lightAfter, b - o)));
    sum += vec4((from.rgb + to.rgb) * 0.5, 1.0) * (share * exp(-40.0 * wrong) + 1e-6);
}

void main() {
    size = vec2(textureSize(before, 0));
    // What stands still on the screen, such as the numbers of a game, stays sharp whatever moves behind it.
    vec4 here = texelFetch(after, ivec2(gl_FragCoord.xy), 0);
    if (here.a > 0.9) {
        color = vec4(here.rgb, 1.0);
        return;
    }
    sum = vec4(0.0);
    vec2 at = gl_FragCoord.xy / cell - 0.5;
    ivec2 last = textureSize(motions, 0) - 1, low = ivec2(floor(at));
    vec2 part = at - vec2(low), smoothly = vec2(0.0);
    for (int i = 0; i < 4; i++) {
        vec2 corner = vec2(i & 1, i >> 1), near = mix(1.0 - part, part, corner);
        vec2 v = texelFetch(motions, clamp(low + ivec2(corner), ivec2(0), last), 0).xy;
        smoothly += v * near.x * near.y;
        add(v, 0.1 + near.x * near.y);
        // From further away, for the edges of things.
        if (i == 0 || i == 3) add(texelFetch(motions, clamp(low + ivec2(corner * 5.0) - 2, ivec2(0), last), 0).xy, 0.3);
    }
    add(smoothly, 1.0);
    color = vec4(sum.rgb / sum.a, 1.0);
}
)glsl";
