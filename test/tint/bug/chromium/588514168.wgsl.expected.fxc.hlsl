struct main_inputs {
  uint lane : SV_GroupIndex;
};


ByteAddressBuffer input : register(t0);
RWByteAddressBuffer output : register(u1);
void main_inner(uint lane) {
  bool4 v = bool4(true, false, false, true);
  uint v_1 = min(input.Load((0u + (lane * 4u))), 3u);
  bool4 v_2 = v;
  output.Store((0u + (lane * 4u)), (((((v_1 == 3u)) ? (v_2.w) : ((((v_1 == 2u)) ? (v_2.z) : ((((v_1 == 1u)) ? (v_2.y) : (v_2.x))))))) ? (1u) : (0u)));
}

[numthreads(4, 1, 1)]
void main(main_inputs inputs) {
  main_inner(inputs.lane);
}

