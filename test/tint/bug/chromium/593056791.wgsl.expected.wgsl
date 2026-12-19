@group(0) @binding(0) var<storage, read_write> out : array<f32, 64>;

@group(0) @binding(1) var<storage, read> fb : array<vec4f, 64>;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) g : vec3u) {
  let k = (g.x & 31u);
  var lx = 0.0;
  {
    let a = fb[(k + 0u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 0u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 1u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 1u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 2u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 2u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 3u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 3u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 4u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 4u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 5u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 5u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 6u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 6u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 7u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 7u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 8u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 8u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 9u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 9u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 10u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 10u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 11u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 11u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 12u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 12u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 13u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 13u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 14u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 14u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 15u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 15u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 16u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 16u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 17u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 17u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 18u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 18u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 19u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 19u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 20u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 20u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 21u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 21u)] = s;
    lx = s;
  }
  {
    let a = fb[(k + 22u)];
    let t0 = ((a * a) + vec4f(4.0, 4.0, 9.0, 1.0));
    let t1 = (sqrt(abs(t0)) * 0.5);
    let s = ((t1.x + (t1.y * t1.z)) - t1.w);
    out[(k + 22u)] = s;
    lx = s;
  }
  out[23u] = lx;
}
