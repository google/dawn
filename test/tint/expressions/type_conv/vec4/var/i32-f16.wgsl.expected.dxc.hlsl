
static int4 u = (int(1)).xxxx;
[numthreads(1, 1, 1)]
void f() {
  vector<float16_t, 4> v = vector<float16_t, 4>(clamp(u, (int(-65504)).xxxx, (int(65504)).xxxx));
}

