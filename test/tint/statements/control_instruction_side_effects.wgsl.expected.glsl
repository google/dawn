#version 310 es

bool g = false;
layout(binding = 0, std430)
buffer out_block_1_ssbo {
  uint inner;
} v;
bool side_effect() {
  g = true;
  return true;
}
bool f(bool cond) {
  bool v_1 = g;
  bool v_2 = false;
  if (cond) {
    v_2 = side_effect();
  } else {
    v_2 = false;
  }
  return (v_1 == v_2);
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  v.inner = mix(1u, 2u, f(true));
}
