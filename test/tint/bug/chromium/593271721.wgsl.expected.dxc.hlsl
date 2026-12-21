struct main_inputs {
  uint li : SV_GroupIndex;
};


RWByteAddressBuffer v : register(u0);
float pick(float4 a[64], uint k) {
  return (a[((k + 1u) % 64u)].w + a[(k % 64u)].w);
}

void main_inner(uint li) {
  float acc = 0.0f;
  float4 t[64] = {float4(0.0f, 1.0f, 2.0f, 0.0f), float4(1.0f, 1.0f, 2.0f, 0.5f), float4(2.0f, 1.0f, 2.0f, 1.0f), float4(3.0f, 1.0f, 2.0f, 1.5f), float4(4.0f, 1.0f, 2.0f, 2.0f), float4(5.0f, 1.0f, 2.0f, 2.5f), float4(6.0f, 1.0f, 2.0f, 3.0f), float4(7.0f, 1.0f, 2.0f, 3.5f), float4(8.0f, 1.0f, 2.0f, 4.0f), float4(9.0f, 1.0f, 2.0f, 4.5f), float4(10.0f, 1.0f, 2.0f, 5.0f), float4(11.0f, 1.0f, 2.0f, 5.5f), float4(12.0f, 1.0f, 2.0f, 6.0f), float4(13.0f, 1.0f, 2.0f, 6.5f), float4(14.0f, 1.0f, 2.0f, 7.0f), float4(15.0f, 1.0f, 2.0f, 7.5f), float4(16.0f, 1.0f, 2.0f, 8.0f), float4(17.0f, 1.0f, 2.0f, 8.5f), float4(18.0f, 1.0f, 2.0f, 9.0f), float4(19.0f, 1.0f, 2.0f, 9.5f), float4(20.0f, 1.0f, 2.0f, 10.0f), float4(21.0f, 1.0f, 2.0f, 10.5f), float4(22.0f, 1.0f, 2.0f, 11.0f), float4(23.0f, 1.0f, 2.0f, 11.5f), float4(24.0f, 1.0f, 2.0f, 12.0f), float4(25.0f, 1.0f, 2.0f, 12.5f), float4(26.0f, 1.0f, 2.0f, 13.0f), float4(27.0f, 1.0f, 2.0f, 13.5f), float4(28.0f, 1.0f, 2.0f, 14.0f), float4(29.0f, 1.0f, 2.0f, 14.5f), float4(30.0f, 1.0f, 2.0f, 15.0f), float4(31.0f, 1.0f, 2.0f, 15.5f), float4(32.0f, 1.0f, 2.0f, 16.0f), float4(33.0f, 1.0f, 2.0f, 16.5f), float4(34.0f, 1.0f, 2.0f, 17.0f), float4(35.0f, 1.0f, 2.0f, 17.5f), float4(36.0f, 1.0f, 2.0f, 18.0f), float4(37.0f, 1.0f, 2.0f, 18.5f), float4(38.0f, 1.0f, 2.0f, 19.0f), float4(39.0f, 1.0f, 2.0f, 19.5f), float4(40.0f, 1.0f, 2.0f, 20.0f), float4(41.0f, 1.0f, 2.0f, 20.5f), float4(42.0f, 1.0f, 2.0f, 21.0f), float4(43.0f, 1.0f, 2.0f, 21.5f), float4(44.0f, 1.0f, 2.0f, 22.0f), float4(45.0f, 1.0f, 2.0f, 22.5f), float4(46.0f, 1.0f, 2.0f, 23.0f), float4(47.0f, 1.0f, 2.0f, 23.5f), float4(48.0f, 1.0f, 2.0f, 24.0f), float4(49.0f, 1.0f, 2.0f, 24.5f), float4(50.0f, 1.0f, 2.0f, 25.0f), float4(51.0f, 1.0f, 2.0f, 25.5f), float4(52.0f, 1.0f, 2.0f, 26.0f), float4(53.0f, 1.0f, 2.0f, 26.5f), float4(54.0f, 1.0f, 2.0f, 27.0f), float4(55.0f, 1.0f, 2.0f, 27.5f), float4(56.0f, 1.0f, 2.0f, 28.0f), float4(57.0f, 1.0f, 2.0f, 28.5f), float4(58.0f, 1.0f, 2.0f, 29.0f), float4(59.0f, 1.0f, 2.0f, 29.5f), float4(60.0f, 1.0f, 2.0f, 30.0f), float4(61.0f, 1.0f, 2.0f, 30.5f), float4(62.0f, 1.0f, 2.0f, 31.0f), float4(63.0f, 1.0f, 2.0f, 31.5f)};
  float v_1 = acc;
  float4 v_2[64] = t;
  acc = (v_1 + pick(v_2, li));
  {
    uint j = 0u;
    while(true) {
      if ((j < 4u)) {
      } else {
        break;
      }
      uint v_3 = (((j * 5u) + li) % 64u);
      uint v_4 = ((j + li) % 64u);
      t[v_3] = t[v_4];
      j = (j + 1u);
    }
  }
  acc = (acc + t[63u].w);
  uint v_5 = 0u;
  v.GetDimensions(v_5);
  v.Store((0u + (min(li, ((v_5 / 4u) - 1u)) * 4u)), asuint(acc));
}

[numthreads(64, 1, 1)]
void main(main_inputs inputs) {
  main_inner(inputs.li);
}

