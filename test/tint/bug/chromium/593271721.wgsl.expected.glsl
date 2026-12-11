#version 310 es

layout(binding = 0, std430)
buffer out_block_1_ssbo {
  float inner[];
} v;
layout(location = 0) uniform uint tint_immediates[1];
uint tint_mod_u32(uint lhs, uint rhs) {
  uint v_1 = mix(rhs, 1u, (rhs == 0u));
  return (lhs - ((lhs / v_1) * v_1));
}
float pick(vec4 a[64], uint k) {
  float v_2 = a[tint_mod_u32((k + 1u), 64u)].w;
  return (v_2 + a[tint_mod_u32(k, 64u)].w);
}
void main_inner(uint li) {
  float acc = 0.0f;
  vec4 t[64] = vec4[64](vec4(0.0f, 1.0f, 2.0f, 0.0f), vec4(1.0f, 1.0f, 2.0f, 0.5f), vec4(2.0f, 1.0f, 2.0f, 1.0f), vec4(3.0f, 1.0f, 2.0f, 1.5f), vec4(4.0f, 1.0f, 2.0f, 2.0f), vec4(5.0f, 1.0f, 2.0f, 2.5f), vec4(6.0f, 1.0f, 2.0f, 3.0f), vec4(7.0f, 1.0f, 2.0f, 3.5f), vec4(8.0f, 1.0f, 2.0f, 4.0f), vec4(9.0f, 1.0f, 2.0f, 4.5f), vec4(10.0f, 1.0f, 2.0f, 5.0f), vec4(11.0f, 1.0f, 2.0f, 5.5f), vec4(12.0f, 1.0f, 2.0f, 6.0f), vec4(13.0f, 1.0f, 2.0f, 6.5f), vec4(14.0f, 1.0f, 2.0f, 7.0f), vec4(15.0f, 1.0f, 2.0f, 7.5f), vec4(16.0f, 1.0f, 2.0f, 8.0f), vec4(17.0f, 1.0f, 2.0f, 8.5f), vec4(18.0f, 1.0f, 2.0f, 9.0f), vec4(19.0f, 1.0f, 2.0f, 9.5f), vec4(20.0f, 1.0f, 2.0f, 10.0f), vec4(21.0f, 1.0f, 2.0f, 10.5f), vec4(22.0f, 1.0f, 2.0f, 11.0f), vec4(23.0f, 1.0f, 2.0f, 11.5f), vec4(24.0f, 1.0f, 2.0f, 12.0f), vec4(25.0f, 1.0f, 2.0f, 12.5f), vec4(26.0f, 1.0f, 2.0f, 13.0f), vec4(27.0f, 1.0f, 2.0f, 13.5f), vec4(28.0f, 1.0f, 2.0f, 14.0f), vec4(29.0f, 1.0f, 2.0f, 14.5f), vec4(30.0f, 1.0f, 2.0f, 15.0f), vec4(31.0f, 1.0f, 2.0f, 15.5f), vec4(32.0f, 1.0f, 2.0f, 16.0f), vec4(33.0f, 1.0f, 2.0f, 16.5f), vec4(34.0f, 1.0f, 2.0f, 17.0f), vec4(35.0f, 1.0f, 2.0f, 17.5f), vec4(36.0f, 1.0f, 2.0f, 18.0f), vec4(37.0f, 1.0f, 2.0f, 18.5f), vec4(38.0f, 1.0f, 2.0f, 19.0f), vec4(39.0f, 1.0f, 2.0f, 19.5f), vec4(40.0f, 1.0f, 2.0f, 20.0f), vec4(41.0f, 1.0f, 2.0f, 20.5f), vec4(42.0f, 1.0f, 2.0f, 21.0f), vec4(43.0f, 1.0f, 2.0f, 21.5f), vec4(44.0f, 1.0f, 2.0f, 22.0f), vec4(45.0f, 1.0f, 2.0f, 22.5f), vec4(46.0f, 1.0f, 2.0f, 23.0f), vec4(47.0f, 1.0f, 2.0f, 23.5f), vec4(48.0f, 1.0f, 2.0f, 24.0f), vec4(49.0f, 1.0f, 2.0f, 24.5f), vec4(50.0f, 1.0f, 2.0f, 25.0f), vec4(51.0f, 1.0f, 2.0f, 25.5f), vec4(52.0f, 1.0f, 2.0f, 26.0f), vec4(53.0f, 1.0f, 2.0f, 26.5f), vec4(54.0f, 1.0f, 2.0f, 27.0f), vec4(55.0f, 1.0f, 2.0f, 27.5f), vec4(56.0f, 1.0f, 2.0f, 28.0f), vec4(57.0f, 1.0f, 2.0f, 28.5f), vec4(58.0f, 1.0f, 2.0f, 29.0f), vec4(59.0f, 1.0f, 2.0f, 29.5f), vec4(60.0f, 1.0f, 2.0f, 30.0f), vec4(61.0f, 1.0f, 2.0f, 30.5f), vec4(62.0f, 1.0f, 2.0f, 31.0f), vec4(63.0f, 1.0f, 2.0f, 31.5f));
  float v_3 = acc;
  acc = (v_3 + pick(t, li));
  {
    uint j = 0u;
    while(true) {
      if ((j < 4u)) {
      } else {
        break;
      }
      uint v_4 = tint_mod_u32(((j * 5u) + li), 64u);
      uint v_5 = tint_mod_u32((j + li), 64u);
      t[v_4] = t[v_5];
      {
        j = (j + 1u);
      }
    }
  }
  acc = (acc + t[63u].w);
  uint v_6 = min(li, (uint(v.inner.length()) - 1u));
  v.inner[v_6] = acc;
}
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
void main() {
  if ((tint_immediates[0u] != 0u)) {
    return;
  }
  main_inner(gl_LocalInvocationIndex);
}
