#version 310 es


struct tint_array_wrapper {
  uint inner[64];
};

layout(binding = 0, std430)
buffer out_block_1_ssbo {
  uint inner[];
} v;
uint tint_mod_u32(uint lhs, uint rhs) {
  uint v_1 = mix(rhs, 1u, (rhs == 0u));
  return (lhs - ((lhs / v_1) * v_1));
}
void main_inner(uint li) {
  tint_array_wrapper a = tint_array_wrapper(uint[64](0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u));
  a.inner[li] = (li + 1u);
  tint_array_wrapper b;
  b.inner = a.inner;
  a.inner = b.inner;
  uint v_2 = min(li, (uint(v.inner.length()) - 1u));
  uint v_3 = a.inner[li];
  uint v_4 = tint_mod_u32((li + 1u), 64u);
  v.inner[v_2] = (v_3 + b.inner[v_4]);
}
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
void main() {
  main_inner(gl_LocalInvocationIndex);
}
