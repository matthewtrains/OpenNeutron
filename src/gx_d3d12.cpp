// Direct3D 12 renderer for the GX front end.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cmath>
#include <string>
#include <deque>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>
#include <future>
#include <cstdio>
#include <cstdlib>
#include "gx_internal.h"
#include "gx_shaders.h"
#include "outside_shader.h"
#include "room_shader.h"
using Microsoft::WRL::ComPtr;

namespace {
const int FRAMES = 3, MAX_TEX = 8192, SRV_EFB = MAX_TEX, SRV_DEPTH = MAX_TEX + 2, SRV_ROOM = MAX_TEX + 4, SRV_FAR = MAX_TEX + 5;
const UINT64 UPLOAD = 96ull << 20;
int SX = 3, SY = 3;         // drawn pixels for each of the console's, across and down
struct Frame { ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12Resource> up; u8* map; UINT64 off, fence; };
struct Texture { ComPtr<ID3D12Resource> r; int w, h, rtv; D3D12_RESOURCE_STATES st; bool sharp; };
struct Trash { UINT64 fence; ComPtr<ID3D12Resource> r; int id, rtv; u32 frame; };
ComPtr<ID3D12Device> dev; ComPtr<ID3D12CommandQueue> q; ComPtr<ID3D12GraphicsCommandList> cl; ComPtr<IDXGISwapChain3> sc; ComPtr<ID3D12Fence> fence;
HANDLE evt; UINT64 fval = 0; Frame fr[FRAMES]; int fi = 0; HWND wnd; int bbw, bbh; bool tearing, resize_req; UINT sc_flags; HANDLE sc_ready; bool sc_turn;
ComPtr<ID3D12DescriptorHeap> srvh, smph, rtvh, dsvh; UINT srvs, smps, rtvs, dsvs;
ComPtr<ID3D12RootSignature> rs; ComPtr<ID3D12Resource> efb[2], depth[2], bb[3]; ComPtr<ID3DBlob> gvs, gps, bvs, bps;
D3D12_RESOURCE_STATES efb_st[2], depth_st[2]; int cx = 0;    // two frame buffers: the game's, and one for pictures in between
std::unordered_map<u64, ComPtr<ID3D12PipelineState>> psos; ComPtr<ID3D12PipelineState> blit_pso, quad_pso; int quad_w, quad_h;
std::vector<Texture> tex; std::vector<int> free_ids, free_rtv; std::vector<Trash> trash; std::unordered_map<u64, int> samplers;
bool bound = false; u64 last_pso; int cur_blit = 0;
enum { RTV_EFB = 0, RTV_BB = 1, RTV_CAP = 4, RTV_EFB2 = 5, RTV_LOOK = 6, RTV_OFF = 7, RTV_ROOM = 8, RTV_FAR = 9, RTV_TEX = 10, RTV_MAX = 256 };

bool ck(HRESULT h, const char* what) { if (SUCCEEDED(h)) return true; rt_log("d3d12: %s failed (%08X)", what, (unsigned)h); if (dev && dev->GetDeviceRemovedReason() != S_OK) { rt_log("d3d12: device removed (%08X)", (unsigned)dev->GetDeviceRemovedReason()); g_quit = 2; } return false; }
bool keep(const Trash& t) { return g_smooth && t.frame >= g_smooth_keep; }
D3D12_CPU_DESCRIPTOR_HANDLE cpu(ID3D12DescriptorHeap* h, int i, UINT s) { auto d = h->GetCPUDescriptorHandleForHeapStart(); d.ptr += (SIZE_T)i * s; return d; }
void barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES& s, D3D12_RESOURCE_STATES n) {
    if (s == n) return; D3D12_RESOURCE_BARRIER b = {}; b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, s, n}; cl->ResourceBarrier(1, &b); s = n;
}
void begin() {
    Frame& f = fr[fi];
    if (fence->GetCompletedValue() < f.fence) { fence->SetEventOnCompletion(f.fence, evt); WaitForSingleObject(evt, 5000); }
    UINT64 done = fence->GetCompletedValue(); size_t k = 0;
    for (auto& t : trash) if (t.fence <= done && !keep(t)) { if (t.id >= 0) free_ids.push_back(t.id); if (t.rtv >= 0) free_rtv.push_back(t.rtv); } else trash[k++] = t;
    trash.resize(k);
    f.off = 0; f.alloc->Reset(); cl->Reset(f.alloc.Get(), nullptr); bound = false;
    ID3D12DescriptorHeap* h[2] = {srvh.Get(), smph.Get()}; cl->SetDescriptorHeaps(2, h); cl->SetGraphicsRootSignature(rs.Get());
    cl->SetGraphicsRootDescriptorTable(1, srvh->GetGPUDescriptorHandleForHeapStart()); cl->SetGraphicsRootDescriptorTable(2, smph->GetGPUDescriptorHandleForHeapStart());
}
void submit() {
    ck(cl->Close(), "command list"); ID3D12CommandList* l = cl.Get(); q->ExecuteCommandLists(1, &l); q->Signal(fence.Get(), ++fval); fr[fi].fence = fval; fi = (fi + 1) % FRAMES;
}
void wait_idle() { q->Signal(fence.Get(), ++fval); fence->SetEventOnCompletion(fval, evt); WaitForSingleObject(evt, 5000); }
UINT64 alloc_up(UINT64 n, UINT64 al) {
    UINT64 o = (fr[fi].off + al - 1) & ~(al - 1);
    if (o + n > UPLOAD) { submit(); begin(); o = 0; }
    fr[fi].off = o + n; return o;
}
ComPtr<ID3D12Resource> make(D3D12_HEAP_TYPE t, const D3D12_RESOURCE_DESC& d, D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE* cv = nullptr) {
    D3D12_HEAP_PROPERTIES hp = {}; hp.Type = t; ComPtr<ID3D12Resource> r; ck(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, s, cv, IID_PPV_ARGS(&r)), "resource"); return r;
}
D3D12_RESOURCE_DESC buf(UINT64 n) { D3D12_RESOURCE_DESC d = {}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = n; d.Height = d.DepthOrArraySize = d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; return d; }
D3D12_RESOURCE_DESC img(int w, int h, int l, DXGI_FORMAT f, D3D12_RESOURCE_FLAGS fl) { D3D12_RESOURCE_DESC d = {}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = (UINT16)l; d.Format = f; d.SampleDesc.Count = 1; d.Flags = fl; return d; }
void srv(ID3D12Resource* r, int slot, DXGI_FORMAT f, int only = -1) { D3D12_SHADER_RESOURCE_VIEW_DESC s = {}; s.Format = f; s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; if (only >= 0) s.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(only, only, only, only); s.Texture2D.MipLevels = (UINT)-1; dev->CreateShaderResourceView(r, &s, cpu(srvh.Get(), slot, srvs)); }
ComPtr<ID3DBlob> compile(const char* src, const char* e, const char* t, UINT opt = D3DCOMPILE_OPTIMIZATION_LEVEL1) {
    ComPtr<ID3DBlob> b, err; HRESULT h = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, e, t, opt | D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES, 0, &b, &err);
    if (FAILED(h)) rt_log("shader %s: %s", e, err ? (const char*)err->GetBufferPointer() : "?"); return b;
}
void make_backbuffers() {
    DXGI_SWAP_CHAIN_DESC1 d; sc->GetDesc1(&d); bbw = d.Width; bbh = d.Height;
    for (int i = 0; i < 3; i++) { sc->GetBuffer(i, IID_PPV_ARGS(&bb[i])); dev->CreateRenderTargetView(bb[i].Get(), nullptr, cpu(rtvh.Get(), RTV_BB + i, rtvs)); }
}
D3D12_CPU_DESCRIPTOR_HANDLE efb_rtv() { return cpu(rtvh.Get(), cx ? RTV_EFB2 : RTV_EFB, rtvs); }
D3D12_CPU_DESCRIPTOR_HANDLE efb_dsv() { return cpu(dsvh.Get(), cx, dsvs); }
void bind_efb() {
    barrier(efb[cx].Get(), efb_st[cx], D3D12_RESOURCE_STATE_RENDER_TARGET); barrier(depth[cx].Get(), depth_st[cx], D3D12_RESOURCE_STATE_DEPTH_WRITE);
    if (bound) return;
    auto r = efb_rtv(), d = efb_dsv(); cl->OMSetRenderTargets(1, &r, FALSE, &d);
    D3D12_VIEWPORT v = {0, 0, (float)(EFB_W * SX), (float)(EFB_H * SY), 0, 1}; cl->RSSetViewports(1, &v);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); bound = true; last_pso = ~0ull;
}
ComPtr<ID3D12PipelineState> make_pso(const GxDrawState* s, ID3DBlob* gps) {
    static const D3D12_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0}, {"CLIP", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16}, {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 24}, {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 28},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 32}, {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 44}, {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 56}, {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32_FLOAT, 0, 68},
        {"TEXCOORD", 4, DXGI_FORMAT_R32G32B32_FLOAT, 0, 80}, {"TEXCOORD", 5, DXGI_FORMAT_R32G32B32_FLOAT, 0, 92}, {"TEXCOORD", 6, DXGI_FORMAT_R32G32B32_FLOAT, 0, 104}, {"TEXCOORD", 7, DXGI_FORMAT_R32G32B32_FLOAT, 0, 116}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {}; d.pRootSignature = rs.Get(); d.VS = {gvs->GetBufferPointer(), gvs->GetBufferSize()}; d.PS = {gps->GetBufferPointer(), gps->GetBufferSize()};
    d.InputLayout = {il, 12}; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; d.NumRenderTargets = 1; d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; d.DSVFormat = DXGI_FORMAT_D32_FLOAT; d.SampleDesc.Count = 1; d.SampleMask = ~0u;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = s->cull == 1 ? D3D12_CULL_MODE_BACK : s->cull == 2 ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_NONE; d.RasterizerState.DepthClipEnable = FALSE;
    static const D3D12_COMPARISON_FUNC cf[8] = {D3D12_COMPARISON_FUNC_NEVER, D3D12_COMPARISON_FUNC_LESS, D3D12_COMPARISON_FUNC_EQUAL, D3D12_COMPARISON_FUNC_LESS_EQUAL, D3D12_COMPARISON_FUNC_GREATER, D3D12_COMPARISON_FUNC_NOT_EQUAL, D3D12_COMPARISON_FUNC_GREATER_EQUAL, D3D12_COMPARISON_FUNC_ALWAYS};
    d.DepthStencilState.DepthEnable = s->zmode & 1; d.DepthStencilState.DepthFunc = cf[s->zmode >> 1 & 7]; d.DepthStencilState.DepthWriteMask = (s->zmode >> 4 & 1) ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    auto& b = d.BlendState.RenderTarget[0]; u32 m = s->blend; bool en = m & 1, sub = m >> 11 & 1;
    D3D12_BLEND da = s->has_alpha ? D3D12_BLEND_DEST_ALPHA : D3D12_BLEND_ONE, ida = s->has_alpha ? D3D12_BLEND_INV_DEST_ALPHA : D3D12_BLEND_ZERO;
    D3D12_BLEND sf[8] = {D3D12_BLEND_ZERO, D3D12_BLEND_ONE, D3D12_BLEND_DEST_COLOR, D3D12_BLEND_INV_DEST_COLOR, D3D12_BLEND_SRC1_ALPHA, D3D12_BLEND_INV_SRC1_ALPHA, da, ida};
    D3D12_BLEND df[8] = {D3D12_BLEND_ZERO, D3D12_BLEND_ONE, D3D12_BLEND_SRC_COLOR, D3D12_BLEND_INV_SRC_COLOR, D3D12_BLEND_SRC1_ALPHA, D3D12_BLEND_INV_SRC1_ALPHA, da, ida};
    auto af = [](D3D12_BLEND x) { return x == D3D12_BLEND_DEST_COLOR ? D3D12_BLEND_DEST_ALPHA : x == D3D12_BLEND_INV_DEST_COLOR ? D3D12_BLEND_INV_DEST_ALPHA : x == D3D12_BLEND_SRC_COLOR ? D3D12_BLEND_SRC1_ALPHA : x == D3D12_BLEND_INV_SRC_COLOR ? D3D12_BLEND_INV_SRC1_ALPHA : x; };
    b.BlendEnable = en || sub; b.SrcBlend = sub ? D3D12_BLEND_ONE : sf[m >> 8 & 7]; b.DestBlend = sub ? D3D12_BLEND_ONE : df[m >> 5 & 7]; b.BlendOp = b.BlendOpAlpha = sub ? D3D12_BLEND_OP_REV_SUBTRACT : D3D12_BLEND_OP_ADD;
    b.SrcBlendAlpha = af(b.SrcBlend); b.DestBlendAlpha = af(b.DestBlend);
    if (s->dst_alpha) { b.SrcBlendAlpha = D3D12_BLEND_ONE; b.DestBlendAlpha = D3D12_BLEND_ZERO; b.BlendOpAlpha = D3D12_BLEND_OP_ADD; }
    b.LogicOp = D3D12_LOGIC_OP_NOOP; b.RenderTargetWriteMask = ((m >> 3 & 1) ? 7 : 0) | ((m >> 4 & 1) && s->has_alpha ? 8 : 0);
    if (!en && !sub && (m >> 1 & 1)) { u32 lo = m >> 12 & 15; if (lo == 5) b.RenderTargetWriteMask = 0; else if (lo != 3) rt_log("gx: logic op %u approximated as copy", lo); }
    ComPtr<ID3D12PipelineState> p; ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&p)), "pipeline"); return p;
}
ID3D12PipelineState* pso(const GxDrawState* s, u64 key) {
    auto it = psos.find(key); if (it != psos.end()) return it->second.Get();
    auto p = make_pso(s, gps.Get()); psos[key] = p; return p.Get();
}

// ---- shaders for one TEV state, compiled in the background ----
struct Special { s32 stage[16][4], ksel[16][4], indref[4][4], nstage, nind, alphaf, dsta, fogw; };
struct Job { u64 key, shader; GxDrawState st; Special sp; };
struct Worker {     // everything below m is shared with the compiling threads
    std::mutex m; std::condition_variable cv; std::deque<Job> jobs; std::unordered_map<u64, ComPtr<ID3DBlob>> code; std::unordered_map<u64, ComPtr<ID3D12PipelineState>> done; bool stop = false;
    std::vector<std::thread> threads;
} wk;
std::unordered_map<u64, ID3D12PipelineState*> special; int n_special; bool no_special; u64 drew_special, drew_general;
void special_of(const GxPixelConst* pc, Special& k) {
    memset(&k, 0, sizeof k); k.nstage = pc->misc[0]; k.nind = pc->misc[1]; k.alphaf = pc->misc[2] & 0xFF0000; k.dsta = pc->misc[3] & 0x100; k.fogw = pc->fogc[3] & 7 ? pc->fogc[3] : 0;
    memcpy(k.stage, pc->stage, k.nstage * 16); memcpy(k.ksel, pc->ksel, k.nstage * 16); memcpy(k.indref, pc->indref, k.nind * 16);
}
u64 hash_of(const void* p, size_t n) { u64 h = 0xCBF29CE484222325ull; const u32* w = (const u32*)p; for (size_t i = 0; i < n / 4; i++) { h = (h ^ w[i]) * 0xFF51AFD7ED558CCDull; h ^= h >> 32; } return h; }
std::string special_source(const Special& k) {
    auto list = [](const s32 (*v)[4], int n) { std::string o; char b[80]; for (int i = 0; i < n; i++) { snprintf(b, sizeof b, "%sint4(%d,%d,%d,%d)", i ? "," : "", v[i][0], v[i][1], v[i][2], v[i][3]); o += b; } return o; };
    char b[200]; snprintf(b, sizeof b, "#define SPECIAL\n#define NSTAGE %d\n#define NIND %d\n#define ALPHAF %d\n#define DSTA %d\n#define FOGW %d\n", k.nstage, k.nind, k.alphaf, k.dsta, k.fogw);
    return std::string(b) + "#define STAGES " + list(k.stage, 16) + "\n#define KSELS " + list(k.ksel, 16) + "\n#define INDREFS " + list(k.indref, 4) + "\n" + HLSL_GX;
}
void compile_jobs() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        Job j; ComPtr<ID3DBlob> code;
        { std::unique_lock<std::mutex> l(wk.m); wk.cv.wait(l, [] { return wk.stop || !wk.jobs.empty(); }); if (wk.stop) return; j = wk.jobs.front(); wk.jobs.pop_front(); auto it = wk.code.find(j.shader); if (it != wk.code.end()) code = it->second; }
        if (!code) { code = compile(special_source(j.sp).c_str(), "ps", "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3); if (!code) continue; }
        auto p = make_pso(&j.st, code.Get());
        std::lock_guard<std::mutex> l(wk.m); wk.code[j.shader] = code; if (p) wk.done[j.key] = p;
    }
}
ID3D12PipelineState* special_pso(const GxDrawState* s, u64 state, const GxPixelConst* pc, u64* key) {      // null until it is ready
    if (no_special) return nullptr;
    Special k; special_of(pc, k); u64 sh = hash_of(&k, sizeof k); *key = sh ^ state * 0x9E3779B97F4A7C15ull;
    auto it = special.find(*key); if (it != special.end() && it->second) return it->second;
    std::lock_guard<std::mutex> l(wk.m);
    if (it == special.end()) { special[*key] = nullptr; wk.jobs.push_back({*key, sh, *s, k}); wk.cv.notify_one(); return nullptr; }
    auto d = wk.done.find(*key); if (d == wk.done.end()) return nullptr; n_special++; return special[*key] = d->second.Get();
}
void blit(int src, int mode, float x0, float y0, float x1, float y1) {
    struct { float r[4]; int s, m, p[2]; } c = {{x0, y0, x1, y1}, src, mode, {0, 0}};
    cl->SetPipelineState(blit_pso.Get()); cl->SetGraphicsRoot32BitConstants(3, 8, &c, 0); cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); cl->DrawInstanced(3, 1, 0, 0); bound = false;
}
void target(D3D12_CPU_DESCRIPTOR_HANDLE h, float x, float y, float w, float ht) {
    cl->OMSetRenderTargets(1, &h, FALSE, nullptr); D3D12_VIEWPORT v = {x, y, w, ht, 0, 1}; cl->RSSetViewports(1, &v); D3D12_RECT r = {(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + ht)}; cl->RSSetScissorRects(1, &r); bound = false;
}
int new_id() { if (free_ids.empty()) { rt_log("d3d12: out of texture slots"); g_quit = 2; return 0; } int i = free_ids.back(); free_ids.pop_back(); return i; }

void put32(std::vector<u8>& o, u32 v) { for (int i = 3; i >= 0; i--) o.push_back((u8)(v >> (i * 8))); }
void chunk(std::vector<u8>& o, const char* t, const std::vector<u8>& d) {
    put32(o, (u32)d.size()); size_t s = o.size(); o.insert(o.end(), t, t + 4); o.insert(o.end(), d.begin(), d.end());
    u32 c = ~0u; for (size_t i = s; i < o.size(); i++) { c ^= o[i]; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); } put32(o, ~c);
}
void write_png(const char* path, const u8* px, int pitch, int w, int h) {
    std::vector<u8> raw, z, o = {137, 80, 78, 71, 13, 10, 26, 10}, hd;
    for (int y = 0; y < h; y++) { raw.push_back(0); for (int x = 0; x < w; x++) raw.insert(raw.end(), px + y * pitch + x * 4, px + y * pitch + x * 4 + 3); }
    z = {0x78, 1}; u32 a = 1, b = 0; for (u8 c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (size_t i = 0; i < raw.size(); i += 65535) { size_t n = raw.size() - i < 65535 ? raw.size() - i : 65535; z.push_back(i + n == raw.size()); z.push_back((u8)n); z.push_back((u8)(n >> 8)); z.push_back((u8)~n); z.push_back((u8)(~n >> 8)); z.insert(z.end(), raw.begin() + i, raw.begin() + i + n); }
    put32(z, b << 16 | a); put32(hd, w); put32(hd, h); hd.insert(hd.end(), {8, 2, 0, 0, 0}); chunk(o, "IHDR", hd); chunk(o, "IDAT", z); chunk(o, "IEND", {});
    if (FILE* f = fopen(path, "wb")) { fwrite(o.data(), 1, o.size(), f); fclose(f); }
}
void pick_scale(int n) { SX = SY = n < 1 || n > 8 ? 3 : n; if (g_wide && SY > 4) SX = SY == 5 ? 6 : 8; }          // the console's 640 across fill 3840 (4K) exactly at 6; for 1080p and 1440p 3 and 4 do
bool make_targets() {
    D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}, dv = {}; dv.Format = DXGI_FORMAT_D32_FLOAT; dv.DepthStencil.Depth = 1;
    for (cx = 1; cx >= 0; cx--) {
    efb[cx] = make(D3D12_HEAP_TYPE_DEFAULT, img(EFB_W * SX, EFB_H * SY, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), efb_st[cx] = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv);
    depth[cx] = make(D3D12_HEAP_TYPE_DEFAULT, img(EFB_W * SX, EFB_H * SY, 1, DXGI_FORMAT_R32_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL), depth_st[cx] = D3D12_RESOURCE_STATE_DEPTH_WRITE, &dv); if (!efb[cx] || !depth[cx]) return false;
    dev->CreateRenderTargetView(efb[cx].Get(), nullptr, efb_rtv()); D3D12_DEPTH_STENCIL_VIEW_DESC dd = {DXGI_FORMAT_D32_FLOAT, D3D12_DSV_DIMENSION_TEXTURE2D}; dev->CreateDepthStencilView(depth[cx].Get(), &dd, efb_dsv());
    srv(efb[cx].Get(), SRV_EFB + cx, DXGI_FORMAT_R8G8B8A8_UNORM); srv(depth[cx].Get(), SRV_DEPTH + cx, DXGI_FORMAT_R32_FLOAT);
    }
    cx = 0;
    return true;
}
} // namespace

extern "C" {
// While the game runs. What was drawn so far keeps its size
void r_set_scale(int n) {
    int x = SX, y = SY; pick_scale(n); if (x == SX && y == SY) return; submit(); wait_idle(); for (int i = 0; i < 2; i++) { efb[i].Reset(); depth[i].Reset(); }
    if (!make_targets()) { rt_log("no room to draw at %d x %d", EFB_W * SX, EFB_H * SY); for (int i = 0; i < 2; i++) { efb[i].Reset(); depth[i].Reset(); } SX = x; SY = y; if (!make_targets()) g_quit = 2; }
    begin(); rt_log("drawing at %d x %d", EFB_W * SX, EFB_H * SY);
}
int r_init(void* hwnd) {
    wnd = (HWND)hwnd; { const char* s = getenv("JN_SCALE"); pick_scale(s ? atoi(s) : 3); }
    if (getenv("JN_D3DDEBUG")) { ComPtr<ID3D12Debug> d; if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d)))) d->EnableDebugLayer(); }
    ComPtr<IDXGIFactory6> fac; if (!ck(CreateDXGIFactory2(0, IID_PPV_ARGS(&fac)), "dxgi factory")) return 0;
    ComPtr<IDXGIAdapter1> ad;
    for (UINT i = 0; fac->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&ad)) == S_OK; i++) if (SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)))) break;
    if (!dev) { rt_log("error: no Direct3D 12 graphics card found"); return 0; }
    DXGI_ADAPTER_DESC1 ads; ad->GetDesc1(&ads); rt_log("gpu: %ls, drawing at %d x %d", ads.Description, EFB_W * SX, EFB_H * SY);
    D3D12_COMMAND_QUEUE_DESC qd = {}; if (!ck(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)), "queue")) return 0;
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)); evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    for (auto& f : fr) { dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.alloc)); f.up = make(D3D12_HEAP_TYPE_UPLOAD, buf(UPLOAD), D3D12_RESOURCE_STATE_GENERIC_READ); if (!f.up) return 0; f.up->Map(0, nullptr, (void**)&f.map); }
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, fr[0].alloc.Get(), nullptr, IID_PPV_ARGS(&cl)); cl->Close();
    auto heap = [&](D3D12_DESCRIPTOR_HEAP_TYPE t, UINT n, bool vis, ComPtr<ID3D12DescriptorHeap>& h) { D3D12_DESCRIPTOR_HEAP_DESC d = {t, n, vis ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE}; ck(dev->CreateDescriptorHeap(&d, IID_PPV_ARGS(&h)), "heap"); return dev->GetDescriptorHandleIncrementSize(t); };
    srvs = heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, MAX_TEX + 6, true, srvh); smps = heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 256, true, smph); rtvs = heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, RTV_MAX, false, rtvh); dsvs = heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2, false, dsvh);
    D3D12_DESCRIPTOR_RANGE r1 = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, UINT_MAX, 0, 0, 0}, r2 = {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 256, 0, 0, 0}; D3D12_ROOT_PARAMETER p[4] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[1].DescriptorTable = {1, &r1}; p[2].DescriptorTable = {1, &r2}; p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[3].Constants = {1, 0, 8};
    D3D12_STATIC_SAMPLER_DESC ss = {}; ss.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; ss.MaxLOD = 100; ss.RegisterSpace = 1; ss.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    D3D12_STATIC_SAMPLER_DESC sw[2] = {ss, ss}; sw[1].Filter = D3D12_FILTER_ANISOTROPIC; sw[1].MaxAnisotropy = 8; sw[1].AddressU = sw[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP; sw[1].RegisterSpace = 2;
    D3D12_ROOT_SIGNATURE_DESC rd = {4, p, 2, sw, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; ComPtr<ID3DBlob> rb, re;
    if (!ck(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rb, &re), "root signature")) return 0; dev->CreateRootSignature(0, rb->GetBufferPointer(), rb->GetBufferSize(), IID_PPV_ARGS(&rs));
    auto cv1 = std::async(std::launch::async, [] { return compile(HLSL_GX, "vs", "vs_5_1"); }), cp1 = std::async(std::launch::async, [] { return compile(HLSL_GX, "ps", "ps_5_1"); });    // the big one takes a while
    bvs = compile(HLSL_BLIT, "vs", "vs_5_1"); bps = compile(HLSL_BLIT, "ps", "ps_5_1"); if (!bvs || !bps) return 0;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {}; d.pRootSignature = rs.Get(); d.VS = {bvs->GetBufferPointer(), bvs->GetBufferSize()}; d.PS = {bps->GetBufferPointer(), bps->GetBufferSize()}; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; d.NumRenderTargets = 1; d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.SampleMask = ~0u; d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; d.BlendState.RenderTarget[0].RenderTargetWriteMask = 15;
    if (!ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&blit_pso)), "blit pipeline")) return 0;
    auto qvs = compile(HLSL_QUAD, "vs", "vs_5_1"), qps = compile(HLSL_QUAD, "ps", "ps_5_1"); if (!qvs || !qps) return 0; d.VS = {qvs->GetBufferPointer(), qvs->GetBufferSize()}; d.PS = {qps->GetBufferPointer(), qps->GetBufferSize()};
    { auto& b = d.BlendState.RenderTarget[0]; b.BlendEnable = TRUE; b.SrcBlend = D3D12_BLEND_SRC_ALPHA; b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA; b.BlendOp = b.BlendOpAlpha = D3D12_BLEND_OP_ADD; b.SrcBlendAlpha = D3D12_BLEND_ZERO; b.DestBlendAlpha = D3D12_BLEND_ONE; }
    if (!ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&quad_pso)), "quad pipeline")) return 0;
    tex.resize(MAX_TEX); for (int i = MAX_TEX - 1; i > 0; i--) free_ids.push_back(i); for (int i = RTV_MAX - 1; i >= RTV_TEX; i--) free_rtv.push_back(i);
    if (wnd) {
        BOOL t = FALSE; fac->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &t, sizeof t); tearing = t;
        DXGI_SWAP_CHAIN_DESC1 s = {}; s.Format = DXGI_FORMAT_R8G8B8A8_UNORM; s.SampleDesc.Count = 1; s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; s.BufferCount = 3; s.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; s.Flags = sc_flags = (tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0) | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        ComPtr<IDXGISwapChain1> s1; if (!ck(fac->CreateSwapChainForHwnd(q.Get(), wnd, &s, nullptr, nullptr, &s1), "swap chain")) return 0; fac->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER); s1.As(&sc); { sc->SetMaximumFrameLatency(1); sc_ready = sc->GetFrameLatencyWaitableObject(); } make_backbuffers();
    }
    begin(); u32 white = 0xFFFFFFFF; const u32* wp = &white; tex[0] = {}; int id = r_tex_create(1, 1, 1, &wp); srv(tex[id].r.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    while (cv1.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready || cp1.wait_for(std::chrono::milliseconds(4)) != std::future_status::ready) if (boot_active()) { if (wnd) window_pump(); r_wait(); r_present(-1, 1, 1); }
    gvs = cv1.get(); gps = cp1.get(); if (!gvs || !gps) return 0;
    if (!make_targets()) return 0;
    no_special = getenv("JN_NOSPECIAL") != nullptr; if (!no_special) for (int i = 0; i < 3; i++) wk.threads.emplace_back(compile_jobs);
    return 1;
}
void r_shutdown(void) {
    { std::lock_guard<std::mutex> l(wk.m); wk.stop = true; } wk.cv.notify_all(); for (auto& t : wk.threads) t.join(); wk.threads.clear();
    if (dev) { rt_log("gx: %d shaders for single states, used for %.1f%% of draws", n_special, 100.0 * drew_special / (double)(drew_special + drew_general + 1)); submit(); wait_idle(); }
}
void r_resize(void) { resize_req = true; }
int r_fine(void) { return SY > 1; }
int r_tex_w(int id) { return tex[id].w; }
void r_tex_set_sharp(int id) { tex[id].sharp = true; }
int r_tex_sharp(int id) { return tex[id].sharp; }

int r_tex_create(int w, int h, int levels, const u32* const* px) {
    int id = new_id(); Texture& t = tex[id]; t = {}; t.w = w; t.h = h; t.rtv = -1;
    auto d = img(w, h, levels, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE); t.r = make(D3D12_HEAP_TYPE_DEFAULT, d, t.st = D3D12_RESOURCE_STATE_COPY_DEST); if (!t.r) return 0;
    for (int l = 0; l < levels; l++) {
        int a = w >> l ? w >> l : 1, b = h >> l ? h >> l : 1; UINT pitch = (a * 4 + 255) & ~255u; UINT64 o = alloc_up((UINT64)pitch * b, 512);
        for (int y = 0; y < b; y++) memcpy(fr[fi].map + o + (UINT64)y * pitch, px[l] + (size_t)y * a, a * 4);
        D3D12_TEXTURE_COPY_LOCATION dst = {t.r.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, src = {fr[fi].up.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; dst.SubresourceIndex = l; src.PlacedFootprint = {o, {DXGI_FORMAT_R8G8B8A8_UNORM, (UINT)a, (UINT)b, 1, pitch}};
        cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }
    barrier(t.r.Get(), t.st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); srv(t.r.Get(), id, DXGI_FORMAT_R8G8B8A8_UNORM); return id;
}
int r_tex_plane(int w, int h, const u8* px, int each, int which) {
    int id = new_id(); Texture& t = tex[id]; t = {}; t.w = w; t.h = h; t.rtv = -1; DXGI_FORMAT f = each == 2 ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM;
    t.r = make(D3D12_HEAP_TYPE_DEFAULT, img(w, h, 1, f, D3D12_RESOURCE_FLAG_NONE), t.st = D3D12_RESOURCE_STATE_COPY_DEST); if (!t.r) return 0;
    UINT pitch = (w * each + 255) & ~255u; UINT64 o = alloc_up((UINT64)pitch * h, 512); for (int y = 0; y < h; y++) memcpy(fr[fi].map + o + (UINT64)y * pitch, px + (size_t)y * w * each, w * each);
    D3D12_TEXTURE_COPY_LOCATION dst = {t.r.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, src = {fr[fi].up.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; src.PlacedFootprint = {o, {f, (UINT)w, (UINT)h, 1, pitch}};
    cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr); barrier(t.r.Get(), t.st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); srv(t.r.Get(), id, f, which); return id;
}
void r_tex_free(int id) { if (id <= 0 || !tex[id].r) return; trash.push_back({fval + 1, tex[id].r, id, tex[id].rtv, sm_recording()}); tex[id].r.Reset(); }

int r_sampler(u32 m0, u32 m1, int mips) {
    u64 key = (m0 & 0x7FFFF) | (u64)mips << 20 | (mips == 2 ? 0 : (u64)(m1 & 0xFFFF) << 32); auto it = samplers.find(key); if (it != samplers.end()) return it->second;
    int i = (int)samplers.size(); if (i >= 256) return 0;
    static const D3D12_TEXTURE_ADDRESS_MODE w[4] = {D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_MIRROR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP};
    D3D12_SAMPLER_DESC d = {}; int mag = m0 >> 4 & 1, mn = m0 >> 5 & 7; d.Filter = (D3D12_FILTER)(((mn & 4) ? 0x10 : 0) | (mag ? 4 : 0) | ((mn & 3) == 2 ? 1 : 0)); if (mips && (mn & 4) && mag) { d.Filter = D3D12_FILTER_ANISOTROPIC; d.MaxAnisotropy = 8; }
    d.AddressU = w[m0 & 3]; d.AddressV = w[m0 >> 2 & 3]; d.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; d.MipLODBias = (float)(s8)(m0 >> 9 & 255) / 32.0f; d.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS; d.MinLOD = mips ? (m1 & 255) / 16.0f : 0; d.MaxLOD = mips ? (m1 >> 8 & 255) / 16.0f : 0;
    if (mips == 2) { d.MipLODBias = 0; d.MinLOD = 0; d.MaxLOD = 16; if (mag) { d.Filter = D3D12_FILTER_ANISOTROPIC; d.MaxAnisotropy = 8; } }
    dev->CreateSampler(&d, cpu(smph.Get(), i, smps)); samplers[key] = i; return i;
}

void r_draw(const GxVertex* v, u32 nv, const u16* ix, u32 ni, const GxDrawState* s, const GxPixelConst* pc) {
    UINT64 vb = nv * sizeof(GxVertex), ib = ni * 2; UINT64 o = alloc_up(vb + ib + sizeof *pc + 1024, 256); u8* m = fr[fi].map; UINT64 ga = fr[fi].up->GetGPUVirtualAddress();
    memcpy(m + o, pc, sizeof *pc); UINT64 vo = (o + sizeof *pc + 255) & ~255ull, io = vo + vb; memcpy(m + vo, v, vb); memcpy(m + io, ix, ib);
    bind_efb();
    u64 key = (s->blend & 0xFFFB) | (u64)(s->zmode & 0x1F) << 16 | (u64)s->cull << 21 | (u64)s->has_alpha << 23 | (u64)s->dst_alpha << 24;
    u64 sk = 0; if (ID3D12PipelineState* p = special_pso(s, key, pc, &sk)) { drew_special++; sk |= 1ull << 63; if (sk != last_pso) { cl->SetPipelineState(p); last_pso = sk; } }
    else { drew_general++; if (key != last_pso) { cl->SetPipelineState(pso(s, key)); last_pso = key; } }
    D3D12_VERTEX_BUFFER_VIEW vv = {ga + vo, (UINT)vb, sizeof(GxVertex)}; D3D12_INDEX_BUFFER_VIEW iv = {ga + io, (UINT)ib, DXGI_FORMAT_R16_UINT};
    D3D12_RECT r = {s->scissor[0] * SX, s->scissor[1] * SY, s->scissor[2] * SX, s->scissor[3] * SY};
    cl->RSSetScissorRects(1, &r); cl->IASetVertexBuffers(0, 1, &vv); cl->IASetIndexBuffer(&iv); cl->SetGraphicsRootConstantBufferView(0, ga + o); cl->DrawIndexedInstanced(ni, 1, 0, 0, 0);
}

// The neighborhood outside the windows (outside.c): one mesh that stays on the card, in parts drawn one after the other.
// It is drawn before anything else in the picture, with a depth of its own, which is wiped again.
struct Patch { float mid[3], r; u32 at, n; };
static struct {
    ComPtr<ID3D12Resource> v, i, bl, lf, sh; ComPtr<ID3D12DescriptorHeap> sd; D3D12_VERTEX_BUFFER_VIEW vv, bv, lv; D3D12_INDEX_BUFFER_VIEW iv; u32 n[OUT_PARTS], nb, nl; int shadow; bool done, ready; std::vector<Patch> gp, lp; D3D12_RESOURCE_STATES st;
    ComPtr<ID3D12PipelineState> p[2][OUT_PARTS], cast[2], blade, leaf; ComPtr<ID3D12PipelineState> cloud, bird; struct { float s[4][4], to[4]; int ids[4]; float cl[96][4], shade[8][4]; } more; std::future<bool> making;
} outs;
enum { SUN = 4096 };
static const float out_cut[OUT_PARTS] = {-1, 0.004f, -1, 0.2f, 0.004f, -1, 0.2f, -1};
// The enhanced surfaces take seconds to compile: that is done once, and the result kept beside the saved games
static ComPtr<ID3DBlob> street(const char* e, const char* t, int rich, int pass) {
    std::string src = std::string("#define RICH ") + (rich ? "1" : "0") + "\n#define PASS " + std::to_string(pass) + "\n" + HLSL_STREET; if (strcmp(e, "ps") || !rich) return compile(src.c_str(), e, t);
    const char* dir = getenv("JN_SAVEDIR"); std::string file = std::string(dir ? dir : ".") + "/street" + std::to_string(pass) + ".shader"; u64 h = 0xCBF29CE484222325ull, hd[2] = {0, 0}; for (char c : src) h = (h ^ (u8)c) * 0x100000001B3ull; ComPtr<ID3DBlob> b;
    if (FILE* f = fopen(file.c_str(), "rb")) { if (fread(hd, 8, 2, f) == 2 && hd[0] == h && hd[1] > 64 && hd[1] < 1 << 20 && SUCCEEDED(D3DCreateBlob((SIZE_T)hd[1], &b)) && fread(b->GetBufferPointer(), 1, (size_t)hd[1], f) != hd[1]) b.Reset(); fclose(f); if (b) return b; }
    b = compile(src.c_str(), e, t); if (b) if (FILE* f = fopen(file.c_str(), "wb")) { hd[0] = h; hd[1] = b->GetBufferSize(); fwrite(hd, 8, 2, f); fwrite(b->GetBufferPointer(), 1, b->GetBufferSize(), f); fclose(f); }
    return b;
}
// Grass and leaves in squares of 4 m, so that only what is in view is drawn
extern "C++" template<class T> static std::vector<T> in_patches(const T* a, u32 n, std::vector<Patch>& to) {
    std::vector<std::vector<u32>> cell(64 * 64); for (u32 i = 0; i < n; i++) { int x = std::clamp((int)std::floor(a[i].p[0] / 4) + 36, 0, 63), z = std::clamp((int)std::floor(a[i].p[2] / 4) + 32, 0, 63); cell[z * 64 + x].push_back(i); }
    std::vector<T> o; o.reserve(n); u32 seed = 1; to.clear();
    for (auto& c : cell) if (!c.empty()) {
        for (size_t i = c.size() - 1; i; i--) { seed = seed * 1664525 + 1013904223; std::swap(c[i], c[(seed >> 8) % (i + 1)]); }       // any first part of them is spread over the whole square
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}; Patch p = {{0}, 0, (u32)o.size(), (u32)c.size()}; for (u32 i : c) { for (int j = 0; j < 3; j++) { lo[j] = std::min(lo[j], a[i].p[j]); hi[j] = std::max(hi[j], a[i].p[j]); } o.push_back(a[i]); }
        for (int j = 0; j < 3; j++) { p.mid[j] = (lo[j] + hi[j]) / 2; p.r += (hi[j] - lo[j]) * (hi[j] - lo[j]) / 4; } p.r = std::sqrt(p.r) + 0.2f; to.push_back(p);
    }
    return o;
}
static void draw_patches(const std::vector<Patch>& all, const OutConst* c, int corners, float near_, float least) {
    float nx = 0, ny = 0, nw = 0; for (int j = 0; j < 3; j++) { nx += c->m[j][0] * c->m[j][0]; ny += c->m[j][1] * c->m[j][1]; nw += c->m[j][3] * c->m[j][3]; } nx = std::sqrt(nx) + std::sqrt(nw); ny = std::sqrt(ny) + std::sqrt(nw); nw = std::sqrt(nw);
    for (const auto& p : all) {
        float q[4]; for (int k = 0; k < 4; k++) q[k] = c->m[0][k] * p.mid[0] + c->m[1][k] * p.mid[1] + c->m[2][k] * p.mid[2] + c->m[3][k];
        if (q[3] < -p.r * nw || std::fabs(q[0]) > q[3] + p.r * nx || std::fabs(q[1]) > q[3] + p.r * ny) continue;
        float d = 0; for (int j = 0; j < 3; j++) d += (p.mid[j] - c->eye[j]) * (p.mid[j] - c->eye[j]); d = std::max(std::sqrt(d) - p.r, 0.1f); u32 n = (u32)(p.n * std::clamp(near_ / d, least, 1.0f)); if (n) cl->DrawInstanced(corners, n, 0, p.at);
    }
}
static bool street_pso(ComPtr<ID3D12PipelineState>& to, const ComPtr<ID3DBlob>& vs, const ComPtr<ID3DBlob>& ps, const D3D12_INPUT_ELEMENT_DESC* il, UINT nil, int k, bool cast, const ComPtr<ID3DBlob>* tess = nullptr) {
    if (!vs || !ps) return false; bool soft = !cast && (k == OUT_CLOUDS || k == OUT_SOFT), far_ = !cast && (k == OUT_SKY || k == OUT_CLOUDS);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {}; d.pRootSignature = rs.Get(); d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()}; d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()}; d.InputLayout = {il, nil}; if (tess) { if (!tess[0] || !tess[1]) return false; d.HS = {tess[0]->GetBufferPointer(), tess[0]->GetBufferSize()}; d.DS = {tess[1]->GetBufferPointer(), tess[1]->GetBufferSize()}; }
    d.PrimitiveTopologyType = tess ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; d.NumRenderTargets = cast ? 0 : 1; d.RTVFormats[0] = cast ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R8G8B8A8_UNORM; d.DSVFormat = DXGI_FORMAT_D32_FLOAT; d.SampleDesc.Count = 1; d.SampleMask = ~0u;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; d.RasterizerState.DepthClipEnable = TRUE; if (k == OUT_SOFT) { d.RasterizerState.DepthBias = -64; d.RasterizerState.SlopeScaledDepthBias = -1; } if (cast) { d.RasterizerState.DepthBias = 100; d.RasterizerState.SlopeScaledDepthBias = 1.5f; }
    d.DepthStencilState.DepthEnable = !far_; d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; d.DepthStencilState.DepthWriteMask = soft ? D3D12_DEPTH_WRITE_MASK_ZERO : D3D12_DEPTH_WRITE_MASK_ALL;
    auto& b = d.BlendState.RenderTarget[0]; b.BlendEnable = soft; b.SrcBlend = D3D12_BLEND_SRC_ALPHA; b.DestBlend = D3D12_BLEND_INV_SRC_ALPHA; b.SrcBlendAlpha = D3D12_BLEND_ONE; b.DestBlendAlpha = D3D12_BLEND_ZERO; b.BlendOp = b.BlendOpAlpha = D3D12_BLEND_OP_ADD; b.RenderTargetWriteMask = cast ? 0 : 7;
    return ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&to)), "outside pipeline");
}
static bool keep_on_card(ComPtr<ID3D12Resource>& r, const void* p, UINT64 n, D3D12_RESOURCE_STATES as) {
    if (!n) return false; D3D12_RESOURCE_STATES a = D3D12_RESOURCE_STATE_COPY_DEST; r = make(D3D12_HEAP_TYPE_DEFAULT, buf(n), a); if (!r) return false;
    for (UINT64 at = 0, k; at < n; at += k) { k = n - at < UPLOAD / 4 ? n - at : UPLOAD / 4; UINT64 o = alloc_up(k, 256); memcpy(fr[fi].map + o, (const u8*)p + at, k); cl->CopyBufferRegion(r.Get(), at, fr[fi].up.Get(), o, k); } barrier(r.Get(), a, as); return true;
}
static const D3D12_INPUT_ELEMENT_DESC out_il[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12}, {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 20}, {"TEXCOORD", 1, DXGI_FORMAT_R32_UINT, 0, 24}, {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 28}, {"TEXCOORD", 2, DXGI_FORMAT_R32_UINT, 0, 40}};
int r_outside_load(const OutVertex* v, u32 nv, const u32* ix, const u32 parts[OUT_PARTS]) {
    u32 ni = 0; for (int k = 0; k < OUT_PARTS; k++) ni += outs.n[k] = parts[k]; auto vs = street("vs", "vs_5_1", 0, 0), ps = street("ps", "ps_5_1", 0, 0);
    for (int k = 0; k <= OUT_SOFT; k++) if (!street_pso(outs.p[0][k], vs, ps, out_il, 6, k, false)) return 0;
    if (!keep_on_card(outs.v, v, (UINT64)nv * sizeof *v, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER) || !keep_on_card(outs.i, ix, (UINT64)ni * 4, D3D12_RESOURCE_STATE_INDEX_BUFFER)) return 0;
    outs.vv = {outs.v->GetGPUVirtualAddress(), nv * (UINT)sizeof *v, sizeof *v}; outs.iv = {outs.i->GetGPUVirtualAddress(), ni * 4, DXGI_FORMAT_R32_UINT}; return 1;
}
// What only the enhanced look has. Without it the street as it was is still there
int r_outside_more(const OutBlade* b, u32 nb, const OutLeaf* l, u32 nl, const float sun[4][4], const float to_sun[3], int sign, int grass, int fence) {
    outs.making = std::async(std::launch::async, [] {
        auto go = [](const char* e, const char* t, int pass) { return std::async(std::launch::async, [=] { return street(e, t, 1, pass); }); }; auto fv = go("vs", "vs_5_1", 0), fp = go("ps", "ps_5_1", 0), wv = go("vs", "vs_5_1", 4), wp = go("ps", "ps_5_1", 4), sv = go("vs", "vs_5_1", 1), sp = go("psdepth", "ps_5_1", 1), g1 = go("blade", "vs_5_1", 2), g2 = go("leaf", "vs_5_1", 3), g3 = go("psgreen", "ps_5_1", 2), g4 = go("psgreen", "ps_5_1", 3), tv = go("rise_vs", "vs_5_1", 0), th = go("rise_hs", "hs_5_1", 0), td = go("rise_ds", "ds_5_1", 0), c1 = go("cloud_vs", "vs_5_1", 2), c2 = go("cloud_ps", "ps_5_1", 2), b1 = go("bird_vs", "vs_5_1", 2), b2 = go("bird_ps", "ps_5_1", 2);
        auto v0 = fv.get(), p0 = fp.get(), v4 = wv.get(), p4 = wp.get(), cv = sv.get(), cp = sp.get(), bv = g1.get(), lv = g2.get(), gp = g3.get(), lp = g4.get(), rv = tv.get(); const ComPtr<ID3DBlob> tess[2] = {th.get(), td.get()}; bool ok = true;
        for (int k = 0; k < OUT_PARTS; k++) ok = (k == OUT_RISE ? street_pso(outs.p[1][k], rv, p0, out_il, 6, k, false, tess) : street_pso(outs.p[1][k], k == OUT_FENCES ? v4 : v0, k == OUT_FENCES ? p4 : p0, out_il, 6, k, false)) && ok;
        ok = ok && street_pso(outs.cast[0], cv, cp, out_il, 6, OUT_SOLID, true) && street_pso(outs.cast[1], cv, cp, out_il, 6, OUT_HOLES, true);
        const auto each = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA; static const D3D12_INPUT_ELEMENT_DESC bi[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, each, 1}, {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 12, each, 1}},
            li[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, each, 1}, {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, each, 1}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, each, 1}, {"TEXCOORD", 1, DXGI_FORMAT_R32_UINT, 0, 32, each, 1}, {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 36, each, 1}, {"TEXCOORD", 2, DXGI_FORMAT_R32_FLOAT, 0, 40, each, 1}};
        ok = ok && street_pso(outs.cloud, c1.get(), c2.get(), nullptr, 0, OUT_CLOUDS, false) && street_pso(outs.bird, b1.get(), b2.get(), nullptr, 0, OUT_SOLID, false);
        return ok && street_pso(outs.blade, bv, gp, bi, 2, OUT_SOLID, false) && street_pso(outs.leaf, lv, lp, li, 6, OUT_SOLID, false);
    });
    auto bs = in_patches(b, nb, outs.gp); auto ls = in_patches(l, nl, outs.lp); const bool ok = keep_on_card(outs.bl, bs.data(), (UINT64)nb * sizeof *b, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER) && keep_on_card(outs.lf, ls.data(), (UINT64)nl * sizeof *l, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    if (ok) {
        outs.nb = nb; outs.nl = nl; outs.bv = {outs.bl->GetGPUVirtualAddress(), nb * (UINT)sizeof *b, sizeof *b}; outs.lv = {outs.lf->GetGPUVirtualAddress(), nl * (UINT)sizeof *l, sizeof *l};
        D3D12_CLEAR_VALUE cv = {}; cv.Format = DXGI_FORMAT_D32_FLOAT; cv.DepthStencil.Depth = 1; outs.sh = make(D3D12_HEAP_TYPE_DEFAULT, img(SUN, SUN, 1, DXGI_FORMAT_R32_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL), outs.st = D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv); if (!outs.sh) return 1;
        D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1}; if (!ck(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&outs.sd)), "outside shadows")) return 1; D3D12_DEPTH_STENCIL_VIEW_DESC dd = {DXGI_FORMAT_D32_FLOAT, D3D12_DSV_DIMENSION_TEXTURE2D}; dev->CreateDepthStencilView(outs.sh.Get(), &dd, outs.sd->GetCPUDescriptorHandleForHeapStart());
        int id = new_id(); srv(outs.sh.Get(), id, DXGI_FORMAT_R32_FLOAT); memcpy(outs.more.s, sun, 64); memcpy(outs.more.to, to_sun, 12); outs.more.ids[0] = id; outs.more.ids[1] = sign; outs.more.ids[2] = grass; outs.more.ids[3] = fence; outs.shadow = id;
    }
    return 1;
}
static void out_part(int k, int copies, float cut) { cl->SetGraphicsRoot32BitConstants(3, 1, &cut, 0); u32 at = 0; for (int i = 0; i < k; i++) at += outs.n[i]; if (outs.n[k]) cl->DrawIndexedInstanced(outs.n[k], copies, at, 0, 0); }
// Where the clouds are at this moment: they drift with the wind, and come back on the other side after 10 minutes. The farthest first
static void clouds(const float eye[4]) {
    const float wide = 1300; auto h = [](u32 a) { a ^= a >> 16; a *= 0x7FEB352Du; a ^= a >> 15; a *= 0x846CA68Bu; a ^= a >> 16; return (a & 0xFFFFFF) / 16777216.0f; };
    struct One { float p[4], d; u32 id; }; One o[96]; for (u32 i = 0; i < 96; i++) {
        // six times over the sky in an hour, after which the clock starts again
        float s = eye[3] / 3600 * 6 * wide, x = h(i * 4 + 1) * wide + s, z = ((i % 12) + h(i * 4 + 2)) / 12 * wide; x -= std::floor(x / wide) * wide; x -= wide / 2; z -= wide / 2; if (std::fabs(z) < 80) z = z < 0 ? -80.0f : 80.0f; float* p = o[i].p;
        p[0] = -13 + x * 0.87f - z * 0.49f; p[2] = 6 + x * 0.49f + z * 0.87f; p[3] = 34 + 46 * h(i * 4 + 3) * h(i * 4 + 3) + 14 * h(i * 4 + 401); p[1] = 135 + 75 * h(i * 4 + 4); o[i].id = i; o[i].d = 0; for (int j = 0; j < 3; j++) o[i].d += (p[j] - eye[j]) * (p[j] - eye[j]);
    }
    memset(outs.more.shade, 0, sizeof outs.more.shade); struct Near { float d; const One* o; }; std::vector<Near> n; const float* to = outs.more.to;
    for (auto& a : o) { float t = (a.p[1] - 20) / to[1], x = a.p[0] - to[0] * t + 13, z = a.p[2] - to[2] * t - 6; n.push_back({x * x + z * z, &a}); } std::sort(n.begin(), n.end(), [](const Near& a, const Near& b) { return a.d < b.d; });
    for (int i = 0; i < 8; i++) { memcpy(outs.more.shade[i], n[i].o->p, 16); outs.more.shade[i][3] *= 0.8f; }
    std::sort(o, o + 96, [](const One& a, const One& b) { return a.d > b.d; }); for (int i = 0; i < 96; i++) { memcpy(outs.more.cl[i], o[i].p, 16); outs.more.cl[i][3] += o[i].id * 256.0f; }        // which one it is, for its shape
}
void r_outside(const OutConst* c) {
    if (!outs.v) return; if (outs.making.valid() && outs.making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) { outs.ready = outs.making.get(); rt_log(outs.ready ? "outside: enhanced look ready" : "outside: no enhanced look"); }
    const int rich = c->turn[1] > 0.5f && outs.shadow && outs.ready; if (rich) clouds(c->eye); UINT64 o = alloc_up(sizeof *c + sizeof outs.more, 256); memcpy(fr[fi].map + o, c, sizeof *c); memcpy(fr[fi].map + o + sizeof *c, &outs.more, sizeof outs.more); const auto cb = fr[fi].up->GetGPUVirtualAddress() + o;
    if (rich && !outs.done) {               // the sun and the street stand still: its shadows are drawn once
        auto ds = outs.sd->GetCPUDescriptorHandleForHeapStart(); cl->OMSetRenderTargets(0, nullptr, FALSE, &ds); D3D12_VIEWPORT vp = {0, 0, SUN, SUN, 0, 1}; D3D12_RECT all = {0, 0, SUN, SUN}; cl->RSSetViewports(1, &vp); cl->RSSetScissorRects(1, &all); cl->ClearDepthStencilView(ds, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); cl->IASetVertexBuffers(0, 1, &outs.vv); cl->IASetIndexBuffer(&outs.iv); cl->SetGraphicsRootConstantBufferView(0, cb); cl->SetPipelineState(outs.cast[0].Get()); out_part(OUT_SOLID, 1, -1); cl->SetPipelineState(outs.cast[1].Get()); out_part(OUT_HOLES, 1, 0.4f);
        barrier(outs.sh.Get(), outs.st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); bound = false; outs.done = true;
    }
    bind_efb(); D3D12_RECT r = {0, 0, EFB_W * SX, EFB_H * SY}; cl->RSSetScissorRects(1, &r); cl->IASetVertexBuffers(0, 1, &outs.vv); cl->IASetIndexBuffer(&outs.iv); cl->SetGraphicsRootConstantBufferView(0, cb);
    cl->ClearDepthStencilView(efb_dsv(), D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
    static const int order[OUT_PARTS] = {OUT_SKY, OUT_CLOUDS, OUT_SOLID, OUT_RISE, OUT_HOLES, OUT_SOFT, OUT_EDGES, OUT_FENCES}; for (int k : order) if (rich && k == OUT_CLOUDS) { cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); cl->SetPipelineState(outs.cloud.Get()); cl->DrawInstanced(4, 96, 0, 0); } else if (outs.p[rich][k]) { cl->SetPipelineState(outs.p[rich][k].Get()); cl->IASetPrimitiveTopology(k == OUT_RISE ? D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); out_part(k, k == OUT_FENCES ? 9 : 1, out_cut[k]); }
    if (rich) {
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); cl->SetPipelineState(outs.bird.Get()); cl->DrawInstanced(21, 7, 0, 0);
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); cl->IASetVertexBuffers(0, 1, &outs.lv); cl->SetPipelineState(outs.leaf.Get()); draw_patches(outs.lp, c, 6, 16, 0.4f);
        cl->IASetVertexBuffers(0, 1, &outs.bv); cl->SetPipelineState(outs.blade.Get()); draw_patches(outs.gp, c, 5, 14, 0.3f); cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
    cl->ClearDepthStencilView(efb_dsv(), D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr); last_pso = ~0ull;
}

void r_room(const RoomConst* c) {
    static ComPtr<ID3D12PipelineState> halve, shade, lay; static ComPtr<ID3D12Resource> part, dist; static D3D12_RESOURCE_STATES st, dt; static int w, h, bad; if (bad) return;
    if (!shade) {
        auto v = compile(HLSL_ROOM, "vs", "vs_5_1"), a = compile(HLSL_ROOM, "shade", "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3), b = compile(HLSL_ROOM, "lay", "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3), e = compile(HLSL_ROOM, "halve", "ps_5_1"); bad = 1; if (!v || !a || !b || !e) return;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {}; d.pRootSignature = rs.Get(); d.VS = {v->GetBufferPointer(), v->GetBufferSize()}; d.PS = {a->GetBufferPointer(), a->GetBufferSize()}; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; d.NumRenderTargets = 1; d.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT; d.SampleDesc.Count = 1; d.SampleMask = ~0u;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; auto& t = d.BlendState.RenderTarget[0]; t.RenderTargetWriteMask = 15; if (!ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&shade)), "room shadows")) return;
        d.PS = {e->GetBufferPointer(), e->GetBufferSize()}; d.RTVFormats[0] = DXGI_FORMAT_R32_FLOAT; if (!ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&halve)), "room shadows")) return;
        d.PS = {b->GetBufferPointer(), b->GetBufferSize()}; d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; t.RenderTargetWriteMask = 7; t.BlendEnable = TRUE; t.SrcBlend = D3D12_BLEND_DEST_COLOR; t.DestBlend = D3D12_BLEND_ZERO; t.SrcBlendAlpha = D3D12_BLEND_ZERO; t.DestBlendAlpha = D3D12_BLEND_ONE; t.BlendOp = t.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        if (!ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&lay)), "room shadows")) return; bad = 0;
    }
    const int W = EFB_W * SX, H = EFB_H * SY;
    if (!part || w != W || h != H) {
        if (part) { trash.push_back({fval + 1, part, -1, -1, 0}); trash.push_back({fval + 1, dist, -1, -1, 0}); }       // the graphics card may still be using it
        part = make(D3D12_HEAP_TYPE_DEFAULT, img(W / 2, H / 2, 1, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), st = D3D12_RESOURCE_STATE_RENDER_TARGET); dist = make(D3D12_HEAP_TYPE_DEFAULT, img(W / 2, H / 2, 1, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), dt = D3D12_RESOURCE_STATE_RENDER_TARGET); if (!part || !dist) { bad = 1; return; } w = W; h = H;
        dev->CreateRenderTargetView(dist.Get(), nullptr, cpu(rtvh.Get(), RTV_FAR, rtvs)); srv(dist.Get(), SRV_FAR, DXGI_FORMAT_R32_FLOAT);
        dev->CreateRenderTargetView(part.Get(), nullptr, cpu(rtvh.Get(), RTV_ROOM, rtvs)); srv(part.Get(), SRV_ROOM, DXGI_FORMAT_R16G16_FLOAT);
    }
    UINT64 o = alloc_up(sizeof *c, 256); memcpy(fr[fi].map + o, c, sizeof *c); cl->SetGraphicsRootConstantBufferView(0, fr[fi].up->GetGPUVirtualAddress() + o);
    struct { float r[4]; int z, half, w, h; } k = {{}, SRV_DEPTH + cx, SRV_ROOM, W, H}; cl->SetGraphicsRoot32BitConstants(3, 8, &k, 0); cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    barrier(depth[cx].Get(), depth_st[cx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); barrier(dist.Get(), dt, D3D12_RESOURCE_STATE_RENDER_TARGET); barrier(part.Get(), st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    target(cpu(rtvh.Get(), RTV_FAR, rtvs), 0, 0, (float)(W / 2), (float)(H / 2)); cl->SetPipelineState(halve.Get()); cl->DrawInstanced(3, 1, 0, 0); barrier(dist.Get(), dt, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    auto kk = k; kk.z = SRV_FAR; kk.w /= 2; kk.h /= 2; cl->SetGraphicsRoot32BitConstants(3, 8, &kk, 0); target(cpu(rtvh.Get(), RTV_ROOM, rtvs), 0, 0, (float)(W / 2), (float)(H / 2)); cl->SetPipelineState(shade.Get()); cl->DrawInstanced(3, 1, 0, 0);
    barrier(part.Get(), st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); barrier(efb[cx].Get(), efb_st[cx], D3D12_RESOURCE_STATE_RENDER_TARGET); target(efb_rtv(), 0, 0, (float)W, (float)H); cl->SetGraphicsRoot32BitConstants(3, 8, &k, 0); cl->SetPipelineState(lay.Get()); cl->DrawInstanced(3, 1, 0, 0); bound = false; last_pso = ~0ull;
}
int r_efb_copy(int x, int y, int w, int h, int half, int mode, int reuse) {
    // A small square is a shadow, which the game blurs by drawing it over itself one of its pixels further: kept coarse, or that shows as stripes
    const int soft = w == h && w <= 64 ? std::min(SX, 2) : 0, tw = (half ? w / 2 : w) * (soft ? soft : SX), th = (half ? h / 2 : h) * (soft ? soft : SY); int id = reuse;
    if (id <= 0 || !tex[id].r || tex[id].w != tw || tex[id].h != th || tex[id].rtv < 0) {
        if (free_rtv.empty()) { rt_log("d3d12: out of render targets"); return reuse > 0 ? reuse : 0; }
        id = new_id(); Texture& t = tex[id]; t = {}; t.w = tw; t.h = th; t.rtv = free_rtv.back(); free_rtv.pop_back();
        D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}; t.r = make(D3D12_HEAP_TYPE_DEFAULT, img(tw, th, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), t.st = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv);
        dev->CreateRenderTargetView(t.r.Get(), nullptr, cpu(rtvh.Get(), t.rtv, rtvs)); srv(t.r.Get(), id, DXGI_FORMAT_R8G8B8A8_UNORM);
    }
    Texture& t = tex[id]; barrier(t.r.Get(), t.st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (mode >= 11) barrier(depth[cx].Get(), depth_st[cx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); else barrier(efb[cx].Get(), efb_st[cx], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    target(cpu(rtvh.Get(), t.rtv, rtvs), 0, 0, (float)tw, (float)th);
    blit((mode >= 11 ? SRV_DEPTH : SRV_EFB) + cx, mode, (float)x / EFB_W, (float)y / EFB_H, (float)(x + w) / EFB_W, (float)(y + h) / EFB_H);
    barrier(t.r.Get(), t.st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); return id;
}
void r_blit(int id, int x, int y, int w, int h) {
    barrier(efb[cx].Get(), efb_st[cx], D3D12_RESOURCE_STATE_RENDER_TARGET);
    target(efb_rtv(), (float)(x * SX), (float)(y * SY), (float)(w * SX), (float)(h * SY));
    blit(id, 1, 0, 0, 1, 1);
}
void r_clear(int x, int y, int w, int h, int color, int alpha, int z, const float c[4], float zv) {
    bind_efb(); D3D12_RECT r = {x * SX, y * SY, (x + w) * SX, (y + h) * SY}; (void)alpha;
    if (r.right > EFB_W * SX) r.right = EFB_W * SX; if (r.bottom > EFB_H * SY) r.bottom = EFB_H * SY;
    if (color) cl->ClearRenderTargetView(efb_rtv(), c, 1, &r);
    if (z) cl->ClearDepthStencilView(efb_dsv(), D3D12_CLEAR_FLAG_DEPTH, zv, 0, 1, &r);
}
// Refresh rate of the monitor the window is on, or 0
static int monitor_hz(HWND w) {
    MONITORINFOEXW mi = {}; mi.cbSize = sizeof mi; DEVMODEW dm = {}; dm.dmSize = sizeof dm;
    if (!GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), (MONITORINFO*)&mi) || !EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) return 0;
    return (int)dm.dmDisplayFrequency;
}
// Number of refreshes each game field should stay up (60 Hz: 1, 240 Hz: 4), or 0 when the
// refresh is not a multiple of 60 and the timer has to pace the game instead.
int r_vsync_interval(void) {
    static int n, hz = -1, iv; if (!sc) return 0;
    if (hz < 0 || ++n >= 60) { n = 0; int h = monitor_hz(wnd); if (h != hz) { hz = h; int m = (h + 1) / 60; iv = h && m >= 1 && m <= 4 && abs(h - m * 60) <= 1 ? m : 0; rt_log("display: %d Hz, %s", h, iv ? "synchronized" : "timer paced"); } }
    return iv;
}
void r_second(int on) { cx = on; bound = false; }
void* r_turn(void) { return sc_ready && !g_occluded && !sc_turn ? sc_ready : nullptr; }
void r_turn_taken(void) { sc_turn = true; }
void r_wait(void) { if (sc_ready && !g_occluded && !sc_turn) { WaitForSingleObject(sc_ready, 100); sc_turn = true; } }     // a turn not used is kept
int r_refresh(void) { static int n, hz; if (!sc) return 0; if (!hz || ++n >= 60) { n = 0; int h = monitor_hz(wnd); if (h != hz) { hz = h; if (g_smooth) rt_log("display: %d Hz, pictures in between the game's own", h); } } return hz; }
void r_quad(float x0, float y0, float x1, float y1, u32 abgr, int id, int mode) {
    auto X = [](float x) { return x / quad_w * 2 - 1; }; auto Y = [](float y) { return 1 - y / quad_h * 2; }; struct { float r[4]; u32 c; int s, m, p; } c = {{X(x0), Y(y0), X(x1), Y(y1)}, abgr, id, mode, 0};
    cl->SetPipelineState(quad_pso.Get()); cl->SetGraphicsRoot32BitConstants(3, 8, &c, 0); cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); cl->DrawInstanced(6, 1, 0, 0); bound = false;
}
// The picture made small, to see whether there is anything on it. Read when the graphics card is done with it, so nobody waits.
void r_boot_look(int id) {
    static struct { ComPtr<ID3D12Resource> r; UINT64 fence; bool none; } ring[6]; static ComPtr<ID3D12Resource> rt; static D3D12_RESOURCE_STATES st; static u32 head, tail;
    if (!rt) { D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}; rt = make(D3D12_HEAP_TYPE_DEFAULT, img(64, 64, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), st = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv); if (!rt) return; dev->CreateRenderTargetView(rt.Get(), nullptr, cpu(rtvh.Get(), RTV_LOOK, rtvs)); for (auto& s : ring) s.r = make(D3D12_HEAP_TYPE_READBACK, buf(64 * 256), D3D12_RESOURCE_STATE_COPY_DEST); }
    while (tail != head) { auto& s = ring[tail % 6]; if (!s.none && fence->GetCompletedValue() < s.fence) break; u8* m; if (s.none) boot_sees(nullptr, 0); else if (SUCCEEDED(s.r->Map(0, nullptr, (void**)&m))) { boot_sees(m, 256); s.r->Unmap(0, nullptr); } tail++; }
    if (head - tail >= 6) return; auto& s = ring[head % 6]; head++; s.none = id <= 0 || !tex[id].r; if (s.none) return;
    barrier(rt.Get(), st, D3D12_RESOURCE_STATE_RENDER_TARGET); target(cpu(rtvh.Get(), RTV_LOOK, rtvs), 0, 0, 64, 64); const float a = 0.1f - 0.4f / 64; blit(id, 0, a, a, a + 0.8f, a + 0.8f); barrier(rt.Get(), st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION f = {rt.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, d = {s.r.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; d.PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 256}}; cl->CopyTextureRegion(&d, 0, 0, 0, &f, nullptr); s.fence = fval + 1;
}
// What the window shows: the picture in its shape, and the boot animation over everything
static void compose(D3D12_CPU_DESCRIPTOR_HANDLE h, int W, int H, int id, float aspect) {
    const float black[4] = {0, 0, 0, 1}; cl->ClearRenderTargetView(h, black, 0, nullptr);
    if (id > 0 && tex[id].r) { float w = (float)W, ht = (float)H; if (w > ht * aspect) w = ht * aspect; else ht = w / aspect; target(h, (W - w) / 2, (H - ht) / 2, w, ht); blit(id, 0, 0, 0, 1, 1); }
    if (boot_active()) { quad_w = W; quad_h = H; target(h, 0, 0, (float)W, (float)H); boot_draw(W, H); }
    else if (menu_wants_draw()) { quad_w = W; quad_h = H; target(h, 0, 0, (float)W, (float)H); menu_draw(W, H); }
}
// JN_BOOTSHOTS=dir[,ms]: saves what the window shows (without a window: what it would show) during the boot animation and a second after it
static void boot_shot(ID3D12Resource* r, D3D12_RESOURCE_STATES& st, int W, int H) {
    static const char* e = getenv("JN_BOOTSHOTS"); if (!e) return; static std::string dir(e, strcspn(e, ",")); static int every = strchr(e, ',') ? atoi(strchr(e, ',') + 1) : 250; static ULONGLONG t0 = GetTickCount64(), last, end; ULONGLONG t = GetTickCount64() - t0;
    if (!boot_active() && !end) end = t + 1000; if ((end && t > end && !menu_is_open()) || (last && t < last + every)) return; last = t + 1; const int P = (W * 4 + 255) & ~255; auto rb = make(D3D12_HEAP_TYPE_READBACK, buf((UINT64)P * H), D3D12_RESOURCE_STATE_COPY_DEST); if (!rb) return;
    barrier(r, st, D3D12_RESOURCE_STATE_COPY_SOURCE); D3D12_TEXTURE_COPY_LOCATION s = {r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, d = {rb.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; d.PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, (UINT)W, (UINT)H, 1, (UINT)P}}; cl->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr); barrier(r, st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    submit(); wait_idle(); begin(); u8* m; if (FAILED(rb->Map(0, nullptr, (void**)&m))) return; std::vector<u8> px(m, m + (size_t)P * H); rb->Unmap(0, nullptr); char n[32]; snprintf(n, sizeof n, "/t%06llu.png", t); std::thread([px = std::move(px), p = dir + n, P, W, H] { write_png(p.c_str(), px.data(), P, W, H); }).detach();
}
void r_present(int id, float aspect, int iv) {
    if (!sc) {
        static const bool shots = getenv("JN_BOOTSHOTS") != nullptr; if (shots && (boot_active() || menu_wants_draw())) {
            const int W = 1920, H = 1080; static ComPtr<ID3D12Resource> rt; static D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_RENDER_TARGET; auto h = cpu(rtvh.Get(), RTV_OFF, rtvs);
            if (!rt) { D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 1}}; rt = make(D3D12_HEAP_TYPE_DEFAULT, img(W, H, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), st, &cv); dev->CreateRenderTargetView(rt.Get(), nullptr, h); }
            compose(h, W, H, id, aspect); boot_shot(rt.Get(), st, W, H);
        }
        submit(); begin(); return;
    }
    if (resize_req) {
        resize_req = false; RECT c; GetClientRect(wnd, &c);
        if (c.right > 0 && c.bottom > 0 && (c.right != bbw || c.bottom != bbh)) { submit(); wait_idle(); for (auto& b : bb) b.Reset(); ck(sc->ResizeBuffers(3, c.right, c.bottom, DXGI_FORMAT_UNKNOWN, sc_flags), "resize"); make_backbuffers(); begin(); }
    }
    int i = sc->GetCurrentBackBufferIndex(); D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_PRESENT; barrier(bb[i].Get(), st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    auto h = cpu(rtvh.Get(), RTV_BB + i, rtvs); compose(h, bbw, bbh, id, aspect); boot_shot(bb[i].Get(), st, bbw, bbh);
    bound = false; barrier(bb[i].Get(), st, D3D12_RESOURCE_STATE_PRESENT); submit(); sc_turn = false; { HRESULT pr = sc->Present(iv, 0); g_occluded = pr == DXGI_STATUS_OCCLUDED; ck(pr, "present"); } begin();
}
void r_capture(int id, const char* path) {
    if (id <= 0 || !tex[id].r) return; static const int M = getenv("JN_SHOTSCALE") ? atoi(getenv("JN_SHOTSCALE")) : 1, K = M < 1 || M > 5 ? 1 : M; static const int W = (g_wide ? 896 : 640) * K, H = (g_wide ? 504 : 480) * K, P = W * 4; static ComPtr<ID3D12Resource> rt, rb; static D3D12_RESOURCE_STATES st;
    if (!rt) { D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}; rt = make(D3D12_HEAP_TYPE_DEFAULT, img(W, H, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), st = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv); rb = make(D3D12_HEAP_TYPE_READBACK, buf(P * H), D3D12_RESOURCE_STATE_COPY_DEST); dev->CreateRenderTargetView(rt.Get(), nullptr, cpu(rtvh.Get(), RTV_CAP, rtvs)); }
    barrier(rt.Get(), st, D3D12_RESOURCE_STATE_RENDER_TARGET); target(cpu(rtvh.Get(), RTV_CAP, rtvs), 0, 0, W, H); blit(id, 0, 0, 0, 1, 1); barrier(rt.Get(), st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION s = {rt.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, d = {rb.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; d.PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, (UINT)W, (UINT)H, 1, (UINT)P}}; cl->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr);
    submit(); wait_idle(); u8* m; if (SUCCEEDED(rb->Map(0, nullptr, (void**)&m))) { write_png(path, m, P, W, H); rb->Unmap(0, nullptr); } begin();
}
}
