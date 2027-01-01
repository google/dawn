#version 310 es


struct Inner {
  vec3 a;
  float b;
};

struct Outer {
  float c;
  uint tint_pad_0;
  uint tint_pad_1;
  uint tint_pad_2;
  Inner inner;
  Inner elements[2];
};

layout(binding = 0, std430)
buffer input_block_1_ssbo {
  Outer inner[];
} v;
layout(binding = 1, std430)
buffer output_block_1_ssbo {
  float inner;
} v_1;
float read_inner(Inner i) {
  return (i.a.x + i.b);
}
float read_outer(Outer o) {
  return ((o.c + read_inner(o.inner)) + o.elements[1].b);
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  uint v_2 = min(1u, (uint(v.inner.length()) - 1u));
  v_1.inner = read_outer(v.inner[v_2]);
}
