# Dawn Multi-Planar Plane Copy

The `dawn-multi-planar-plane-copy` feature allows `wgpu::CommandEncoder::CopyTextureToTexture` to
copy from a plane of a multi-planar texture to a single-plane texture whose format matches the
plane's format.

Only NV12 is supported for now. The feature is not available for other multi-planar formats.
 - `wgpu::TextureFormat::R8BG8Biplanar420Unorm` (NV12): `Plane0Only` is an `R8Unorm` plane of size
   W x H, and `Plane1Only` is an `RG8Unorm` plane of size W/2 x H/2.

## Motivation

Applications that perform their own color conversion (for example with WebNN) need the raw Y and
UV samples of an NV12-backed video frame without a CPU readback. A typical layout is Y in a tightly
packed buffer and UV in an `RG8Unorm` texture:
 - Copying a plane to a buffer does not need this feature: `CopyTextureToBuffer` already accepts a
   plane aspect, with `bytesPerRow` aligned to 256. Tightly packed rows are only possible with
   [`DawnTexelCopyBufferRowAlignment`](./dawn_texel_copy_buffer_row_alignment.md), when the row
   size is a multiple of `minTexelCopyBufferRowAlignment`.
 - Copying a plane to a texture is what this feature adds.

Example Usage:

```cpp
wgpu::TexelCopyTextureInfo ySource = {};
ySource.texture = nv12Texture;
ySource.aspect = wgpu::TextureAspect::Plane0Only;
wgpu::TexelCopyTextureInfo uvSource = ySource;
uvSource.aspect = wgpu::TextureAspect::Plane1Only;

// Y to a buffer. bytesPerRow = W is only valid with DawnTexelCopyBufferRowAlignment;
// otherwise it must be a multiple of 256.
wgpu::TexelCopyBufferInfo yDestination = {};
yDestination.buffer = yBuffer;
yDestination.layout.bytesPerRow = W;
wgpu::Extent3D ySize = {W, H, 1};
encoder.CopyTextureToBuffer(&ySource, &yDestination, &ySize);

// UV to an RG8Unorm texture, enabled by this feature.
wgpu::TexelCopyTextureInfo uvDestination = {};
uvDestination.texture = uvTexture;
wgpu::Extent3D uvSize = {W / 2, H / 2, 1};
encoder.CopyTextureToTexture(&uvSource, &uvDestination, &uvSize);
```

Notes:
 - The source must select a single plane (`Plane0Only` or `Plane1Only`).
 - The destination format must equal the format of the selected plane.
 - Copy origins and extents are in the texel coordinates of the selected plane.
 - The copy preserves the raw sample bytes: no YUV-to-RGB conversion or range expansion happens.
 - Copies into a multi-planar texture are still not allowed.
 - The feature is currently only available on the D3D12 backend.
 - It is only useful together with `DawnMultiPlanarFormats`, which provides the NV12 format.
