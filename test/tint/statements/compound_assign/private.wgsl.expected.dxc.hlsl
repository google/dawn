
static int a = int(0);
static float4 b = (0.0f).xxxx;
static float2x2 c = float2x2((0.0f).xx, (0.0f).xx);
[numthreads(1, 1, 1)]
void foo() {
  a = (a / int(2));
  b = mul(float4x4((0.0f).xxxx, (0.0f).xxxx, (0.0f).xxxx, (0.0f).xxxx), b);
  c = (c * 2.0f);
}

