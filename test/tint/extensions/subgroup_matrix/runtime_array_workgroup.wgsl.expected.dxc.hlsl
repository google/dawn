#include <dx/linalg.h>
using namespace dx::linalg;
using Matrix_left_f32_8x8 = Matrix<ComponentType::F32, 8, 8, MatrixUse::A, MatrixScope::Wave>;
struct main_inputs {
  uint tint_local_index : SV_GroupIndex;
};


groupshared uint v[256];
void main_inner(uint tint_local_index) {
  {
    uint idx = tint_local_index;
    while(true) {
      uint v_1 = idx;
      if ((v_1 >= 256u)) {
        break;
      }
      v[((((v_1 * 4u) / 4u) * 4u) / 4u)] = 0u;
      {
        idx = (idx + 32u);
      }
    }
  }
  GroupMemoryBarrierWithGroupSync();
  bool v_2 = (64u <= 256u);
  select(v_2, 0u, 0u);
  select(v_2, 8u, 8u);
  Matrix_left_f32_8x8 m = Matrix_left_f32_8x8::Load(v, 0u, 8u, MatrixLayout::ColMajor);
  bool v_3 = (64u <= 256u);
  select(v_3, 0u, 0u);
  select(v_3, 8u, 8u);
  m.Store(v, 0u, 8u, MatrixLayout::RowMajor);
}

[numthreads(32, 1, 1)]
void main(main_inputs inputs) {
  main_inner(inputs.tint_local_index);
}

