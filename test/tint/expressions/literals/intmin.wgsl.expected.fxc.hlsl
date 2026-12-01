static const int tint_fxc_i32_min = (-2147483647 - 1);

int add_int_min_explicit() {
  int a = tint_fxc_i32_min;
  int b = asint((asuint(a) + 1u));
  int c = int(-2147483647);
  return c;
}

[numthreads(1, 1, 1)]
void main() {
  add_int_min_explicit();
}

