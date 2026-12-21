
ByteAddressBuffer v : register(t0);
RWByteAddressBuffer v_1 : register(u1);
void main() {
  uint size = 16u;
  uint v_2 = 0u;
  v.GetDimensions(v_2);
  uint v_3 = max(((size / 16u) * 16u), 16u);
  uint v_4 = (0u + v_3);
  bool v_5 = (v_2 < select((v_4 < 0u), 4294967295u, v_4));
  v_1.Store4(0u, v.Load4(((0u + (select(v_5, 0u, 0u) * 1u)) + (min(0u, ((select(v_5, 16u, v_3) / 16u) - 1u)) * 16u))));
}

