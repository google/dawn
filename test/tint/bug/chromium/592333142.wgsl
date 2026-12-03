// flags: --polyfill-pow

@compute @workgroup_size(1)
fn main() {
    let zero = 0i;
    let p = pow(f32(zero), f32(zero));
    let q = pow(f32(zero), 2.0);
    let m = step(p, q);
}
