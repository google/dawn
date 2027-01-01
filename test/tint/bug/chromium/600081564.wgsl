// flags: --polyfill-storage-aggregate-load

struct Inner {
  a : vec3f,
  b : f32,
}

struct Outer {
  c : f32,
  inner : Inner,
  elements : array<Inner, 2>,
}

@group(0) @binding(0) var<storage, read> input : array<Outer>;
@group(0) @binding(1) var<storage, read_write> output : f32;

fn read_inner(i : Inner) -> f32 {
  return i.a.x + i.b;
}

fn read_outer(o : Outer) -> f32 {
  return o.c + read_inner(o.inner) + o.elements[1].b;
}

@compute @workgroup_size(1)
fn main() {
  output = read_outer(input[1]);
}
