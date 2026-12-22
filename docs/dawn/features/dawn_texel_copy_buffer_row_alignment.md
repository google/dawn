# Dawn Texel Copy Buffer Row Alignment

The `dawn-texel-copy-buffer-row-alignment` feature exposes the alignment restriction of `bytesPerRow` in `wgpu::TexelCopyBufferLayout`. Each backend may have its own min alignment value. Without this feature, the alignment must be 256 for all backends.

Additional functionalities:
 - Adds `wgpu::DawnTexelCopyBufferRowAlignmentLimits` as chained struct for `wgpu::SupportedLimits`. It has a member `minTexelCopyBufferRowAlignment` to indicate the alignment limit of the current device.


Notes:
 - Even with this feature enabled, `bytesPerRow` must be a multiple of the texel block byte size.
 - Backend support:
   - D3D11: always available, min alignment 4.
   - D3D12: min alignment 1. Available only when the adapter toggle `d3d12_relax_buffer_texture_copy_pitch_and_offset_alignment` is enabled. That toggle:
     - is enabled by default when the driver supports `UnrestrictedBufferTextureCopyPitch`, and can't be enabled when it doesn't;
     - is disabled by default on Intel GPUs where relaxed buffer-texture copy pitches can hang the device (https://crbug.com/581018327).
