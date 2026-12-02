R"(
uniform sampler2D atlas;
uniform bool colored;
uniform int effect;

in vec2 glyph_uv;
flat in vec4 glyph_color;
flat in vec2 effect_bounds;
layout(location = 0, index = 0) out vec4 frag_color;
layout(location = 0, index = 1) out vec4 frag_coverage;

void main() {
    vec4 sample_color = texture(atlas, glyph_uv);
    float opacity = glyph_color.a;
    float x = gl_FragCoord.x;
    if (effect == 1) {
        opacity *= effect_bounds.y > effect_bounds.x
            ? 1.0 - smoothstep(effect_bounds.x, effect_bounds.y, x)
            : float(x < effect_bounds.x);
    } else if (effect == 2) {
        opacity *= float(x >= effect_bounds.x && x <= effect_bounds.y);
    }
    if (colored) {
        frag_color = sample_color * opacity;
        frag_coverage = vec4(sample_color.a * opacity);
    } else {
        frag_color = glyph_color;
        frag_coverage = sample_color * opacity;
    }
}
)"
