struct main_outputs {
  float4 tint_symbol : SV_Target0;
};

struct main_inputs {
  float4 pos : SV_Position;
};


float4 main_inner(float4 pos) {
  bool c = (pos.w != 0.0f);
  bool2 v = bool2(((pos.x != 0.0f)).xx);
  bool2 b = ((c) ? (bool2((pos.y != 0.0f), true)) : (v));
  float v_1 = float(b.x);
  return float4(v_1, float(b.y), 0.0f, 1.0f);
}

main_outputs main(main_inputs inputs) {
  main_outputs v_2 = {main_inner(float4(inputs.pos.xyz, (1.0f / inputs.pos.w)))};
  return v_2;
}

