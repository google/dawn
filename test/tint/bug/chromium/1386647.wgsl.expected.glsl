#version 310 es

void f_inner(uvec3 v) {
  uint l = (v.x << ((v.y % 1u) & 31u));
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  f_inner(gl_GlobalInvocationID);
}
