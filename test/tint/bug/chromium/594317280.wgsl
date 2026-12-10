// flags: --polyfill-bool-vec-construct

@fragment
fn main(@builtin(position) pos : vec4f) -> @location(0) vec4f {
    let c = pos.w != 0.0;
    let b = select(vec2<bool>(pos.x != 0.0), vec2<bool>(pos.y != 0.0, true), c);
    return vec4f(f32(b.x), f32(b.y), 0.0, 1.0);
}
