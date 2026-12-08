// Snow in the wind's eddies (renderer::snow_eddies): each flake's place and
// speed kept (two vec4 a flake: place, w 1 once made; speed), moved each
// frame by the air where it is. The air: the weather's wind in gusts that
// travel with it, and eddies of some 8 m and 2 m (eddy_noise: the curl of
// noises, so the air neither gathers nor thins and the flakes do not
// clump), carried by the wind and slowly changing; each flake catches up
// with it at its own pace and tumbles a little on its own. The box round
// the eye wraps as it moves, as for the flakes made from the clock.

struct Flow {
    eye: vec4<f32>,      // xyz the eye, w the step (s)
    wind: vec4<f32>,     // xyz the wind (m/s), w the clock (s)
    box: vec4<f32>,      // xyz half the box, w the flakes' count
    shift: vec4<f32>,    // xyz how far the scene's origin moved since the last step
    large: vec4<f32>,    // xyz where the large eddies are carried to (m), w their speed (m/s)
    small: vec4<f32>,    // the small ones'
    gusts: vec4<f32>,    // xyz the gusts', w how strong (0..1)
    origin: vec4<f32>,   // xyz the scene's origin in the world, within 64 m
};
@group(0) @binding(0) var<uniform> f: Flow;
@group(0) @binding(1) var<storage, read_write> flakes: array<vec4<f32>>;
@group(0) @binding(2) var noise: texture_3d<f32>;
@group(0) @binding(3) var noise_sampler: sampler;

// The same as the drawing's (weather_particles.wgsl): a flake's own numbers.
fn hash(n: u32) -> vec4<f32> {
    var x = n * 747796405u + 2891336453u;
    var r: vec4<f32>;
    for (var k = 0u; k < 4u; k = k + 1u) {
        x = (x ^ (x >> 16u)) * 2246822519u;
        x = (x ^ (x >> 13u)) * 3266489917u;
        x = x ^ (x >> 16u);
        r[k] = f32(x & 0xFFFFFFu) / 16777216.0;
    }
    return r;
}

// The noise's eddies are stored at 1/2.5 (8 bits, -1..1): their mean square 1 back.
const eddy_scale: f32 = 2.5;

@compute @workgroup_size(64)
fn cs_main(@builtin(global_invocation_id) id: vec3<u32>) {
    let i = id.x;
    if (i >= u32(f.box.w)) {
        return;
    }
    let h = hash(i);
    let h2 = hash(i + 7919u);
    let box = f.box.xyz * 2.0;
    let fall = 0.7 + 0.7 * h.w;
    var place = flakes[2u * i];
    var speed = flakes[2u * i + 1u].xyz;
    if (place.w < 0.5) {
        // New: anywhere in the box, already with the wind.
        place = vec4<f32>(f.eye.xyz + (h.xyz - vec3<f32>(0.5)) * box, 1.0);
        speed = f.wind.xyz - vec3<f32>(0.0, fall, 0.0);
    }
    var p = place.xyz - f.shift.xyz;
    let dt = f.eye.w;

    // The air here: the noise where this place is in the world.
    let world = p + f.origin.xyz;
    let large = textureSampleLevel(noise, noise_sampler, (world - f.large.xyz) / 32.0, 0.0).xyz * eddy_scale;
    let small = textureSampleLevel(noise, noise_sampler, (world - f.small.xyz) / 8.0 + vec3<f32>(0.37, 0.71, 0.13), 0.0).xyz * eddy_scale;
    let gust = textureSampleLevel(noise, noise_sampler, (world - f.gusts.xyz) / 64.0 + vec3<f32>(0.5, 0.25, 0.75), 0.0).w;
    let air = f.wind.xyz * (1.0 + f.gusts.w * gust) + large * f.large.w + small * f.small.w;

    // Its own tumbling (as the flakes made from the clock), a little.
    let t = f.wind.w;
    let ph = h2.xyz * 6.2831853;
    let wx = 0.9 + h2.w;
    let wz = 0.7 + h2.w * 0.8;
    let sway = (0.25 + 0.3 * h2.z) * 0.6;
    let tumble = vec3<f32>(cos(t * wx + ph.x) * wx, 0.0, -sin(t * wz + ph.y) * wz) * sway;

    // Catching up with the air: a light flake fast, a heavier one slower.
    let wanted = air + tumble - vec3<f32>(0.0, fall, 0.0);
    let pace = 0.15 + 0.3 * h2.x;
    speed = speed + (wanted - speed) * (1.0 - exp(-dt / pace));
    p = p + speed * dt;

    // Out of the box: in again on its other side.
    p = f.eye.xyz + (fract((p - f.eye.xyz) / box + vec3<f32>(0.5)) - vec3<f32>(0.5)) * box;
    flakes[2u * i] = vec4<f32>(p, 1.0);
    flakes[2u * i + 1u] = vec4<f32>(speed, 0.0);
}
