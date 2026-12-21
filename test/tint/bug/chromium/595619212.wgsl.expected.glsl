#version 310 es


struct tint_array_wrapper {
  uint inner[64];
};

layout(binding = 0, std430)
buffer out_block_1_ssbo {
  uint inner[];
} v;
void main_inner(uint li) {
  tint_array_wrapper a = tint_array_wrapper(uint[64](0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u));
  a.inner[li] = (li + 1u);
  tint_array_wrapper b;
  b.inner = a.inner;
  a.inner = b.inner;
  uint v_1 = min(li, (uint(v.inner.length()) - 1u));
  v.inner[v_1] = (a.inner[li] + b.inner[((li + 1u) % 64u)]);
}
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
void main() {
  main_inner(gl_LocalInvocationIndex);
}
