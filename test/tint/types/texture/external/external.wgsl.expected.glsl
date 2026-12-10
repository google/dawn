#version 310 es


struct tint_TransferFunctionParams {
  uint mode;
  float A;
  float B;
  float C;
  float D;
  float E;
  float F;
  float G;
};

struct tint_ExternalTextureParams {
  uint numPlanes;
  uint doYuvToRgbConversionOnly;
  mat3x4 yuvToRgbConversionMatrix;
  tint_TransferFunctionParams srcTransferFunction;
  tint_TransferFunctionParams dstTransferFunction;
  mat3 gamutConversionMatrix;
  mat3x2 sampleTransform;
  mat3x2 loadTransform;
  vec2 samplePlane0RectMin;
  vec2 samplePlane0RectMax;
  vec2 samplePlane1RectMin;
  vec2 samplePlane1RectMax;
  uvec2 apparentSize;
  vec2 plane1CoordFactor;
  vec4 ootfParam;
};

layout(binding = 3, std140)
uniform t_f_params_block_1_ubo {
  uvec4 inner[18];
} v_1;
layout(binding = 0, std430)
buffer out_block_1_ssbo {
  vec4 inner;
} v_2;
uniform highp sampler2D t_f_plane0;
uniform highp sampler2D t_f_plane1;
vec3 tint_ApplyGammaTransferFunction(vec3 v, tint_TransferFunctionParams params) {
  vec3 v_3 = vec3(params.G);
  vec3 v_4 = abs(v);
  vec3 v_5 = sign(v);
  return mix((v_5 * (pow(((params.A * v_4) + params.B), v_3) + params.E)), (v_5 * ((params.C * v_4) + params.F)), lessThan(v_4, vec3(params.D)));
}
float tint_ApplyHLGSingleChannel(float v, tint_TransferFunctionParams params) {
  if ((v <= params.D)) {
    return ((v * v) / params.E);
  } else {
    return ((params.B + exp(((v - params.C) / params.A))) / params.F);
  }
  /* unreachable */
  return 0.0f;
}
vec3 tint_ApplyHLGTransferFunction(vec3 v, tint_TransferFunctionParams params) {
  float v_6 = tint_ApplyHLGSingleChannel(v.x, params);
  float v_7 = tint_ApplyHLGSingleChannel(v.y, params);
  return vec3(v_6, v_7, tint_ApplyHLGSingleChannel(v.z, params));
}
vec3 tint_ApplyPQTransferFunction(vec3 v, tint_TransferFunctionParams params) {
  vec3 v_8 = vec3(params.C);
  vec3 v_9 = vec3(params.D);
  vec3 v_10 = vec3(params.E);
  vec3 v_11 = vec3(params.A);
  vec3 v_12 = pow(clamp(v, vec3(0.0f), vec3(1.0f)), (vec3(1.0f) / vec3(params.B)));
  return pow((max((v_12 - v_8), vec3(0.0f)) / (v_9 - (v_10 * v_12))), (vec3(1.0f) / v_11));
}
vec3 tint_ApplySrcTransferFunction(vec3 v, tint_TransferFunctionParams params) {
  if ((params.mode == 0u)) {
    return tint_ApplyGammaTransferFunction(v, params);
  } else {
    if ((params.mode == 1u)) {
      return tint_ApplyHLGTransferFunction(v, params);
    } else {
      return tint_ApplyPQTransferFunction(v, params);
    }
    /* unreachable */
    return vec3(0.0f);
  }
  /* unreachable */
  return vec3(0.0f);
}
vec4 tint_TextureLoadMultiplanarExternal(tint_ExternalTextureParams params, uvec2 coords) {
  vec2 v_13 = round((params.loadTransform * vec3(vec2(min(coords, params.apparentSize)), 1.0f)));
  uvec2 v_14 = uvec2(v_13);
  vec3 v_15 = vec3(0.0f);
  float v_16 = 0.0f;
  if ((params.numPlanes == 1u)) {
    vec4 v_17 = texelFetch(t_f_plane0, ivec2(v_14), 0);
    v_15 = v_17.xyz;
    v_16 = v_17.w;
  } else {
    float v_18 = texelFetch(t_f_plane0, ivec2(v_14), 0).x;
    v_15 = (vec4(v_18, texelFetch(t_f_plane1, ivec2(uvec2((v_13 * params.plane1CoordFactor))), 0).xy, 1.0f) * params.yuvToRgbConversionMatrix);
    v_16 = 1.0f;
  }
  float v_19 = v_16;
  vec3 v_20 = v_15;
  vec3 v_21 = vec3(0.0f);
  if ((params.doYuvToRgbConversionOnly == 0u)) {
    vec3 v_22 = tint_ApplySrcTransferFunction(v_20, params.srcTransferFunction);
    vec3 v_23 = vec3(0.0f);
    if ((params.ootfParam.w != 0.0f)) {
      float v_24 = dot(params.ootfParam.xyz, v_22);
      v_23 = (v_22 * (sign(v_24) * pow(abs(v_24), params.ootfParam.w)));
    } else {
      v_23 = v_22;
    }
    v_21 = tint_ApplyGammaTransferFunction((params.gamutConversionMatrix * v_23), params.dstTransferFunction);
  } else {
    v_21 = v_20;
  }
  return vec4(v_21, v_19);
}
mat3x2 v_25(uint start_byte_offset) {
  uvec4 v_26 = v_1.inner[(start_byte_offset / 16u)];
  vec2 v_27 = uintBitsToFloat(mix(v_26.xy, v_26.zw, bvec2((((start_byte_offset & 15u) >> 2u) == 2u))));
  uint v_28 = (8u + start_byte_offset);
  uvec4 v_29 = v_1.inner[(v_28 / 16u)];
  vec2 v_30 = uintBitsToFloat(mix(v_29.xy, v_29.zw, bvec2((((v_28 & 15u) >> 2u) == 2u))));
  uint v_31 = (16u + start_byte_offset);
  uvec4 v_32 = v_1.inner[(v_31 / 16u)];
  return mat3x2(v_27, v_30, uintBitsToFloat(mix(v_32.xy, v_32.zw, bvec2((((v_31 & 15u) >> 2u) == 2u)))));
}
mat3 v_33(uint start_byte_offset) {
  return mat3(uintBitsToFloat(v_1.inner[(start_byte_offset / 16u)].xyz), uintBitsToFloat(v_1.inner[((16u + start_byte_offset) / 16u)].xyz), uintBitsToFloat(v_1.inner[((32u + start_byte_offset) / 16u)].xyz));
}
tint_TransferFunctionParams v_34(uint start_byte_offset) {
  uvec4 v_35 = v_1.inner[(start_byte_offset / 16u)];
  uint v_36 = (4u + start_byte_offset);
  uvec4 v_37 = v_1.inner[(v_36 / 16u)];
  uint v_38 = (8u + start_byte_offset);
  uvec4 v_39 = v_1.inner[(v_38 / 16u)];
  uint v_40 = (12u + start_byte_offset);
  uvec4 v_41 = v_1.inner[(v_40 / 16u)];
  uint v_42 = (16u + start_byte_offset);
  uvec4 v_43 = v_1.inner[(v_42 / 16u)];
  uint v_44 = (20u + start_byte_offset);
  uvec4 v_45 = v_1.inner[(v_44 / 16u)];
  uint v_46 = (24u + start_byte_offset);
  uvec4 v_47 = v_1.inner[(v_46 / 16u)];
  uint v_48 = (28u + start_byte_offset);
  uvec4 v_49 = v_1.inner[(v_48 / 16u)];
  return tint_TransferFunctionParams(v_35[((start_byte_offset & 15u) >> 2u)], uintBitsToFloat(v_37[((v_36 & 15u) >> 2u)]), uintBitsToFloat(v_39[((v_38 & 15u) >> 2u)]), uintBitsToFloat(v_41[((v_40 & 15u) >> 2u)]), uintBitsToFloat(v_43[((v_42 & 15u) >> 2u)]), uintBitsToFloat(v_45[((v_44 & 15u) >> 2u)]), uintBitsToFloat(v_47[((v_46 & 15u) >> 2u)]), uintBitsToFloat(v_49[((v_48 & 15u) >> 2u)]));
}
mat3x4 v_50(uint start_byte_offset) {
  return mat3x4(uintBitsToFloat(v_1.inner[(start_byte_offset / 16u)]), uintBitsToFloat(v_1.inner[((16u + start_byte_offset) / 16u)]), uintBitsToFloat(v_1.inner[((32u + start_byte_offset) / 16u)]));
}
tint_ExternalTextureParams v_51(uint start_byte_offset) {
  uvec4 v_52 = v_1.inner[(start_byte_offset / 16u)];
  uint v_53 = (4u + start_byte_offset);
  uvec4 v_54 = v_1.inner[(v_53 / 16u)];
  mat3x4 v_55 = v_50((16u + start_byte_offset));
  tint_TransferFunctionParams v_56 = v_34((64u + start_byte_offset));
  tint_TransferFunctionParams v_57 = v_34((96u + start_byte_offset));
  mat3 v_58 = v_33((128u + start_byte_offset));
  mat3x2 v_59 = v_25((176u + start_byte_offset));
  mat3x2 v_60 = v_25((200u + start_byte_offset));
  uint v_61 = (224u + start_byte_offset);
  uvec4 v_62 = v_1.inner[(v_61 / 16u)];
  vec2 v_63 = uintBitsToFloat(mix(v_62.xy, v_62.zw, bvec2((((v_61 & 15u) >> 2u) == 2u))));
  uint v_64 = (232u + start_byte_offset);
  uvec4 v_65 = v_1.inner[(v_64 / 16u)];
  vec2 v_66 = uintBitsToFloat(mix(v_65.xy, v_65.zw, bvec2((((v_64 & 15u) >> 2u) == 2u))));
  uint v_67 = (240u + start_byte_offset);
  uvec4 v_68 = v_1.inner[(v_67 / 16u)];
  vec2 v_69 = uintBitsToFloat(mix(v_68.xy, v_68.zw, bvec2((((v_67 & 15u) >> 2u) == 2u))));
  uint v_70 = (248u + start_byte_offset);
  uvec4 v_71 = v_1.inner[(v_70 / 16u)];
  vec2 v_72 = uintBitsToFloat(mix(v_71.xy, v_71.zw, bvec2((((v_70 & 15u) >> 2u) == 2u))));
  uint v_73 = (256u + start_byte_offset);
  uvec4 v_74 = v_1.inner[(v_73 / 16u)];
  uvec2 v_75 = mix(v_74.xy, v_74.zw, bvec2((((v_73 & 15u) >> 2u) == 2u)));
  uint v_76 = (264u + start_byte_offset);
  uvec4 v_77 = v_1.inner[(v_76 / 16u)];
  vec2 v_78 = uintBitsToFloat(mix(v_77.xy, v_77.zw, bvec2((((v_76 & 15u) >> 2u) == 2u))));
  return tint_ExternalTextureParams(v_52[((start_byte_offset & 15u) >> 2u)], v_54[((v_53 & 15u) >> 2u)], v_55, v_56, v_57, v_58, v_59, v_60, v_63, v_66, v_69, v_72, v_75, v_78, uintBitsToFloat(v_1.inner[((272u + start_byte_offset) / 16u)]));
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  tint_ExternalTextureParams v_79 = v_51(0u);
  v_2.inner = tint_TextureLoadMultiplanarExternal(v_79, min(uvec2(0u), ((v_79.apparentSize + uvec2(1u)) - uvec2(1u))));
}
