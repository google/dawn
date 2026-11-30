// flags: --polyfill-bool-vec-dynamic-load

@group(0) @binding(0) var<storage, read> input : array<u32, 4>;
@group(0) @binding(1) var<storage, read_write> output : array<u32, 4>;

@compute @workgroup_size(4)
fn main(@builtin(local_invocation_index) lane : u32) {
    var v = vec4<bool>(true, false, false, true);
    output[lane] = select(0u, 1u, v[input[lane]]);
}
