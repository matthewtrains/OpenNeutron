// The enhanced look of the neighborhood outside the windows (outside.c, r_outside in gx_d3d12.cpp): sun and shadows, surfaces with
// real depth, blades of grass and leaves. Lengths are in metres of the street, about 1 / 1.95 of the house's.
// RICH: the enhanced look. PASS: 0 the street, 1 the depth picture for shadows, 2 grass, 3 leaves, 4 the thickness of fences
static const char* const HLSL_STREET = R"HLSL(
cbuffer C : register(b0) { float4 m[4]; float4 sky[4]; float4 eye; float4 turn; float4 S[4]; float4 sun; uint4 ids; float4 cloud[96]; float4 shade[8]; };      // ids: shadow, slow sign, grass
Texture2D<float4> T[] : register(t0);
cbuffer R : register(b1) { float cut_; };
SamplerState L1 : register(s0, space1);
SamplerState W : register(s0, space2);
struct V { float4 pos : SV_Position; float2 t : TEXCOORD0; float4 c : COLOR0; nointerpolation uint x : TEXCOORD1; float3 p : TEXCOORD2; float3 n : TEXCOORD3; nointerpolation float s : TEXCOORD4; };
#define ROAD 3
#define PATH 4
#define KERB 5
#define SKIRT 6
#define SIDE16 7
#define SIDE8 8
#define PANES 9
#define TINY 10
#define DOOR 11
#define GARAGE 12
#define GRASS 13
#define TREE 14
#define BUSH 15
#define HEDGE 16
#define FENCE 17
#define SIGN 18
#define WOODS 19
#define BLOB 20
#define STEP 21
#define BARK 22
#define BRICK 23
#define TILES 24
#define SHINGLE 26
#define STONES 27
#define GRAVEL 28
#define PLANK 29
#define BRICKY(k) ((k) >= BRICK && (k) <= TILES2)
#define TILES2 25      // TILES painted sideways in the original: turned here
static const float RAISE = 0.05, SUNK = 0.024;
float4 place(float3 p) {
#if PASS == 1
  return S[0] * p.x + S[1] * p.y + S[2] * p.z + S[3];
#else
  float4 q = m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3]; const float n = 0.3, f = 1500; q.z = (q.w - n) * f / (f - n); return q;
#endif
}
float h1(float2 p) { float3 q = frac(float3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return frac((q.x + q.y) * q.z); }
float vn(float2 p) { float2 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f); return lerp(lerp(h1(i), h1(i + float2(1, 0)), f.x), lerp(h1(i + float2(0, 1)), h1(i + 1), f.x), f.y); }
float fbm(float2 p) { return vn(p) * 0.5 + vn(p * 2.03 + 7.1) * 0.27 + vn(p * 4.1 + 3.7) * 0.15 + vn(p * 8.3 + 1.3) * 0.08; }

// The wind: gusts that travel over the street. Crowns and trunks lean the more the higher they are; leaves and wood move together
static const float2 WIND = float2(0.87, 0.49);
float gust(float2 p) { float a = dot(p, WIND), t = eye.w; return 0.55 + 0.30 * sin(t * 0.9 - a * 0.22) + 0.15 * sin(t * 2.3 - a * 0.5 + p.x * 0.3); }
float3 sway(float3 p, uint k) {
  float h = max(p.y - 20.4, 0), g = gust(p.xz), a = k == BUSH ? min(h, 1.5) * 0.012 : k == HEDGE ? min(h, 1) * 0.006 : h * h * 0.0016 / (1 + h * 0.05); float s = sin(eye.w * 1.6 + p.x * 0.25 + p.z * 0.35);
  return float3(WIND.x, 0, WIND.y) * (a * (g * 1.2 + s * 0.45)) + float3(-WIND.y, 0, WIND.x) * (a * 0.35 * sin(eye.w * 1.1 + p.z * 0.3));
}

V vs(float3 p : POSITION, float2 t : TEXCOORD0, float4 c : COLOR0, uint x : TEXCOORD1, float3 n : NORMAL, uint fine : TEXCOORD2, uint inst : SV_InstanceID) {
#if RICH
  if (x >> 24 != 1 && x >> 24 != 2) x = (x & 0xFF000000) | fine;       // the sky stays as soft as it was
#endif
  V o; o.t = t; o.c = c; o.x = x; o.n = n; o.s = 0; uint k = x >> 24;
  if (k == 1 || k == 2) {
    if (k == 2) p.xz = float2(p.x * cos(turn.x) - p.z * sin(turn.x), p.x * sin(turn.x) + p.z * cos(turn.x));
    float4 q = sky[0] * p.x + sky[1] * p.y + sky[2] * p.z; q.z = q.w * 0.99999; o.pos = q; o.p = p; return o;
  }
#if RICH
  if (k == TILES2) o.t = t.yx;
#if PASS == 0
  if (k == TREE || k == BUSH || k == BARK || k == HEDGE) p += sway(p, k);
  if (k == SIDE16 || k == SIDE8 || k == PLANK) p -= n * SUNK;     // the raised boards stand in front of it
#endif
  if (k == PATH || k == KERB) p.y += RAISE;
  if (k == SKIRT) p.y += RAISE * t.y;
#if PASS == 4
  o.s = inst / 8.0 * 2 - 1; p += n * (o.s * 0.028);
#endif
#else
  o.c.rgb = 0.35 + 0.65 * c.rgb;       // the house is lit brighter than the street
#endif
  o.p = p; o.pos = place(p); return o;
}

// A blade of grass: five corners, bent a little, moved by the wind
V blade(float3 p : POSITION, uint4 r : COLOR0, uint id : SV_VertexID) {
  V o; float a = r.x / 255.0 * 6.2832, up = (id >> 1) * 0.5, side = id == 4 ? 0 : (id & 1) ? 1 : -1, dist = distance(p, eye.xyz);
  float h = lerp(0.05, 0.12, r.y / 255.0), w = max(0.0055, dist * 0.0006) * (id >> 1 ? 0.8 : 1), lean = r.z / 255.0 * 0.6 + 0.1;
  float2 d = float2(cos(a), sin(a)), wind = float2(0.8, 0.45) * ((gust(p.xz) - 0.3) * 1.5 + sin(eye.w * 1.7 + p.x * 0.9 + p.z * 0.6) * 0.5 + sin(eye.w * 3.1 + p.x * 2.3) * 0.25) * 0.022;
  float3 q = p + float3(-d.y, 0, d.x) * (w * side); q.y += h * up * (1 - lean * 0.25 * up); q.xz += (d * lean * h + wind) * up * up;
  float3 g = T[NonUniformResourceIndex(ids.z)].SampleLevel(W, p.xz * 0.35, 3).rgb; float patch_ = fbm(p.xz * 0.35);
  g = lerp(dot(g, float3(0.3, 0.6, 0.1)), g, 0.86); o.c = float4(g * lerp(0.5, 1.22, up) * lerp(0.82, 1.2, r.w / 255.0) * lerp(float3(1.14, 1.02, 0.7), float3(0.86, 1.02, 0.9), patch_), 1);
  o.n = normalize(float3(d.x * 0.35, 1, d.y * 0.35)); o.p = q; o.t = float2(side, up); o.x = 0; o.s = up; o.pos = place(q); return o;
}
// A leaf: a folded diamond, coloured by the painted bush where it grows
V leaf(float3 p : POSITION, float3 n : NORMAL, float2 t : TEXCOORD0, uint x : TEXCOORD1, uint4 r : COLOR0, float size : TEXCOORD2, uint id : SV_VertexID) {
  V o; uint k = x >> 24; float4 g = T[NonUniformResourceIndex(x & 0xFFFFFF)].SampleLevel(W, t, k == HEDGE || k == BUSH ? 3 : 5); float3 rnd = r.xyz / 255.0 * 2 - 1;
  float3 N = normalize(n + rnd * 0.75), A = normalize(cross(N, float3(rnd.z, 0.4, rnd.x) + 0.001)), B = cross(N, A); float wob = sin(eye.w * 3.1 + p.x * 3 + p.z * 2 + r.w) * 0.24 * gust(p.xz); p += sway(p, k);
  static const float2 SH[6] = {float2(0, -0.6), float2(-0.27, -0.24), float2(0.27, -0.24), float2(-0.25, 0.16), float2(0.25, 0.16), float2(0, 0.66)}; float2 e = SH[id]; if (k == HEDGE && g.a < 0.4) size = 0; g.rgb *= k == TREE ? 0.58 : k == BUSH ? 0.76 : 0.9;
  float3 q; size *= clamp(sqrt(distance(p, eye.xyz) / 16), 1, 1.5); q = p + n * (size * 0.25) + (A * e.x + B * e.y + N * (abs(e.x) * 0.35 + e.y * wob)) * size;
  o.c = float4(g.rgb / max(g.a, 0.3) * lerp(0.42, 0.92, r.w / 255.0) * lerp(float3(1.04, 1, 0.78), float3(0.90, 0.98, 0.90), r.x / 255.0), 1);
  o.n = normalize(n * 1.2 + N + float3(0, 0.3, 0)); o.p = q; o.t = e; o.x = 0; o.s = 1; o.pos = place(q); return o;
}

float h3(float3 p) { p = frac(p * 0.1031); p += dot(p, p.zyx + 31.32); return frac((p.x + p.y) * p.z); }
float vn3(float3 p) { float3 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f); float2 o = float2(0, 1); return lerp(lerp(lerp(h3(i), h3(i + o.yxx), f.x), lerp(h3(i + o.xyx), h3(i + o.yyx), f.x), f.y), lerp(lerp(h3(i + o.xxy), h3(i + o.yxy), f.x), lerp(h3(i + o.xyy), h3(i + o.yyy), f.x), f.y), f.z); }
float grain(float3 p) { return vn3(p * 48) * 0.55 + vn3(p * 110) * 0.3 + vn3(p * 230) * 0.15; }
float fade3(float pix) { return 1 - smoothstep(0.004, 0.02, pix); }
// ---- light ----
float cloudy(float3 p) {        // what the clouds let through
  float s = 1; for (int i = 0; i < 8; i++) { float2 q = p.xz + sun.xz * ((shade[i].y - p.y) / sun.y); s *= 1 - 0.55 * smoothstep(1.05, 0.45, distance(q, shade[i].xz) / max(shade[i].w, 1)); } return s;
}
float sunlit(float3 p, float3 n) {
  p += n * 0.05; float4 q = S[0] * p.x + S[1] * p.y + S[2] * p.z + S[3]; float2 u = float2(q.x, -q.y) * 0.5 + 0.5; if (any(u < 0.002) || any(u > 0.998)) return 1;
  float s = 0; const float px = 1 / 4096.0;
  float2 f = frac(u * 4096 - 0.5);
  float4 wx = float4(1 - f.x, 1, 1, f.x), wy = float4(1 - f.y, 1, 1, f.y);
  int2 b = int2(floor(u * 4096 - 0.5));
  for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) s += (T[ids.x].Load(int3(clamp(b + int2(x - 1, y - 1), 0, 4095), 0)).r > q.z - 0.0006) * wx[x] * wy[y];
  float r = s / 9; float2 e = abs(u * 2 - 1); return lerp(r, 1, smoothstep(0.85, 0.98, max(e.x, e.y)));
}
float shadow(float3 p, float3 n) { return sunlit(p, n) * cloudy(p); }
float3 lit(float3 albedo, float3 n, float sh, float ao, float thin) {
  float d = dot(n, sun.xyz); float direct = max(d, 0) + thin * max(-d, 0) + thin * 0.15;
  float3 a = lerp(float3(0.30, 0.29, 0.22), float3(0.55, 0.68, 0.92), n.y * 0.5 + 0.5) * 0.86 * ao;
  return albedo * (float3(1, 0.90, 0.72) * (2.3 * direct * sh) + a);
}
float3 show(float3 c, float3 p) {
  float d = distance(p, eye.xyz); c = lerp(c, float3(0.42, 0.60, 0.86), (1 - exp(-d * 0.0045)) * 0.4);
  c = 1 - exp(-c * 1.08); c = lerp(dot(c, float3(0.25, 0.65, 0.1)), c, 1.12); return pow(saturate(c), 1 / 2.2);
}
float4 psgreen(V i) : SV_Target {          // grass and leaves
  float3 n = normalize(i.n), a = pow(saturate(i.c.rgb), 2.2);
#if PASS == 3
  a *= lerp(1, 0.72, saturate(abs(i.t.x) * 3)) * (1 + 0.35 * (1 - smoothstep(0.01, 0.035, abs(i.t.x)))); if (dot(n, i.p - eye.xyz) > 0) n = normalize(n - 0.6 * normalize(i.p - eye.xyz));
#endif
  float sh = shadow(i.p, n);
  return float4(show(lit(a, n, sh, lerp(0.55, 1, i.s), 0.35), i.p), 1);
}
)HLSL" R"HLSL(
// ---- depth in a surface: metres below its outermost point, everywhere on it ----
float in_box(float2 u, float4 b, float2 px) { float2 a = min(u - b.xy, b.zw - u) / px; return saturate(min(a.x, a.y) + 0.5); }
float bevel(float2 u, float4 b, float w) { float2 a = min(u - b.xy, b.zw - u); return saturate(min(a.x, a.y) / w); }
struct Sf { float up; float2 size; float2 px; };       // which way the picture runs, metres of one picture, width of a pixel in it
static const float4 PN[4] = {float4(0.045, 0.045, 0.455, 0.465), float4(0.54, 0.045, 0.96, 0.465), float4(0.045, 0.54, 0.455, 0.965), float4(0.54, 0.54, 0.96, 0.965)};
static const float4 TN[4] = {float4(0.125, 0.10, 0.465, 0.43), float4(0.53, 0.10, 0.90, 0.43), float4(0.125, 0.51, 0.465, 0.84), float4(0.53, 0.51, 0.90, 0.84)};
static const float4 D0[3] = {float4(0.17, 0.142, 0.315, 0.315), float4(0.42, 0.295, 0.58, 0.473), float4(0.675, 0.432, 0.842, 0.616)};
static const float4 D2[4] = {float4(0.13, 0.08, 0.45, 0.405), float4(0.55, 0.08, 0.875, 0.405), float4(0.13, 0.525, 0.45, 0.935), float4(0.55, 0.525, 0.875, 0.935)};
static const float4 KNOB = float4(0.10, 0.50, 0.21, 0.615), SLOT = float4(0.29, 0.79, 0.72, 0.89);
float is_glass(uint k, float2 t, float2 px) {
  float g = 0; int j;
  if (k == PANES) { t = frac(t); for (j = 0; j < 4; j++) g = max(g, in_box(t, PN[j], px)); }
  if (k == TINY) { t = frac(t); for (j = 0; j < 4; j++) g = max(g, in_box(t, TN[j], px)); }
  if (k == DOOR) { float q = floor(frac(t.x) * 4); t = float2(frac(t.x * 4), frac(t.y)); px.x *= 4; if (q == 0) for (j = 0; j < 3; j++) g = max(g, in_box(t, D0[j], px));
    if (q == 1) for (j = 0; j < 6; j++) { float2 a = float2(0.285 + (j % 3) * 0.15, 0.137 + (j / 3) * 0.168); g = max(g, in_box(t, float4(a, a + float2(0.13, 0.145)), px)); } }
  return g;
}
// Bricks: how far to the nearest joint in metres, and which brick. The joints are where the two pictures have them, in 64ths
float brick(uint k, float2 t, float2 size, out float2 who) {
  float2 u = frac(t) * 64, m = size / 64; float y, x;
  if (k == BRICK) {
    static const float E[5] = {-0.6, 15.2, 31.0, 47.2, 63.4}; int r = u.y < E[1] ? 0 : u.y < E[2] ? 1 : u.y < E[3] ? 2 : u.y < E[4] ? 3 : 4; float ux = u.x > 63.6 ? u.x - 64 : u.x; if (r == 4) { u.y -= 64; r = 0; }
    float a = -0.4, b = 63.6; if (r & 1) { if (ux < 19.5) b = 19.5; else if (ux < 43.5) { a = 19.5; b = 43.5; } else a = 43.5; } else if (ux < 31.5) b = 31.5; else a = 31.5;
    x = min(ux - a, b - ux); y = min(u.y - E[r], E[r + 1] - u.y); who = floor(t) * 7 + float2(a, r);
  } else {
    float q = (u.y - 0.5) / 10.667, r = floor(q); y = min(q - r, r + 1 - q) * 10.667; float w = (u.x - (fmod(r + 6, 2) == 0 ? 10.4 : 5.4)) / 21.333, c = floor(w); x = min(w - c, c + 1 - w) * 21.333; who = float2(c + floor(t.x) * 3, r + floor(t.y) * 6);
  }
  return min(x * m.x, y * m.y);
}
float deep(uint k, float2 t, Sf s) {
  if (BRICKY(k)) { float2 who; float d = brick(k, t, s.size, who), f = smoothstep(0.004, 0.020, d); return lerp(0.024, 0.007 * h1(who + 3), f); }
  int j;
  if (k == PANES || k == TINY) { float2 u = frac(t); float g = 0; for (j = 0; j < 4; j++) g = max(g, bevel(u, k == PANES ? PN[j] : TN[j], 0.02)); return k == TINY && u.y > 0.86 ? 0 : 0.012 + 0.075 * g; }
  if (k == PATH) { float2 u = frac(t), a = min(u, 1 - u) * s.size; return 0.012 * (1 - smoothstep(0.003, 0.012, min(a.x, a.y))); }
  if (k == GARAGE) { float f = frac(t.y * 4 + 0.06); f = min(f, 1 - f); float2 u = float2(frac(t.x * 2), frac(t.y * 4 + 0.06)); return 0.035 * (1 - smoothstep(0.02, 0.07, f)) + 0.018 * bevel(u, float4(0.08, 0.22, 0.92, 0.78), 0.04); }
  if (k == DOOR) {
    float q = floor(frac(t.x) * 4), h = 0.035; float2 u = float2(frac(t.x * 4), frac(t.y)); float g = 0;
    if (q == 0) { for (j = 0; j < 3; j++) { float4 b = D0[j]; h -= 0.012 * bevel(u, b + float4(-0.045, -0.024, 0.045, 0.024), 0.012); g = max(g, bevel(u, b, 0.014)); } h += 0.045 * g; h -= 0.022 * bevel(u, SLOT, 0.02) - 0.010 * bevel(u, SLOT + float4(0.07, 0.028, -0.07, -0.028), 0.01); }
    if (q == 1) { h -= 0.018 * bevel(u, float4(0.245, 0.115, 0.76, 0.47), 0.015); for (j = 0; j < 6; j++) { float2 a = float2(0.285 + (j % 3) * 0.15, 0.137 + (j / 3) * 0.168); g = max(g, bevel(u, float4(a, a + float2(0.13, 0.145)), 0.012)); } h += 0.04 * g; }
    if (q > 1) for (j = 0; j < 4; j++) h += 0.024 * bevel(u, D2[j], 0.02) - 0.018 * bevel(u, D2[j] + float4(0.07, 0.035, -0.07, -0.035), 0.05);
    float2 c = (u - (KNOB.xy + KNOB.zw) * 0.5) / (KNOB.zw - KNOB.xy) * 2; h -= 0.010 * bevel(u, KNOB, 0.012); h -= 0.022 * sqrt(saturate(1 - dot(c * float2(1.3, 2.2), c * float2(1.3, 2.2)))); return max(h, 0);
  }
  return 0;
}
float most(uint k) { return k == PANES || k == TINY ? 0.087 : k == PATH ? 0.012 : k == GARAGE ? 0.053 : k == DOOR ? 0.082 : BRICKY(k) ? 0.024 : 0; }

#if RICH && PASS == 0
// ---- tessellation: these surfaces are cut into small triangles by the card, as fine as the distance asks for, and raised ----
struct R { float3 p : POSITION; float2 t : TEXCOORD0; float4 c : COLOR0; nointerpolation uint x : TEXCOORD1; float3 e : NORMAL; };      // e: metres to the outer edges of the surface
struct H { float f[3] : SV_TessFactor; float i : SV_InsideTessFactor; float3 n : TEXCOORD5; float2 size : TEXCOORD6; float up : TEXCOORD7; };
R rise_vs(float3 p : POSITION, float2 t : TEXCOORD0, float4 c : COLOR0, uint x : TEXCOORD1, float3 e : NORMAL, uint fine : TEXCOORD2) {
  R o; uint k = x >> 24; if (k == PATH) p.y += RAISE; o.p = p; o.t = k == TILES2 ? t.yx : t; o.c = c; o.x = (x & 0xFF000000) | fine; o.e = e; return o;
}
float reach(uint k) { return k == SHINGLE ? 45 : k == SIDE16 || k == SIDE8 || BRICKY(k) ? 32 : 24; }
float pieces(float3 a, float3 b, float far_) { float3 m = (a + b) * 0.5; float d = distance(m, eye.xyz); return clamp(distance(a, b) / max(0.016, d * 0.0042), 1, 64); }
H rise_hc(InputPatch<R, 3> q) {
  H o; float3 a = q[1].p - q[0].p, b = q[2].p - q[0].p; float2 u = q[1].t - q[0].t, v = q[2].t - q[0].t; float det = u.x * v.y - v.x * u.y; det = abs(det) < 1e-9 ? 1e-9 : det;
  float3 U = (a * v.y - b * u.y) / det, W_ = (b * u.x - a * v.x) / det; o.n = normalize(cross(a, b)); o.size = float2(length(U), length(W_)); o.up = W_.y;
  float far_ = reach(q[0].x >> 24); float near_ = min(distance(q[0].p, eye.xyz), min(distance(q[1].p, eye.xyz), distance(q[2].p, eye.xyz)));
  float4 c[3] = {place(q[0].p), place(q[1].p), place(q[2].p)}; const float e = 0.15; bool out_ = near_ > far_ || dot(o.n, eye.xyz - q[0].p) < -0.05;
  out_ = out_ || (c[0].x > c[0].w + e && c[1].x > c[1].w + e && c[2].x > c[2].w + e) || (c[0].x < -c[0].w - e && c[1].x < -c[1].w - e && c[2].x < -c[2].w - e) || (c[0].y > c[0].w + e && c[1].y > c[1].w + e && c[2].y > c[2].w + e) || (c[0].y < -c[0].w - e && c[1].y < -c[1].w - e && c[2].y < -c[2].w - e) || (c[0].w < 0 && c[1].w < 0 && c[2].w < 0);
  o.f[0] = pieces(q[1].p, q[2].p, far_); o.f[1] = pieces(q[2].p, q[0].p, far_); o.f[2] = pieces(q[0].p, q[1].p, far_); o.i = max(o.f[0], max(o.f[1], o.f[2])); if (out_) o.f[0] = o.f[1] = o.f[2] = o.i = 0; return o;
}
[domain("tri")] [partitioning("fractional_odd")] [outputtopology("triangle_cw")] [outputcontrolpoints(3)] [patchconstantfunc("rise_hc")] [maxtessfactor(64)]
R rise_hs(InputPatch<R, 3> q, uint i : SV_OutputControlPointID) { return q[i]; }
float rise(uint k, float2 t, Sf s, uint id, float alpha) {       // metres in front of the painted surface
  if (BRICKY(k) || k == PATH) return most(k) - deep(k, t, s);
  if (k == SIDE16 || k == SIDE8) { float f = frac(t.y * (k == SIDE16 ? 16 : 8) * (s.up < 0 ? -1 : 1)); return 0.020 * (1 - f) * smoothstep(0, 0.05, f) - 0.021; }       // a board leans out towards its lower edge
  if (k == SHINGLE) { float2 who; float d = brick(TILES, t, s.size, who), q = (frac(t.y) * 64 - 0.5) / 10.667, g = s.up < 0 ? ceil(q) - q : q - floor(q); return (0.030 + 0.012 * h1(who + 1)) * (1 - g) * smoothstep(0, 0.05, g) + 0.004 * smoothstep(0.005, 0.02, d); }
  float l = dot(T[NonUniformResourceIndex(id)].SampleLevel(W, t, 2).rgb, float3(0.3, 0.6, 0.1));
  if (k == STONES) return 0.040 * smoothstep(0.22, 0.60, l) * saturate(alpha * 1.6 - 0.3);
  if (k == GRAVEL) return 0.030 * smoothstep(0.15, 0.55, l);
  return 0.012 * smoothstep(0.18, 0.42, l) - 0.013;      // planks
}
[domain("tri")] V rise_ds(H h, float3 b : SV_DomainLocation, const OutputPatch<R, 3> q) {
  V o; float3 p = q[0].p * b.x + q[1].p * b.y + q[2].p * b.z, e = q[0].e * b.x + q[1].e * b.y + q[2].e * b.z; o.t = q[0].t * b.x + q[1].t * b.y + q[2].t * b.z; o.c = q[0].c * b.x + q[1].c * b.y + q[2].c * b.z; o.x = q[0].x; o.n = h.n; o.s = 1;
  uint k = o.x >> 24; Sf s; s.up = h.up; s.size = h.size; s.px = 0; float r = rise(k, o.t, s, o.x & 0xFFFFFF, o.c.a), far_ = reach(k), side = k == SIDE16 || k == SIDE8 || k == PLANK ? 0 : saturate(min(e.x, min(e.y, e.z)) / 0.02), low = k == SIDE16 || k == SIDE8 || k == PLANK ? -0.012 : 0;
  if (low == 0) r *= side; r = lerp(low, r, 1 - smoothstep(0.7, 0.98, distance(p, eye.xyz) / far_)); p += h.n * (r + (low == 0 ? 0.003 : 0)); o.p = p; o.pos = place(p); return o;
}
#endif

float4 ps(V i) : SV_Target {
  uint k = i.x >> 24, id = i.x & 0xFFFFFF; float4 c = T[NonUniformResourceIndex(id)].Sample(W, i.t);
#if !RICH || PASS == 1
  c *= i.c; clip(c.a - cut_); return c;
#else
  if (k == 1 || k == 2) { c *= i.c; clip(c.a - cut_); return c; }
  if (k == BLOB) discard;                    // painted shadows: the real ones take their place
  float2 t = i.t; float3 v = normalize(i.p - eye.xyz), dp1 = ddx(i.p), dp2 = ddy(i.p), N = normalize(cross(dp2, dp1));
#if PASS == 0
  const bool raised = i.s > 0.5; if (raised) { N = normalize(i.n); dp1 -= N * dot(dp1, N); dp2 -= N * dot(dp2, N); clip(c.a * i.c.a - 0.4); }
#else
  const bool raised = false;
#endif
  if (dot(N, v) > 0) N = -N;
  float2 du1 = ddx(t), du2 = ddy(t); float dist = distance(i.p, eye.xyz), pix = max(length(dp1), length(dp2)), ao = 1, sh = 1, glass = 0;
#if PASS == 4
  clip(0.77 - frac(t.y)); clip(c.a - 0.5); float lum = dot(c.rgb, float3(0.3, 0.6, 0.1)); if (frac(t.y) < 0.24 || ids.w == 0) clip(abs(i.s) > 0.45 && lum < 0.38 ? -1 : 1);
  c.rgb *= abs(i.s) > 0.9 ? 1 : 0.72;
#else
  clip(c.a - cut_);
#endif
  float3 n = N;
  if (k == TREE || k == BUSH || k == HEDGE) { n = normalize(i.n); if (k == HEDGE && dot(n, v) > 0) n = -n; n = normalize(n + float3(0, 0.15, 0)); }
  float D = most(k); float3 a2 = cross(dp2, N), a1 = cross(N, dp1); float det = dot(dp1, a2);
  float3 gu = (a2 * du1.x + a1 * du2.x) / det, gv = (a2 * du1.y + a1 * du2.y) / det;        // how the picture's place changes for each metre
  Sf s; s.up = gv.y; float lu = max(length(gu), 1e-4), lv = max(length(gv), 1e-4); s.size = 1 / float2(lu, lv); s.px = max(abs(du1) + abs(du2), 1e-5);
  float fade = D > 0 ? 1 - smoothstep(0.35, 1.1, pix / 0.08) : 0;
  if (fade > 0) {
    float2 dir = float2(dot(v, gu), dot(v, gv)) / max(-dot(v, N), 0.12); float step_ = D / 20, z = 0, was = 0, h = raised ? 0 : deep(k, t, s) * fade, hw = h; float2 t0 = t;
    [loop] for (int j = 0; j < 20 && h > z; j++) { was = z; hw = h; z += step_; h = deep(k, t0 + dir * z, s) * fade; }
    if (z > 0) { float a = hw - was, b = z - h; z = lerp(was, z, saturate(a / max(a + b, 1e-6))); } t = t0 + dir * z;
    float e = max(pix * 0.6, 0.0015); float h0 = deep(k, t, s); float2 sx = float2(lu * e, 0), sy = float2(0, lv * e);
    float hx = deep(k, t + sx, s) - deep(k, t - sx, s), hy = deep(k, t + sy, s) - deep(k, t - sy, s); n = normalize(N + (gu / lu * hx + gv / lv * hy) * fade / (2 * e));
    float nl = dot(sun.xyz, N); if (nl > 0.02) { float2 dl = float2(dot(sun.xyz, gu), dot(sun.xyz, gv)) / max(nl, 0.1); float occ = 0; for (int q = 1; q <= 16; q++) { float up = h0 * q / 16.0; occ = max(occ, saturate((h0 - up - deep(k, t + dl * up, s)) / 0.012)); } sh *= 1 - occ * fade; }
    ao *= 1 - 0.45 * saturate(h0 / D) * fade * (k == PATH ? 1.3 : 1);
  }
  // hue: the tint the plain look has
  float3 vc = i.c.rgb; float top = max(max(vc.r, vc.g), max(vc.b, 0.05)); float3 hue = pow((0.35 + 0.65 * vc) / (0.35 + 0.65 * top), 2.2); ao *= lerp(0.62, 1, saturate(top * 1.35));
  float2 w = i.p.xz; float near_ = 1 - smoothstep(0.004, 0.02, pix);
  if (k == SIDE16 || k == SIDE8) { c.rgb = T[NonUniformResourceIndex(id)].SampleLevel(W, t, 7).rgb * 1.06; float cnt = k == SIDE16 ? 16 : 8, f = t.y * cnt * (s.up < 0 ? -1 : 1), wide = s.px.y * cnt, tall = s.size.y / cnt;      // f: whole at the lower edge of a board
    float nl = max(dot(sun.xyz, N), 0.12), drop = saturate((tall * 0.16) * max(sun.y, 0) / nl / tall); drop = clamp(drop, 0.06, 0.42);
    float a0 = f - wide * 0.5, a1 = f + wide * 0.5;        // the lip
    float lip = saturate(((floor(a1) * 0.05 + min(frac(a1), 0.05)) - (floor(a0) * 0.05 + min(frac(a0), 0.05))) / wide), under = saturate(((floor(a1) * drop + max(frac(a1) - 1 + drop, 0)) - (floor(a0) * drop + max(frac(a0) - 1 + drop, 0))) / wide);
    sh *= 1 - under * 0.92; ao *= 1 - under * 0.46; c.rgb *= 1 + lip * 0.10; n = normalize(N + float3(0, 0.16, 0));
    float2 g = float2(t.x * s.size.x * 3, floor(t.y * (k == SIDE16 ? 16 : 8)) * 7.3); c.rgb *= 0.95 + 0.07 * vn(g) + 0.05 * vn(float2(t.x * s.size.x * 14, t.y * s.size.y * 160)) * near_; }
  if (k == PANES || k == TINY || k == DOOR) {
    glass = is_glass(k, t, s.px);
    if (k == DOOR) {
      float q = floor(frac(t.x) * 4); float2 u = float2(frac(t.x * 4), frac(t.y)); float2 b = q == 0 ? float2(0.8, 0.2) : q == 1 ? float2(0.5, 0.7) : float2(0.5, 0.46);
      c.rgb = T[NonUniformResourceIndex(id)].SampleLevel(W, float2((q + b.x) / 4, b.y), 4).rgb * (0.94 + 0.10 * vn(float2(u.x * 60, u.y * 5)) * vn(float2(u.x * 9, u.y * 2)));
      if (q == 1) c.rgb = lerp(c.rgb, float3(0.86, 0.87, 0.85), in_box(u, float4(0.245, 0.115, 0.76, 0.47), s.px * float2(4, 1)));
      float brass = max(in_box(u, KNOB, s.px * float2(4, 1)), q == 0 ? in_box(u, SLOT, s.px * float2(4, 1)) : 0); c.rgb = lerp(c.rgb, float3(0.80, 0.62, 0.28), brass);
    } else c.rgb = T[NonUniformResourceIndex(id)].SampleLevel(W, float2(0.5, 0.5), 0).rgb;
  }
  if (BRICKY(k)) { float2 who; brick(k, t, s.size, who); c.rgb = T[NonUniformResourceIndex(id)].SampleGrad(W, t, du1, du2).rgb * (0.90 + 0.2 * h1(who)); }
  if (k == GARAGE) c.rgb = T[NonUniformResourceIndex(id)].SampleLevel(W, t, 6).rgb * (0.97 + 0.05 * vn(t * s.size * 6));
  if (k == PATH || k == KERB || k == SKIRT || k == STEP) {
    c.rgb = T[NonUniformResourceIndex(id)].SampleLevel(W, t, 7).rgb; if (k == SKIRT || k == STEP) w += i.p.yy; float slab = k == PATH ? h1(floor(t) + 3) : 0.5;
    c.rgb *= 0.90 + 0.12 * slab + 0.16 * (fbm(w * 1.3) - 0.5) + near_ * (0.14 * (vn(w * 90) - 0.5) + 0.10 * (vn(w * 210) - 0.5)); c.rgb = lerp(c.rgb, dot(c.rgb, 0.333), 0.10); if (k == PATH) { float2 u = frac(t), q = min(u, 1 - u) * s.size; float2 l = saturate((0.012 + s.px * s.size * 0.5 - q) / max(s.px * s.size, 0.004)); c.rgb *= 1 - 0.42 * max(l.x * saturate(0.024 / (s.px.x * s.size.x)), l.y * saturate(0.024 / (s.px.y * s.size.y))); };
    float crack = abs(fbm(w * 0.8 + 11) - 0.5); if (k == PATH && slab > 0.62) c.rgb *= 1 - 0.4 * (1 - smoothstep(0.0, 0.004 + pix * 0.4, crack)) * near_;
  }
  if (k == ROAD) {
    float g = vn(w * 65), g2 = vn(w * 140 + 5); float3 base = lerp(float3(0.175, 0.175, 0.185), float3(0.245, 0.24, 0.24), fbm(w * 0.35)); float speck = smoothstep(0.72, 0.95, g2) * 0.22 + smoothstep(0.75, 0.97, g) * 0.14 - (1 - smoothstep(0.05, 0.3, g)) * 0.07;
    base += speck * near_ + (1 - near_) * 0.02; base *= 0.92 + 0.16 * fbm(w * 2.2 + 40);
    float2 cw = w * 0.22 + (fbm(w * 1.1) - 0.5) * 0.5; float2 cell = floor(cw), f = frac(cw); float d1 = 9, d2 = 9; for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { float2 o = float2(x, y), r = o + float2(h1(cell + o), h1(cell + o + 57.3)) - f; float d = dot(r, r); if (d < d1) { d2 = d1; d1 = d; } else d2 = min(d2, d); }
    float line_ = sqrt(d2) - sqrt(d1), on = smoothstep(0.45, 0.6, vn(w * 0.13 + 9)); base *= 1 - 0.55 * on * (1 - smoothstep(0.004, 0.011 + pix * 0.25, line_));      // a crack here and there, filled with tar
    c.rgb = base; hue = 1; if (near_ > 0) { float e = 0.006; n = normalize(n + float3(vn((w - float2(e, 0)) * 65) - vn((w + float2(e, 0)) * 65), 0, vn((w - float2(0, e)) * 65) - vn((w + float2(0, e)) * 65)) * 0.5 * near_); }
  }
  if (k == GRASS) c.rgb *= float3(0.70, 0.72, 0.8) * lerp(0.72, 1, smoothstep(4, 22, dist));
  if (k == BUSH || k == HEDGE) c.rgb *= c.g > c.r * 1.12 ? 0.62 : 1;
  if (k == SIGN) { float2 u = frac(t); if (u.x > 0.5 && u.y < 0.5) { c.rgb = T[ids.y].Sample(W, float2(u.x * 2 - 1, u.y * 2)).rgb; } hue = 1; }
  if (k == 0 || k == FENCE || k >= BRICK) {        // everything else: what is painted dark lies deeper, and there is a fine grain
    uint tw, th; T[NonUniformResourceIndex(id)].GetDimensions(tw, th); float2 e = max(1.0 / float2(tw, th), s.px * 0.75); const float3 Y = float3(0.3, 0.6, 0.1); float2 q = t * s.size;
    float hx = dot(T[NonUniformResourceIndex(id)].SampleGrad(W, t + float2(e.x, 0), du1, du2).rgb - T[NonUniformResourceIndex(id)].SampleGrad(W, t - float2(e.x, 0), du1, du2).rgb, Y), hy = dot(T[NonUniformResourceIndex(id)].SampleGrad(W, t + float2(0, e.y), du1, du2).rgb - T[NonUniformResourceIndex(id)].SampleGrad(W, t - float2(0, e.y), du1, du2).rgb, Y);
    float2 g = float2(hx, hy) * 0.034 / (2 * e * s.size); g = g / (1 + length(g) * 0.9); n = normalize(n - (gu / lu * g.x + gv / lv * g.y) * (BRICKY(k) ? 0.45 : 1)); ao *= lerp(0.8, 1, saturate(dot(c.rgb, Y) * 3));
    c.rgb *= 1 + near_ * (0.14 * (vn(q * 120) - 0.5) + 0.12 * (vn(q * 45 + 9) - 0.5));
  }
  if (k == BARK) {
    n = normalize(i.n); if (dot(n, N) < 0) n = -n; float e = max(0.0022, pix), deep_ = 1 - i.c.a, f0 = fade3(pix); float3 q = i.p * float3(1, 0.3, 1);
    float b0 = grain(q), bx = grain(q + float3(e, 0, 0)), by = grain(q + float3(0, e * 0.3, 0)), bz = grain(q + float3(0, 0, e)); float3 g = float3(bx - b0, by - b0, bz - b0) * 0.009 / e; g -= N * dot(g, N); n = normalize(n - g * f0);
    c.rgb = lerp(T[NonUniformResourceIndex(id)].SampleLevel(W, t, 5).rgb, c.rgb, 0.55) * lerp(1, 0.72 + 0.6 * b0, f0) * lerp(1.12, 0.42, deep_); ao *= lerp(1, 0.35, deep_);
  }
  float3 a = pow(saturate(c.rgb), 2.2) * hue; float thin = k == TREE || k == BUSH || k == HEDGE ? 0.25 : 0;
  if (k == WOODS) { n = float3(0, 1, 0); a *= 1.3; } else sh *= shadow(k == TREE || k == BUSH || k == HEDGE ? i.p + n * 0.35 : i.p, N);
  const bool built = k != TREE && k != BUSH && k != HEDGE && k != WOODS && k != GRASS && k != ROAD && k != BARK && k != STONES && k != GRAVEL, ground = k == PATH || k == KERB || k == SKIRT || k == STEP;
  if (built) {          // houses keep the painted colours: no more sun than those can take, and in the shade each side its own light
    a *= pow(0.35 + 0.65 * saturate(top), ground ? 0.5 : 1.25); sh *= ground ? 0.80 : 0.68; ao *= (ground ? 1.10 : 1.50) * (0.80 + 0.26 * saturate(dot(N, float3(0.35, 0.25, 0.90))) + 0.10 * saturate(N.x));
  }
  float3 col = lit(a, n, sh, ao, thin);
  if (glass > 0) {
    float3 r = reflect(v, n); float fr_ = 0.04 + 0.9 * pow(1 - saturate(-dot(v, n)), 5); float cl = smoothstep(0.45, 0.75, fbm(r.xz / max(r.y + 0.3, 0.2) * 1.4));
    float3 up = lerp(float3(0.16, 0.22, 0.14), lerp(float3(0.42, 0.62, 0.92), float3(0.95, 0.96, 0.98), cl * 0.7), smoothstep(-0.05, 0.12, r.y));
    float3 g = (k == DOOR ? float3(0.028, 0.030, 0.150) : float3(0.022, 0.070, 0.150)) * (0.7 + 0.7 * sh) + up * (0.07 + 0.75 * fr_) + pow(saturate(dot(r, sun.xyz)), 300) * 6 * sh; col = lerp(col, g, glass);
  }
  if (k == SIGN) col += pow(saturate(dot(reflect(v, n), sun.xyz)), 24) * 0.25 * sh;
  return float4(show(col, i.p), k == ROAD || cut_ < 0.1 ? c.a * i.c.a : 1);
#endif
}

// ---- clouds: heaps of balls with rough edges, looked through step by step. cloud: where, and half its width ----
struct K { float4 pos : SV_Position; float3 p : TEXCOORD0; nointerpolation uint id : TEXCOORD1; nointerpolation float4 c : TEXCOORD2; };
K cloud_vs(uint v : SV_VertexID, uint id : SV_InstanceID) {
  K o; float4 c = cloud[id]; id = (uint)(c.w / 256); c.w -= id * 256.0; float3 f = normalize(c.xyz - eye.xyz), r = normalize(cross(f, float3(0, 1, 0))), u = cross(r, f); float2 e = float2(v & 1 ? 1 : -1, v & 2 ? 1 : -1) * c.w * 1.2;
  o.p = c.xyz + r * e.x + u * e.y; o.pos = place(o.p); o.id = id; o.c = c; return o;
}
static float4 BALL[12];
float puff(float3 q, float seed, bool fine_) {      // q: in half widths; the bottom is flat
  float m = 0; for (int i = 0; i < 12; i++) { float3 d = q - BALL[i].xyz; d.y *= 1.15; float a = saturate(1 - dot(d, d) / (BALL[i].w * BALL[i].w)); m = max(m, a) + min(m, a) * 0.25; }
  if (m <= 0) return 0; float n = vn3(q * 5.0 + seed) * 0.50 + vn3(q * 11.0 + seed) * 0.28; if (fine_) n += vn3(q * 25.0 + seed) * 0.14 + vn3(q * 52.0 + seed) * 0.08; else n += 0.11;
  return saturate((m - (1 - n) * 0.62) * 4.0) * smoothstep(-0.21, -0.12, q.y + 0.16 * (n - 0.5));
}
float4 cloud_ps(K i) : SV_Target {
  float4 c = i.c; float3 d = normalize(i.p - eye.xyz), o = (eye.xyz - c.xyz) / c.w, to = sun.xyz; float2 r_ = normalize(c.xz - float2(-13, 6));        // its broad side faces the street
  d = float3(d.z * r_.x - d.x * r_.y, d.y, dot(d.xz, r_)); o = float3(o.z * r_.x - o.x * r_.y, o.y, dot(o.xz, r_)); to = float3(to.z * r_.x - to.x * r_.y, to.y, dot(to.xz, r_)); float seed = i.id * 17.0 + 3; int j;
  for (j = 0; j < 12; j++) {          // five along the bottom, the rest heaped on them, highest in the middle
    float r1 = h1(float2(seed, j)), r2 = h1(float2(seed + 5, j)), r3 = h1(float2(seed + 9, j)), r4 = h1(float2(seed + 13, j)), lean = h1(float2(seed + 21, 1)) * 0.36 - 0.18;
    float a = j < 5 ? (j - 2) * 0.33 + (r1 - 0.5) * 0.12 : (r1 * 2 - 1) * 0.52 + lean, big = 1 - 0.75 * a * a;
    BALL[j] = j < 5 ? float4(a, -0.13, (r3 - 0.5) * 0.24, lerp(0.24, 0.33, r4) * big + 0.03) : float4(a, lerp(-0.02, 0.22, r2) * (big * 1.3 - 0.3), (r3 - 0.5) * 0.44, lerp(0.17, 0.31, r4) * big);
  }
  float b = dot(o, d), cc = dot(o, o) - 1.1, disc = b * b - cc; if (disc <= 0) discard; float t0 = max(-b - sqrt(disc), 0), t1 = -b + sqrt(disc); const int N_ = 30; float dt = (t1 - t0) / N_, left = 1, sum = 0; float t = t0 + dt * h1(i.pos.xy);
  [loop] for (j = 0; j < N_ && left > 0.02; j++, t += dt) {
    float3 q = o + d * t; float den = puff(q, seed, true); if (den <= 0.003) continue;
    float toward = puff(q + to * 0.12, seed, false) + puff(q + to * 0.30, seed, false) * 1.3; float light = 0.42 * exp(-toward * 1.1) + 0.34 * saturate(0.42 + q.y * 2.0) + 0.24, take = 1 - exp(-den * dt * 18); sum += left * take * light; left *= 1 - take;
  }
  float a = 1 - left; if (a < 0.004) discard; float l = sum / a; float3 col = lerp(float3(0.50, 0.60, 0.80), float3(1.0, 0.995, 0.98), smoothstep(0.30, 0.92, l));
  float far_ = length((c.xz - float2(-13, 6))) / 640; col = lerp(col, float3(0.62, 0.79, 0.93), saturate(far_ - 0.25) * 0.5); return float4(col, a * (1 - smoothstep(0.88, 1.0, far_)) * 0.97);
}
// ---- a few birds: two wings of two parts and a body, circling high above the roofs ----
V bird_vs(uint v : SV_VertexID, uint id : SV_InstanceID) {
  V o = (V)0; float flock = id < 4 ? 0 : 1, one = id - flock * 4, t = eye.w, turn_ = flock ? -t * 0.1047198 : t * 0.0837758, a = turn_ + one * 0.11 + flock * 2.1 + 0.03 * sin(t * 0.5 + one * 2);
  float R = (flock ? 58 : 44) + one * 2.6 + 2 * sin(t * 0.35 + one * 1.7); float3 c = float3(-13, 0, 6) + float3(cos(a) * R, 0, sin(a) * R); c.y = 44 + flock * 13 + one * 1.1 + 2.2 * sin(t * 0.21 + one * 0.9 + flock);
  float3 f = float3(-sin(a), 0, cos(a)) * (flock ? -1 : 1), s = float3(f.z, 0, -f.x), up = float3(0, 1, 0); float beat = smoothstep(-0.35, 0.25, sin(t * 0.8 + id * 1.3)), w = sin(t * 11 + id * 2.1), up1 = lerp(0.18, w * 0.75, beat), up2 = lerp(0.05, sin(t * 11 + id * 2.1 - 0.9) * 0.9, beat);
  // corners: along the wing, forward, which wing
  static const float2 L[21] = {float2(0, 0.10), float2(0, -0.10), float2(0.28, 0.13), float2(0.28, 0.13), float2(0, -0.10), float2(0.28, -0.05), float2(0.28, 0.13), float2(0.28, -0.05), float2(0.62, -0.08),
    float2(0, 0.10), float2(0, -0.10), float2(0.28, 0.13), float2(0.28, 0.13), float2(0, -0.10), float2(0.28, -0.05), float2(0.28, 0.13), float2(0.28, -0.05), float2(0.62, -0.08), float2(0, 0.30), float2(0.05, -0.32), float2(-0.05, -0.32)};
  float2 l = L[v]; float side = v < 9 ? 1 : v < 18 ? -1 : 1, x = abs(l.x), h = v >= 18 ? 0 : min(x, 0.28) * up1 + max(x - 0.28, 0) * up2; float3 p = c + (s * (l.x * side) + f * l.y + up * h) * 1.25;
  o.p = p; o.pos = place(p); o.n = up; o.c = float4(lerp(float3(0.16, 0.17, 0.20), float3(0.34, 0.36, 0.40), saturate(x * 1.4)), 1); return o;
}
float4 bird_ps(V i) : SV_Target { float d = distance(i.p, eye.xyz); return float4(lerp(i.c.rgb, float3(0.42, 0.62, 0.86), saturate(d * 0.0022)), 1); }
void psdepth(V i) { uint k = i.x >> 24; if (k == BLOB || k == WOODS || k == ROAD) discard; clip(T[NonUniformResourceIndex(i.x & 0xFFFFFF)].Sample(W, i.t).a - cut_); }
)HLSL";
