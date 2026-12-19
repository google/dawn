
static int t = int(0);
int m() {
  t = int(1);
  return int(t);
}

[numthreads(1, 1, 1)]
void f() {
  float16_t v = float16_t(clamp(m(), int(-65504), int(65504)));
}

