struct main_inputs {
  uint li : SV_GroupIndex;
};


RWByteAddressBuffer v : register(u0);
uint tint_mod_u32(uint lhs, uint rhs) {
  uint v_1 = (((rhs == 0u)) ? (1u) : (rhs));
  return (lhs - ((lhs / v_1) * v_1));
}

void main_inner(uint li) {
  uint a[64] = (uint[64])0;
  a[li] = (li + 1u);
  uint b[64] = a;
  uint v_2[64] = b;
  a = v_2;
  uint v_3 = 0u;
  v.GetDimensions(v_3);
  uint v_4 = (min(li, ((v_3 / 4u) - 1u)) * 4u);
  uint v_5 = a[li];
  uint v_6 = tint_mod_u32((li + 1u), 64u);
  v.Store((0u + v_4), (v_5 + b[v_6]));
}

[numthreads(64, 1, 1)]
void main(main_inputs inputs) {
  main_inner(inputs.li);
}

