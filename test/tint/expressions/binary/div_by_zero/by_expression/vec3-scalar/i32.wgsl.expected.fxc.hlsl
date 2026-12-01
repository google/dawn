static const int tint_fxc_i32_min = (-2147483647 - 1);

int3 tint_div_v3i32(int3 lhs, int3 rhs) {
  return (lhs / ((((rhs == (int(0)).xxx) | ((lhs == (tint_fxc_i32_min).xxx) & (rhs == (int(-1)).xxx)))) ? ((int(1)).xxx) : (rhs)));
}

[numthreads(1, 1, 1)]
void f() {
  int3 a = int3(int(1), int(2), int(3));
  int b = int(0);
  int3 v = a;
  int3 r = tint_div_v3i32(v, int3((asint((asuint(b) + asuint(b)))).xxx));
}

