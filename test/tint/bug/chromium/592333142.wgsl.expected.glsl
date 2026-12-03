#version 310 es

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  int zero = 0;
  float v = float(zero);
  bool v_1 = (v <= 0.0f);
  float p = mix(exp2((float(zero) * log2(mix(v, 1.0f, v_1)))), 0.0f, v_1);
  float v_2 = float(zero);
  bool v_3 = (v_2 <= 0.0f);
  float q = mix(exp2((2.0f * log2(mix(v_2, 1.0f, v_3)))), 0.0f, v_3);
  float m = step(p, q);
}
