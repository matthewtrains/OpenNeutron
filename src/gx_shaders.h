// HLSL sources. The pixel shader interprets TEV state directly, so nothing ever waits for a compiler. The same source
// with the state filled in (SPECIAL, see special_source) is compiled in the background and takes over when ready.
static const char* const HLSL_GX = R"HLSL(
cbuffer PC : register(b0) {
  int4 stage_[16]; int4 ksel_[16]; int4 creg[4]; int4 konst[4]; int4 texi[8]; float4 tscale[8];
  int4 indmtx[3]; int4 indmtx2[3]; int4 indref_[4]; int4 misc; int4 fogc; float4 fog; int4 ztex;
};
#ifdef SPECIAL
static const int4 stage[16] = {STAGES}; static const int4 ksel[16] = {KSELS}; static const int4 indref[4] = {INDREFS};
#define LOOP [unroll]
#else
#define stage stage_
#define ksel ksel_
#define indref indref_
#define NSTAGE misc.x
#define NIND misc.y
#define ALPHAF misc.z
#define DSTA misc.w
#define FOGW fogc.w
#define LOOP [loop]
#endif
Texture2D<float4> T[] : register(t0);
SamplerState S[256] : register(s0);
struct VO { float4 pos : SV_Position; float4 c0 : COLOR0; float4 c1 : COLOR1;
  float3 t0 : TEXCOORD0; float3 t1 : TEXCOORD1; float3 t2 : TEXCOORD2; float3 t3 : TEXCOORD3;
  float3 t4 : TEXCOORD4; float3 t5 : TEXCOORD5; float3 t6 : TEXCOORD6; float3 t7 : TEXCOORD7;
  float2 clip : SV_ClipDistance0; };
struct VI { float4 pos : POSITION; float2 clip : CLIP; float4 c0 : COLOR0; float4 c1 : COLOR1;
  float3 t0 : TEXCOORD0; float3 t1 : TEXCOORD1; float3 t2 : TEXCOORD2; float3 t3 : TEXCOORD3;
  float3 t4 : TEXCOORD4; float3 t5 : TEXCOORD5; float3 t6 : TEXCOORD6; float3 t7 : TEXCOORD7; };
VO vs(VI i) { VO o; o.pos = i.pos; o.clip = i.clip; o.c0 = i.c0; o.c1 = i.c1;
  o.t0 = i.t0; o.t1 = i.t1; o.t2 = i.t2; o.t3 = i.t3; o.t4 = i.t4; o.t5 = i.t5; o.t6 = i.t6; o.t7 = i.t7; return o; }

static float2 uv[8]; static float2 dx[8]; static float2 dy[8];
int4 samp(int map, float2 c, int coord) {
  int4 t = texi[map]; float2 s = 1.0 / float2(t.zw);
  return int4(round(T[t.x].SampleGrad(S[t.y], c * s, dx[coord] * s, dy[coord] * s) * 255.0));
}
int4 swz(int4 c, int t) { int a[4] = {c.r, c.g, c.b, c.a}; return int4(a[t & 3], a[(t >> 2) & 3], a[(t >> 4) & 3], a[(t >> 6) & 3]); }
int kscalar(int s) {
  if (s < 8) { static const int k[8] = {255, 223, 191, 159, 128, 96, 64, 32}; return k[s]; }
  if (s < 16) return 0;
  int4 v = konst[s & 3]; int c = (s - 16) >> 2; return c == 0 ? v.r : c == 1 ? v.g : c == 2 ? v.b : v.a;
}
int3 kcolor(int s) { if (s >= 12 && s < 16) return konst[s - 12].rgb; return kscalar(s).xxx; }
int wrapi(int v, int m) { static const int w[8] = {0, 256 * 128, 128 * 128, 64 * 128, 32 * 128, 16 * 128, 0, 0};
  if (m == 0) return v; if (m >= 6) return 0; int n = w[m]; return v & (n - 1); }
bool cmpa(int f, int a, int r) { return f == 7 || (f == 1 && a < r) || (f == 2 && a == r) || (f == 3 && a <= r) || (f == 4 && a > r) || (f == 5 && a != r) || (f == 6 && a >= r); }
int3 combine(int3 a, int3 b, int3 c, int3 d, int env) {
  int bias = (env >> 16) & 3, op = (env >> 18) & 1, clampv = (env >> 19) & 1, sc = (env >> 20) & 3; int3 r;
  int sh = sc == 1 ? 1 : sc == 2 ? 2 : 0; int3 cc = c + (c >> 7);
  int3 l = (((a << 8) + (b - a) * cc) << sh) + (sc == 3 ? 0 : (op ? 127 : 128)); l >>= 8;
  int3 base = (d + (bias == 1 ? 128 : bias == 2 ? -128 : 0)) << sh;
  r = op ? base - l : base + l; if (sc == 3) r >>= 1;
  return clampv ? clamp(r, 0, 255) : clamp(r, -1024, 1023);
}
struct PO { float4 c : SV_Target0; float4 a : SV_Target1; };
PO ps(VO i) {
  float3 q[8] = {i.t0, i.t1, i.t2, i.t3, i.t4, i.t5, i.t6, i.t7};
  [unroll] for (int k = 0; k < 8; k++) { uv[k] = q[k].xy / (q[k].z == 0 ? 1 : q[k].z) * tscale[k].xy; dx[k] = ddx(uv[k]); dy[k] = ddy(uv[k]); }
  int4 ras0 = int4(round(i.c0 * 255.0)), ras1 = int4(round(i.c1 * 255.0));
  int4 r[4] = {creg[0], creg[1], creg[2], creg[3]};
  int3 ind[4] = {int3(0,0,0), int3(0,0,0), int3(0,0,0), int3(0,0,0)};
  LOOP for (int n = 0; n < NIND; n++) {
    int4 f = indref[n]; ind[n] = samp(f.x, uv[f.y] / float2(1 << f.z, 1 << f.w), f.y).abg;
  }
  int2 prevtc = int2(0, 0); int bump = 0; int4 tex = int4(0, 0, 0, 0);
  LOOP for (int s = 0; s < NSTAGE; s++) {
    int4 st = stage[s]; int map = st.z & 7, co = (st.z >> 4) & 7, ch = (st.z >> 12) & 7, id = st.w;
    float2 tc = uv[co];
    if (id != 0) {
      int bt = id & 3, fmt = (id >> 2) & 3, bs = (id >> 4) & 7, mid = (id >> 9) & 15; int3 v = ind[bt];
      int ba = (id >> 7) & 3; if (ba) { int e = ba == 1 ? v.x : ba == 2 ? v.y : v.z; bump = fmt == 0 ? e & 0xF8 : fmt == 1 ? (e << 5) & 0xE0 : fmt == 2 ? (e << 4) & 0xF0 : (e << 3) & 0xF8; }
      int m = fmt == 0 ? 255 : fmt == 1 ? 31 : fmt == 2 ? 15 : 7; v = fmt == 0 ? v : (v >> (8 - (fmt == 1 ? 5 : fmt == 2 ? 4 : 3)));
      v &= m; int bv = fmt == 0 ? -128 : 1; v += int3((bs & 1) ? bv : 0, (bs & 2) ? bv : 0, (bs & 4) ? bv : 0);
      int2 off = int2(0, 0); int2 base = int2(floor(tc * 128.0));
      if (mid & 3) {
        int mi = (mid & 3) - 1, kind = mid >> 2; int4 A = indmtx[mi], B = indmtx2[mi]; int sft = A.w;
        if (kind == 0) off = int2(A.x * v.x + A.y * v.y + A.z * v.z, B.x * v.x + B.y * v.y + B.z * v.z) >> 3;
        else if (kind == 1) off = (base * v.x) >> 8; else if (kind == 2) off = (base * v.y) >> 8;
        off = sft >= 0 ? off >> min(sft, 31) : off << min(-sft, 31);
      }
      int2 w = int2(wrapi(base.x, (id >> 13) & 7), wrapi(base.y, (id >> 16) & 7));
      int2 res = w + off; if ((id >> 20) & 1) res += prevtc; prevtc = res;
      tc = float2(res) / 128.0 + (((id >> 13) & 63) == 0 ? frac(tc * 128.0) / 128.0 : 0);
    }
    if ((st.z >> 8) & 1) tex = samp(map, tc, co); else tex = int4(255, 255, 255, 255);
    int4 rc = ch == 0 ? ras0 : ch == 1 ? ras1 : ch == 5 ? bump.xxxx : ch == 6 ? (bump | (bump >> 5)).xxxx : int4(0, 0, 0, 0);
    rc = swz(rc, ksel[s].z); int4 tx = swz(tex, ksel[s].w);
    int3 kc = kcolor(ksel[s].x); int ka = kscalar(ksel[s].y);
    int3 ci[16] = {r[0].rgb, r[0].aaa, r[1].rgb, r[1].aaa, r[2].rgb, r[2].aaa, r[3].rgb, r[3].aaa, tx.rgb, tx.aaa, rc.rgb, rc.aaa,
                   int3(255, 255, 255), int3(128, 128, 128), kc, int3(0, 0, 0)};
    int ai[8] = {r[0].a, r[1].a, r[2].a, r[3].a, tx.a, rc.a, ka, 0};
    int ce = st.x, ae = st.y;
    int3 a = ci[(ce >> 12) & 15] & 255, b = ci[(ce >> 8) & 15] & 255, c = ci[(ce >> 4) & 15] & 255, d = ci[ce & 15];
    int aa = ai[(ae >> 13) & 7] & 255, ab = ai[(ae >> 10) & 7] & 255, ac = ai[(ae >> 7) & 7] & 255, ad = ai[(ae >> 4) & 7];
    int3 oc; int oa;
    if (((ce >> 16) & 3) == 3) {
      int md = (ce >> 20) & 3, eq = (ce >> 18) & 1; bool3 t;
      if (md == 3) t = eq ? a == b : a > b;
      else { int x = md == 0 ? a.r : md == 1 ? a.r | a.g << 8 : a.r | a.g << 8 | a.b << 16, y = md == 0 ? b.r : md == 1 ? b.r | b.g << 8 : b.r | b.g << 8 | b.b << 16; t = (eq ? x == y : x > y).xxx; }
      oc = d + (t ? c : int3(0, 0, 0)); oc = ((ce >> 19) & 1) ? clamp(oc, 0, 255) : clamp(oc, -1024, 1023);
    } else oc = combine(a, b, c, d, ce);
    if (((ae >> 16) & 3) == 3) {
      int md = (ae >> 20) & 3, eq = (ae >> 18) & 1, x, y;
      if (md == 3) { x = aa; y = ab; } else { x = md == 0 ? a.r : md == 1 ? a.r | a.g << 8 : a.r | a.g << 8 | a.b << 16; y = md == 0 ? b.r : md == 1 ? b.r | b.g << 8 : b.r | b.g << 8 | b.b << 16; }
      oa = ad + ((eq ? x == y : x > y) ? ac : 0); oa = ((ae >> 19) & 1) ? clamp(oa, 0, 255) : clamp(oa, -1024, 1023);
    } else oa = combine(aa.xxx, ab.xxx, ac.xxx, ad.xxx, ae).x;
    int cd = (ce >> 22) & 3, adst = (ae >> 22) & 3;
    [unroll] for (int w2 = 0; w2 < 4; w2++) { if (w2 == cd) r[w2].rgb = oc; if (w2 == adst) r[w2].a = oa; }
  }
  int ls = NSTAGE - 1; int4 o; int lc = (stage[ls].x >> 22) & 3, la = (stage[ls].y >> 22) & 3;
  o.rgb = r[lc].rgb & 255; o.a = r[la].a & 255;
  int at = misc.z; bool p0 = cmpa((ALPHAF >> 16) & 7, o.a, at & 255), p1 = cmpa((ALPHAF >> 19) & 7, o.a, (at >> 8) & 255); int lg = (ALPHAF >> 22) & 3;
  bool keep = lg == 0 ? (p0 && p1) : lg == 1 ? (p0 || p1) : lg == 2 ? (p0 != p1) : (p0 == p1);
  if (!keep) discard;
  int fs = FOGW & 7;
  if (fs != 0) {
    float z = i.pos.z * 16777216.0, ze = (FOGW & 8) ? fog.x * z / 16777216.0 : fog.x * 16777216.0 / max(fog.y - floor(z / fog.z), 1.0);
    float f = saturate(ze - fog.w); f = fs == 4 ? 1 - exp2(-8 * f) : fs == 5 ? 1 - exp2(-8 * f * f) : fs == 6 ? exp2(-8 * (1 - f)) : fs == 7 ? exp2(-8 * (1 - f) * (1 - f)) : f;
    o.rgb = int3(round(lerp(float3(o.rgb), float3(fogc.rgb), f)));
  }
  PO po; po.c = float4(o) / 255.0; po.a = po.c.aaaa; if ((DSTA >> 8) & 1) po.c.a = (misc.w & 255) / 255.0; return po;
}
)HLSL";

static const char* const HLSL_BLIT = R"HLSL(
cbuffer B : register(b1) { float4 rect; int src; int mode; int2 pad; };
Texture2D<float4> T[] : register(t0);
SamplerState LS : register(s0, space1);
struct V { float4 p : SV_Position; float2 t : TEXCOORD0; };
V vs(uint id : SV_VertexID) { V o; float2 u = float2((id << 1) & 2, id & 2); o.p = float4(u * float2(2, -2) + float2(-1, 1), 0, 1); o.t = lerp(rect.xy, rect.zw, u); return o; }
float4 ps(V i) : SV_Target {
  float4 c = T[src].SampleLevel(LS, i.t, 0);
  float y = dot(c.rgb, float3(0.257, 0.504, 0.098)) + 16.0 / 255.0;
  uint z = (uint)min(c.r * 16777216.0, 16777215.0); float3 zb = float3((z >> 16) & 255, (z >> 8) & 255, z & 255) / 255.0;
  switch (mode) {
  case 0: return float4(c.rgb, 1); case 1: return c; case 2: return y.xxxx; case 3: return float4(y.xxx, c.a);
  case 4: return c.aaaa; case 5: return c.rrrr; case 6: return c.gggg; case 7: return c.bbbb;
  case 8: return float4(c.rrr, c.a); case 9: return float4(c.rrr, c.g); case 10: return float4(c.ggg, c.b);
  case 11: return float4(zb, 1); case 12: return float4(zb.yyy, zb.x); case 13: return zb.xxxx;
  }
  return c;
}
)HLSL";

static const char* const HLSL_QUAD = R"HLSL(
cbuffer B : register(b1) { float4 rect; uint colour; int src; int mode; int pad; };
Texture2D<float4> T[] : register(t0);
SamplerState LS : register(s0, space1);
struct V { float4 p : SV_Position; float2 t : TEXCOORD0; };
V vs(uint id : SV_VertexID) { static const float2 q[6] = {{0,0},{1,0},{0,1},{0,1},{1,0},{1,1}}; V o; o.t = q[id]; o.p = float4(lerp(rect.xy, rect.zw, o.t), 0, 1); return o; }
float4 ps(V i) : SV_Target {
  float4 c = float4(colour & 255, colour >> 8 & 255, colour >> 16 & 255, colour >> 24) / 255.0;
  if (mode == 1) c.a *= T[src].SampleLevel(LS, i.t, 0).r;
  if (mode == 2) c.a *= 1 - abs(2 * i.t.x - 1);
  return c;
}
)HLSL";
