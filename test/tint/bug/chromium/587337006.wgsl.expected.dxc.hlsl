
cbuffer cbuffer_tint_immediate_data : register(b0) {
  uint4 tint_immediate_data[1];
};
void main_inner(uint3 n) {
  int i = int(0);
  bool3 v = (true).xxx;
  bool3 v_1 = bool3((all(v)).xxx);
  uint v_2 = uint(i);
  bool b = !(select((v_2 == 2u), v_1.z, select((v_2 == 1u), v_1.y, v_1.x)));
  switch(i) {
    default:
    {
      break;
    }
  }
}

[numthreads(1, 1, 1)]
void main() {
  main_inner(uint3(tint_immediate_data[0u].x, tint_immediate_data[0u].y, tint_immediate_data[0u].z));
}

