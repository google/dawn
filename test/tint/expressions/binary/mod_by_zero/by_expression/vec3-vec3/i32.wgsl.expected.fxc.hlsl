static const int tint_fxc_i32_min = (-2147483647 - 1);

int3 tint_mod_v3i32(int3 lhs, int3 rhs) {
  int3 v = ((((rhs == (int(0)).xxx) | ((lhs == (tint_fxc_i32_min).xxx) & (rhs == (int(-1)).xxx)))) ? ((int(1)).xxx) : (rhs));
  return asint((asuint(lhs) - asuint(asint((asuint((lhs / v)) * asuint(v))))));
}

[numthreads(1, 1, 1)]
void f() {
  int3 a = int3(int(1), int(2), int(3));
  int3 b = int3(int(0), int(5), int(0));
  int3 r = tint_mod_v3i32(a, asint((asuint(b) + asuint(b))));
}

