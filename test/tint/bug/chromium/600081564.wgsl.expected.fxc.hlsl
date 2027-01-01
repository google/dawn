struct Inner {
  float3 a;
  float b;
};

struct Outer {
  float c;
  Inner inner;
  Inner elements[2];
};


ByteAddressBuffer input : register(t0);
RWByteAddressBuffer output : register(u1);
float read_inner(Inner i) {
  return (i.a.x + i.b);
}

float read_outer(Outer o) {
  Inner v = o.inner;
  return ((o.c + read_inner(v)) + o.elements[int(1)].b);
}

Inner v_1(uint offset) {
  Inner v_2 = {asfloat(input.Load3((offset + 0u))), asfloat(input.Load((offset + 12u)))};
  return v_2;
}

typedef Inner ary_ret[2];
ary_ret v_3(uint offset) {
  Inner a[2] = (Inner[2])0;
  {
    uint idx = 0u;
    while(true) {
      uint v_4 = idx;
      if ((v_4 >= 2u)) {
        break;
      }
      Inner v_5 = v_1((offset + (v_4 * 16u)));
      a[v_4] = v_5;
      idx = (idx + 1u);
    }
  }
  Inner v_6[2] = a;
  return v_6;
}

Outer v_7(uint offset) {
  float v_8 = asfloat(input.Load((offset + 0u)));
  Inner v_9 = v_1((offset + 16u));
  Inner v_10[2] = v_3((offset + 32u));
  Outer v_11 = {v_8, v_9, v_10};
  return v_11;
}

[numthreads(1, 1, 1)]
void main() {
  uint v_12 = 0u;
  input.GetDimensions(v_12);
  Outer v_13 = v_7((0u + (min(1u, ((v_12 / 64u) - 1u)) * 64u)));
  output.Store(0u, asuint(read_outer(v_13)));
}

