struct f_inputs {
  uint3 v : SV_DispatchThreadID;
};


void f_inner(uint3 v) {
  uint l = (v.x << ((v.y % 1u) & 31u));
}

[numthreads(1, 1, 1)]
void f(f_inputs inputs) {
  f_inner(inputs.v);
}

