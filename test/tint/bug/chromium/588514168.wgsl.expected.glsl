#version 310 es

layout(binding = 0, std430)
buffer input_block_1_ssbo {
  uint inner[4];
} v_1;
layout(binding = 1, std430)
buffer output_block_1_ssbo {
  uint inner[4];
} v_2;
void main_inner(uint lane) {
  bvec4 v = bvec4(true, false, false, true);
  uint v_3 = min(v_1.inner[lane], 3u);
  bvec4 v_4 = v;
  v_2.inner[lane] = mix(0u, 1u, mix(mix(mix(v_4.x, v_4.y, (v_3 == 1u)), v_4.z, (v_3 == 2u)), v_4.w, (v_3 == 3u)));
}
layout(local_size_x = 4, local_size_y = 1, local_size_z = 1) in;
void main() {
  main_inner(gl_LocalInvocationIndex);
}
