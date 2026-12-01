static const int tint_fxc_i32_min = (-2147483647 - 1);

int tint_div_i32(int lhs, int rhs) {
  return (lhs / ((((rhs == int(0)) | ((lhs == tint_fxc_i32_min) & (rhs == int(-1))))) ? (int(1)) : (rhs)));
}

[numthreads(1, 1, 1)]
void f() {
  int a = int(1);
  int b = int(0);
  int r = tint_div_i32(a, asint((asuint(b) + asuint(b))));
}

