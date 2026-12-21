struct main_inputs {
  uint li : SV_GroupIndex;
};


RWByteAddressBuffer v : register(u0);
void main_inner(uint li) {
  uint a[64] = (uint[64])0;
  a[li] = (li + 1u);
  uint b[64] = a;
  uint v_1[64] = b;
  a = v_1;
  uint v_2 = 0u;
  v.GetDimensions(v_2);
  v.Store((0u + (min(li, ((v_2 / 4u) - 1u)) * 4u)), (a[li] + b[((li + 1u) % 64u)]));
}

[numthreads(64, 1, 1)]
void main(main_inputs inputs) {
  main_inner(inputs.li);
}

