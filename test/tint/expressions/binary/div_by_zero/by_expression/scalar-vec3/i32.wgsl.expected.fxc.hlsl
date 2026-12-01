static const int tint_fxc_i32_min = (-2147483647 - 1);

int3 tint_div_v3i32(int3 lhs, int3 rhs) {
  return (lhs / ((((rhs == (int(0)).xxx) | ((lhs == (tint_fxc_i32_min).xxx) & (rhs == (int(-1)).xxx)))) ? ((int(1)).xxx) : (rhs)));
}

[numthreads(1, 1, 1)]
void f() {
  int a = int(4);
  int3 b = int3(int(0), int(2), int(0));
  int3 v = asint((asuint(b) + asuint(b)));
  int3 r = tint_div_v3i32(int3((a).xxx), v);
}

