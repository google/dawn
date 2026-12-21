
ByteAddressBuffer v : register(t0);
RWByteAddressBuffer v_1 : register(u1);
void main() {
  uint size = 16u;
  uint v_2 = 0u;
  v.GetDimensions(v_2);
  uint v_3 = v_2;
  uint v_4 = max(((size / 16u) * 16u), 16u);
  uint v_5 = (0u + v_4);
  bool v_6 = (v_3 < (((v_5 < 0u)) ? (4294967295u) : (v_5)));
  uint v_7 = ((v_6) ? (0u) : (0u));
  v_1.Store4(0u, v.Load4(((0u + (v_7 * 1u)) + (min(0u, ((((v_6) ? (16u) : (v_4)) / 16u) - 1u)) * 16u))));
}

