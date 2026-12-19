// flags: --wrap-large-array-variables

@group(0) @binding(0) var<storage, read_write> out : array<u32>;

@compute @workgroup_size(64)
fn main(@builtin(local_invocation_index) li : u32) {
  var a : array<u32, 64>;
  a[li] = li + 1;
  var b = a;
  a = b;
  out[li] = a[li] + b[(li + 1) % 64];
}
