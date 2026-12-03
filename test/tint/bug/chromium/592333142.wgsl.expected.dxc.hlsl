
[numthreads(1, 1, 1)]
void main() {
  int zero = int(0);
  float v = float(zero);
  float p = pow(v, float(zero));
  float q = pow(float(zero), 2.0f);
  float m = step(p, q);
}

