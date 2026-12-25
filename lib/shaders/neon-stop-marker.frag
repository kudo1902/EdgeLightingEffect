precision highp float;

// Debug: a filled disc in uMarkerColor with a thin white ring, at each colour stop
// on the perimeter (DebugConfig::showColorStops).
//
// vPos is in disc space: the quad is [-1, +1] and the model matrix scales it.

in vec2 vPos;
out vec4 fragColor;

uniform vec4 uMarkerColor;

void main() {
    float d = length(vPos);
    if (d > 1.0) discard;

    // 0.0-0.85 -> solid stop colour
    // 0.85-0.95 -> white ring
    // 0.95-1.0 -> alpha fade to zero (anti-alias)
    float ring  = smoothstep(0.85, 0.9, d);
    float alpha = 1.0 - smoothstep(0.95, 1.0, d);
    vec3  rgb   = mix(uMarkerColor.rgb, vec3(1.0), ring);
    fragColor = vec4(rgb, alpha);
}
