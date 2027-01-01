// Soft shadows in the rooms (r_room in gx_d3d12.cpp), worked out from the finished picture's depth: darker where things meet, and
// below whatever stands in the way of the light from above. First the distances at half
// size, which are much quicker to look around in, then the shadows from those, then smoothed and laid over the picture.
static const char* const HLSL_ROOM = R"HLSL(
cbuffer C : register(b0) { float4 A, D, up; };      // A: place in the picture = xy * place / distance + zw; D: depth = x + y / distance, z: strength
cbuffer B : register(b1) { float4 rect; int zsrc, half_; int2 size; };
Texture2D<float4> T[] : register(t0);
float4 vs(uint id : SV_VertexID) : SV_Position { float2 u = float2((id << 1) & 2, id & 2); return float4(u * float2(2, -2) + float2(-1, 1), 0, 1); }
float raw(int2 p) { float d = T[zsrc].Load(int3(clamp(p, 0, size - 1), 0)).r; return d > 0.99999 ? 1e6 : D.y / min(d - D.x, -1e-7 * sign(-D.y) ); }
float away(int2 p) { return T[zsrc].Load(int3(clamp(p, 0, size - 1), 0)).r; }       // with the half-size distances as zsrc, and their size
float halve(float4 at : SV_Position) : SV_Target { return raw(int2(at.xy) * 2); }
float3 spot(int2 p) { float w = away(p); float2 n = (float2(p) + 0.5) / size * float2(2, -2) + float2(-1, 1); return float3((n - A.zw) / A.xy * w, -w); }
int2 pixel(float3 v) { float2 n = v.xy / -v.z * A.xy + A.zw; return int2((n * float2(0.5, -0.5) + 0.5) * size); }
float3 facing(int2 p, float3 c) {
  float3 l = c - spot(p - int2(1, 0)), r = spot(p + int2(1, 0)) - c, u = c - spot(p - int2(0, 1)), d = spot(p + int2(0, 1)) - c;
  float3 n = normalize(cross(abs(l.z) < abs(r.z) ? l : r, abs(u.z) < abs(d.z) ? u : d)); return dot(n, c) > 0 ? -n : n;
}
float2 shade(float4 at : SV_Position) : SV_Target {
  int2 h = int2(at.xy), p = h; float3 c = spot(p); if (-c.z > 1e5) return float2(1, 1e6);
  float w = -c.z; float3 n = facing(p, c); c += n * 0.004 * w; uint q = (h.x & 3) + (h.y & 3) * 4; q = (q * 7 + 3) & 15; float turn = q / 16.0;
  // corners: how much of what is around stands up from this surface
  const float R = 0.55; float o = 0; float2 reach = R * abs(A.xy) / w * 0.5 * size; reach = min(reach, 0.25 * size);
  for (int i = 0; i < 12; i++) {
    float a = (i + turn) * 2.39996, r = (i + 0.5 + turn * 0.5) / 12.5; float3 v = spot(p + int2(float2(cos(a), sin(a)) * reach * r)) - c; float l = dot(v, v);
    o += max(0, dot(v, n) - 0.02) / (l + 0.02) * saturate(1 - l / (R * R)) * 0.42;
  }
  float ao = 1 - 0.60 * saturate(o / 12 * 2.6);
  // from above: three ways up through the picture, a little apart, so that the edge gets softer the higher the thing is
  float top = smoothstep(0.35, 0.80, dot(n, up.xyz)), dark = 0;
  if (top > 0) {
    float3 s = normalize(cross(up.xyz, float3(0.31, 0.2, 0.93))), t = cross(up.xyz, s);
    for (int k = 0; k < 4; k++) {
      float a = (k + turn) * 1.5708, r = 0.42 * sqrt((k * 0.25) + turn * 0.25); float3 d = up.xyz + (s * cos(a) + t * sin(a)) * r; float hit = 0;
      for (int j = 0; j < 16; j++) {
        float f = (j + frac(turn * 5 + k * 0.37)) / 16; f = f * f * 1.9 + 0.03; float3 v = c + d * f; if (v.z > -0.05) break; int2 e = pixel(v); if (any(e < 0) || any(e >= size)) break;
        float g = -v.z - away(e); if (g > 0.015 + 0.004 * w && g < 0.55) { hit = 1 - 0.45 * f / 1.93; break; }
      }
      dark += hit;
    }
  }
  return float2(ao * (1 - 0.62 * top * dark / 4), w);
}
float4 lay(float4 at : SV_Position) : SV_Target {
  int2 p = int2(at.xy); float w = raw(p); if (w > 1e5) return 1; int2 h = p / 2; float s = 0, n = 1e-5;
  for (int y = -2; y < 2; y++) for (int x = -2; x < 2; x++) { float2 a = T[half_].Load(int3(clamp(h + int2(x, y) + (p & 1), 0, size / 2 - 1), 0)).rg; float k = exp(-abs(a.y - w) / w * 60) + 1e-4; s += a.x * k; n += k; }
  float v = lerp(1, s / n, D.z * saturate(1.6 - w / 30)); return float4(pow(v, 1.0), pow(v, 1.06), pow(v, 1.04), 1);
}
)HLSL";
