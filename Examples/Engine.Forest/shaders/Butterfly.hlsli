// The same closed form supplies the current and previous positions. Scrubbing
// the camera, pausing and replaying a fixed tick require no animation history.
float3 Flight(float3 local, float seed, uint kind, float seconds)
{
    // Alternate slow turns over the flowers with faster gliding traversals.
    // Warp the clock smoothly, keeping a positive speed through every turn.
    float time = seconds * (1.3 + .75 * seed) + 32 * seed;
    float phase = time - .33 * sin(2 * time);
    float2 orbit = float2(cos(phase), sin(phase));
    float2 major = float2(cos(seed * 19), sin(seed * 19));
    float2 minor = float2(-major.y, major.x);
    float radius = .72 + .28 * sin(.56 * time);
    float2 offset = major * (radius * orbit.x) + minor * (.37 * orbit.y);
    float2 tangent = major * (.157 * cos(.56 * time) * orbit.x - radius * orbit.y * (1 - .66 * cos(2 * time)))
                   + minor * (.37 * orbit.x * (1 - .66 * cos(2 * time)));
    float glide = smoothstep(1.02, 1.49, dot(tangent, tangent));
    // The downstroke takes more of each cycle. Flexible hindwings lag the
    // forewings slightly and the tips curve inward near the top of the clap.
    float beat = seconds * (60 + 13 * seed) + seed * 63 + .6 * sin(time * 2);
    beat -= .31 * (1 - cos(beat));
    float stroke = cos(beat);
    if (kind != 18)
    {
        float reach = abs(local.x);
        float hinge = .003;
        float curl = saturate(reach * 22);
        float angle = .31 + (1 - glide) * (1.08 * cos(beat - (kind == 20 ? .19 : 0)) + .15 * curl);
        float span = max(0, reach - hinge);
        local.xy = float2(sign(local.x) * (hinge + span * cos(angle) - local.y * sin(angle)),
                           span * sin(angle) + local.y * cos(angle));
    }

    // Roll into the bend. The body rises on the downstroke and accelerates
    // forward at the top of the upstroke. Dimensions are in metres.
    float bank = -.52 * orbit.x * orbit.x - .14;
    float pitch = .17 + .13 * stroke * (1 - glide) + .18 * cos(phase * 2 + seed * 8);
    float3 forward = normalize(float3(tangent.x, pitch * length(tangent), tangent.y));
    float3 side = normalize(float3(forward.z, 0, -forward.x));
    float3 up = cross(forward, side);
    float lift = .19 * sin(phase * 2 + seed * 8) + .12 * cos(time * .71) - .008 * stroke * (1 - glide);
    float3 center = float3(offset.x, lift, offset.y) + forward * (.007 * sin(beat) * (1 - glide));
    return center + forward * local.z + side * (local.x * cos(bank) + local.y * sin(bank))
                + up * (local.y * cos(bank) - local.x * sin(bank));
}
