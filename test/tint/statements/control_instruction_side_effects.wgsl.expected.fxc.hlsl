
static bool g = false;
RWByteAddressBuffer v : register(u0);
bool side_effect() {
  g = true;
  return true;
}

bool f(bool cond) {
  bool v_1 = g;
  bool v_2 = false;
  if (cond) {
    v_2 = side_effect();
  } else {
    v_2 = false;
  }
  return (v_1 == v_2);
}

[numthreads(1, 1, 1)]
void main() {
  v.Store(0u, ((f(true)) ? (2u) : (1u)));
}

