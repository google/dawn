var<private> g : bool = false;

@group(0) @binding(0) var<storage, read_write> out : u32;

fn side_effect() -> bool {
  g = true;
  return true;
}

fn f(cond : bool) -> bool {
  return (g == (cond && side_effect()));
}

@compute @workgroup_size(1)
fn main() {
  out = select(1u, 2u, f(true));
}
