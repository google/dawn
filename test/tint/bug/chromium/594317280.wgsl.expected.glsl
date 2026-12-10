#version 310 es
precision highp float;
precision highp int;

layout(location = 0) out vec4 main_loc0_Output;
vec4 main_inner(vec4 pos) {
  bool c = (pos.w != 0.0f);
  bvec2 v = bvec2((pos.x != 0.0f));
  bvec2 v_1 = bvec2((pos.y != 0.0f), true);
  bvec2 b = mix(v, v_1, bvec2(c));
  float v_2 = float(b.x);
  return vec4(v_2, float(b.y), 0.0f, 1.0f);
}
void main() {
  main_loc0_Output = main_inner(gl_FragCoord);
}
