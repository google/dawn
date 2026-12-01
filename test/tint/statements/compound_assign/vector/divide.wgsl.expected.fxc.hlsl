static const int tint_fxc_i32_min = (-2147483647 - 1);

RWByteAddressBuffer v : register(u0);
int4 tint_div_v4i32(int4 lhs, int4 rhs) {
  return (lhs / ((((rhs == (int(0)).xxxx) | ((lhs == (tint_fxc_i32_min).xxxx) & (rhs == (int(-1)).xxxx)))) ? ((int(1)).xxxx) : (rhs)));
}

[numthreads(1, 1, 1)]
void foo() {
  v.Store4(0u, asuint(tint_div_v4i32(asint(v.Load4(0u)), (int(2)).xxxx)));
}

