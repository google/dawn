var<private> g : bool = false;

@group(0) @binding(0) var<storage, read_write> out : u32;

fn side_effect() -> bool {
  g = true;
  return true;
}

fn f(cond : bool) -> bool {
  // WGSL evaluates LHS (`g` == false) before RHS (`cond && side_effect()`,
  // which sets `g = true` and returns true), so `f(true)` MUST return `false`.
  return g == (cond && side_effect());
}

@compute @workgroup_size(1)
fn main() {
  // Writes 1u when `f(true) == false` (correct), 2u when `f(true) == true` (bug).
  out = select(1u, 2u, f(true));
}
