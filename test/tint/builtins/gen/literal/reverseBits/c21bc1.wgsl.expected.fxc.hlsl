//
// fragment_main
//
static const int tint_fxc_i32_min = (-2147483647 - 1);

RWByteAddressBuffer prevent_dce : register(u0);
int3 reverseBits_c21bc1() {
  int3 res = (tint_fxc_i32_min).xxx;
  return res;
}

void fragment_main() {
  prevent_dce.Store3(0u, asuint(reverseBits_c21bc1()));
}

//
// compute_main
//
static const int tint_fxc_i32_min = (-2147483647 - 1);

RWByteAddressBuffer prevent_dce : register(u0);
int3 reverseBits_c21bc1() {
  int3 res = (tint_fxc_i32_min).xxx;
  return res;
}

[numthreads(1, 1, 1)]
void compute_main() {
  prevent_dce.Store3(0u, asuint(reverseBits_c21bc1()));
}

//
// vertex_main
//
static const int tint_fxc_i32_min = (-2147483647 - 1);
struct VertexOutput {
  float4 pos;
  int3 prevent_dce;
};

struct vertex_main_outputs {
  nointerpolation int3 VertexOutput_prevent_dce : TEXCOORD0;
  float4 VertexOutput_pos : SV_Position;
};


int3 reverseBits_c21bc1() {
  int3 res = (tint_fxc_i32_min).xxx;
  return res;
}

VertexOutput vertex_main_inner() {
  VertexOutput v = (VertexOutput)0;
  v.pos = (0.0f).xxxx;
  v.prevent_dce = reverseBits_c21bc1();
  VertexOutput v_1 = v;
  return v_1;
}

vertex_main_outputs vertex_main() {
  VertexOutput v_2 = vertex_main_inner();
  vertex_main_outputs v_3 = {v_2.prevent_dce, v_2.pos};
  return v_3;
}

