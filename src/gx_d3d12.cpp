// Direct3D 12 renderer for the GX front end.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <vector>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>
#include "gx_internal.h"
#include "gx_shaders.h"
using Microsoft::WRL::ComPtr;

namespace {
const int FRAMES = 3, MAX_TEX = 8192, SRV_EFB = MAX_TEX, SRV_DEPTH = MAX_TEX + 1;
const UINT64 UPLOAD = 96ull << 20;
int SCALE = 3;
struct Frame { ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12Resource> up; u8* map; UINT64 off, fence; };
struct Texture { ComPtr<ID3D12Resource> r; int w, h, rtv; D3D12_RESOURCE_STATES st; bool sharp; };
struct Trash { UINT64 fence; ComPtr<ID3D12Resource> r; int id, rtv; };
ComPtr<ID3D12Device> dev; ComPtr<ID3D12CommandQueue> q; ComPtr<ID3D12GraphicsCommandList> cl; ComPtr<IDXGISwapChain3> sc; ComPtr<ID3D12Fence> fence;
HANDLE evt; UINT64 fval = 0; Frame fr[FRAMES]; int fi = 0; HWND wnd; int bbw, bbh; bool tearing, resize_req;
ComPtr<ID3D12DescriptorHeap> srvh, smph, rtvh, dsvh; UINT srvs, smps, rtvs;
ComPtr<ID3D12RootSignature> rs; ComPtr<ID3D12Resource> efb, depth, bb[3]; ComPtr<ID3DBlob> gvs, gps, bvs, bps;
D3D12_RESOURCE_STATES efb_st, depth_st;
std::unordered_map<u64, ComPtr<ID3D12PipelineState>> psos; ComPtr<ID3D12PipelineState> blit_pso;
std::vector<Texture> tex; std::vector<int> free_ids, free_rtv; std::vector<Trash> trash; std::unordered_map<u64, int> samplers;
bool bound = false; u64 last_pso; int cur_blit = 0;
enum { RTV_EFB = 0, RTV_BB = 1, RTV_CAP = 4, RTV_TEX = 5, RTV_MAX = 256 };

bool ck(HRESULT h, const char* what) { if (SUCCEEDED(h)) return true; rt_log("d3d12: %s failed (%08X)", what, (unsigned)h); if (dev && dev->GetDeviceRemovedReason() != S_OK) { rt_log("d3d12: device removed (%08X)", (unsigned)dev->GetDeviceRemovedReason()); g_quit = 2; } return false; }
D3D12_CPU_DESCRIPTOR_HANDLE cpu(ID3D12DescriptorHeap* h, int i, UINT s) { auto d = h->GetCPUDescriptorHandleForHeapStart(); d.ptr += (SIZE_T)i * s; return d; }
void barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES& s, D3D12_RESOURCE_STATES n) {
    if (s == n) return; D3D12_RESOURCE_BARRIER b = {}; b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, s, n}; cl->ResourceBarrier(1, &b); s = n;
}
void begin() {
    Frame& f = fr[fi];
    if (fence->GetCompletedValue() < f.fence) { fence->SetEventOnCompletion(f.fence, evt); WaitForSingleObject(evt, 5000); }
    UINT64 done = fence->GetCompletedValue(); size_t k = 0;
    for (auto& t : trash) if (t.fence <= done) { if (t.id >= 0) free_ids.push_back(t.id); if (t.rtv >= 0) free_rtv.push_back(t.rtv); } else trash[k++] = t;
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
void srv(ID3D12Resource* r, int slot, DXGI_FORMAT f) { D3D12_SHADER_RESOURCE_VIEW_DESC s = {}; s.Format = f; s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; s.Texture2D.MipLevels = (UINT)-1; dev->CreateShaderResourceView(r, &s, cpu(srvh.Get(), slot, srvs)); }
ComPtr<ID3DBlob> compile(const char* src, const char* e, const char* t) {
    ComPtr<ID3DBlob> b, err; HRESULT h = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, e, t, D3DCOMPILE_OPTIMIZATION_LEVEL1 | D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES, 0, &b, &err);
    if (FAILED(h)) rt_log("shader %s: %s", e, err ? (const char*)err->GetBufferPointer() : "?"); return b;
}
void make_backbuffers() {
    DXGI_SWAP_CHAIN_DESC1 d; sc->GetDesc1(&d); bbw = d.Width; bbh = d.Height;
    for (int i = 0; i < 3; i++) { sc->GetBuffer(i, IID_PPV_ARGS(&bb[i])); dev->CreateRenderTargetView(bb[i].Get(), nullptr, cpu(rtvh.Get(), RTV_BB + i, rtvs)); }
}
void bind_efb() {
    barrier(efb.Get(), efb_st, D3D12_RESOURCE_STATE_RENDER_TARGET); barrier(depth.Get(), depth_st, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    if (bound) return;
    auto r = cpu(rtvh.Get(), RTV_EFB, rtvs); auto d = dsvh->GetCPUDescriptorHandleForHeapStart(); cl->OMSetRenderTargets(1, &r, FALSE, &d);
    D3D12_VIEWPORT v = {0, 0, (float)(EFB_W * SCALE), (float)(EFB_H * SCALE), 0, 1}; cl->RSSetViewports(1, &v);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); bound = true; last_pso = ~0ull;
}
ID3D12PipelineState* pso(const GxDrawState* s, u64 key) {
    auto it = psos.find(key); if (it != psos.end()) return it->second.Get();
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
    ComPtr<ID3D12PipelineState> p; ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&p)), "pipeline"); psos[key] = p; return p.Get();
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
} // namespace

extern "C" {
int r_init(void* hwnd) {
    wnd = (HWND)hwnd; if (const char* s = getenv("JN_SCALE")) { SCALE = atoi(s); if (SCALE < 1 || SCALE > 8) SCALE = 3; }
    if (getenv("JN_D3DDEBUG")) { ComPtr<ID3D12Debug> d; if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d)))) d->EnableDebugLayer(); }
    ComPtr<IDXGIFactory6> fac; if (!ck(CreateDXGIFactory2(0, IID_PPV_ARGS(&fac)), "dxgi factory")) return 0;
    ComPtr<IDXGIAdapter1> ad;
    for (UINT i = 0; fac->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&ad)) == S_OK; i++) if (SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)))) break;
    if (!dev) { rt_log("error: no Direct3D 12 graphics card found"); return 0; }
    DXGI_ADAPTER_DESC1 ads; ad->GetDesc1(&ads); rt_log("gpu: %ls, %dx internal resolution", ads.Description, SCALE);
    D3D12_COMMAND_QUEUE_DESC qd = {}; if (!ck(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)), "queue")) return 0;
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)); evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    for (auto& f : fr) { dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.alloc)); f.up = make(D3D12_HEAP_TYPE_UPLOAD, buf(UPLOAD), D3D12_RESOURCE_STATE_GENERIC_READ); if (!f.up) return 0; f.up->Map(0, nullptr, (void**)&f.map); }
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, fr[0].alloc.Get(), nullptr, IID_PPV_ARGS(&cl)); cl->Close();
    auto heap = [&](D3D12_DESCRIPTOR_HEAP_TYPE t, UINT n, bool vis, ComPtr<ID3D12DescriptorHeap>& h) { D3D12_DESCRIPTOR_HEAP_DESC d = {t, n, vis ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE}; ck(dev->CreateDescriptorHeap(&d, IID_PPV_ARGS(&h)), "heap"); return dev->GetDescriptorHandleIncrementSize(t); };
    srvs = heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, MAX_TEX + 2, true, srvh); smps = heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 256, true, smph); rtvs = heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, RTV_MAX, false, rtvh); heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, false, dsvh);
    D3D12_DESCRIPTOR_RANGE r1 = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, UINT_MAX, 0, 0, 0}, r2 = {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 256, 0, 0, 0}; D3D12_ROOT_PARAMETER p[4] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[1].DescriptorTable = {1, &r1}; p[2].DescriptorTable = {1, &r2}; p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[3].Constants = {1, 0, 8};
    D3D12_STATIC_SAMPLER_DESC ss = {}; ss.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; ss.MaxLOD = 100; ss.RegisterSpace = 1; ss.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    D3D12_ROOT_SIGNATURE_DESC rd = {4, p, 1, &ss, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; ComPtr<ID3DBlob> rb, re;
    if (!ck(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &rb, &re), "root signature")) return 0; dev->CreateRootSignature(0, rb->GetBufferPointer(), rb->GetBufferSize(), IID_PPV_ARGS(&rs));
    gvs = compile(HLSL_GX, "vs", "vs_5_1"); gps = compile(HLSL_GX, "ps", "ps_5_1"); bvs = compile(HLSL_BLIT, "vs", "vs_5_1"); bps = compile(HLSL_BLIT, "ps", "ps_5_1"); if (!gvs || !gps || !bvs || !bps) return 0;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {}; d.pRootSignature = rs.Get(); d.VS = {bvs->GetBufferPointer(), bvs->GetBufferSize()}; d.PS = {bps->GetBufferPointer(), bps->GetBufferSize()}; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; d.NumRenderTargets = 1; d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.SampleMask = ~0u; d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; d.BlendState.RenderTarget[0].RenderTargetWriteMask = 15;
    if (!ck(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&blit_pso)), "blit pipeline")) return 0;
    D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}, dv = {}; dv.Format = DXGI_FORMAT_D32_FLOAT; dv.DepthStencil.Depth = 1;
    efb = make(D3D12_HEAP_TYPE_DEFAULT, img(EFB_W * SCALE, EFB_H * SCALE, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), efb_st = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv);
    depth = make(D3D12_HEAP_TYPE_DEFAULT, img(EFB_W * SCALE, EFB_H * SCALE, 1, DXGI_FORMAT_R32_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL), depth_st = D3D12_RESOURCE_STATE_DEPTH_WRITE, &dv); if (!efb || !depth) return 0;
    dev->CreateRenderTargetView(efb.Get(), nullptr, cpu(rtvh.Get(), RTV_EFB, rtvs)); D3D12_DEPTH_STENCIL_VIEW_DESC dd = {DXGI_FORMAT_D32_FLOAT, D3D12_DSV_DIMENSION_TEXTURE2D}; dev->CreateDepthStencilView(depth.Get(), &dd, dsvh->GetCPUDescriptorHandleForHeapStart());
    srv(efb.Get(), SRV_EFB, DXGI_FORMAT_R8G8B8A8_UNORM); srv(depth.Get(), SRV_DEPTH, DXGI_FORMAT_R32_FLOAT);
    tex.resize(MAX_TEX); for (int i = MAX_TEX - 1; i > 0; i--) free_ids.push_back(i); for (int i = RTV_MAX - 1; i >= RTV_TEX; i--) free_rtv.push_back(i);
    if (wnd) {
        BOOL t = FALSE; fac->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &t, sizeof t); tearing = t;
        DXGI_SWAP_CHAIN_DESC1 s = {}; s.Format = DXGI_FORMAT_R8G8B8A8_UNORM; s.SampleDesc.Count = 1; s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; s.BufferCount = 3; s.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; s.Flags = tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        ComPtr<IDXGISwapChain1> s1; if (!ck(fac->CreateSwapChainForHwnd(q.Get(), wnd, &s, nullptr, nullptr, &s1), "swap chain")) return 0; fac->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER); s1.As(&sc); make_backbuffers();
    }
    begin(); u32 white = 0xFFFFFFFF; const u32* wp = &white; tex[0] = {}; int id = r_tex_create(1, 1, 1, &wp); srv(tex[id].r.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    return 1;
}
void r_shutdown(void) { if (dev) { submit(); wait_idle(); } }
void r_resize(void) { resize_req = true; }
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
void r_tex_free(int id) { if (id <= 0 || !tex[id].r) return; trash.push_back({fval + 1, tex[id].r, id, tex[id].rtv}); tex[id].r.Reset(); }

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
    if (key != last_pso) { cl->SetPipelineState(pso(s, key)); last_pso = key; }
    D3D12_VERTEX_BUFFER_VIEW vv = {ga + vo, (UINT)vb, sizeof(GxVertex)}; D3D12_INDEX_BUFFER_VIEW iv = {ga + io, (UINT)ib, DXGI_FORMAT_R16_UINT};
    D3D12_RECT r = {s->scissor[0] * SCALE, s->scissor[1] * SCALE, s->scissor[2] * SCALE, s->scissor[3] * SCALE};
    cl->RSSetScissorRects(1, &r); cl->IASetVertexBuffers(0, 1, &vv); cl->IASetIndexBuffer(&iv); cl->SetGraphicsRootConstantBufferView(0, ga + o); cl->DrawIndexedInstanced(ni, 1, 0, 0, 0);
}

int r_efb_copy(int x, int y, int w, int h, int half, int mode, int reuse) {
    int tw = (half ? w / 2 : w) * SCALE, th = (half ? h / 2 : h) * SCALE, id = reuse;
    if (tw < 1) tw = 1; if (th < 1) th = 1;
    if (id <= 0 || !tex[id].r || tex[id].w != tw || tex[id].h != th || tex[id].rtv < 0) {
        if (free_rtv.empty()) { rt_log("d3d12: out of render targets"); return reuse > 0 ? reuse : 0; }
        id = new_id(); Texture& t = tex[id]; t = {}; t.w = tw; t.h = th; t.rtv = free_rtv.back(); free_rtv.pop_back();
        D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}; t.r = make(D3D12_HEAP_TYPE_DEFAULT, img(tw, th, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), t.st = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv);
        dev->CreateRenderTargetView(t.r.Get(), nullptr, cpu(rtvh.Get(), t.rtv, rtvs)); srv(t.r.Get(), id, DXGI_FORMAT_R8G8B8A8_UNORM);
    }
    Texture& t = tex[id]; barrier(t.r.Get(), t.st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (mode >= 11) barrier(depth.Get(), depth_st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); else barrier(efb.Get(), efb_st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    target(cpu(rtvh.Get(), t.rtv, rtvs), 0, 0, (float)tw, (float)th);
    blit(mode >= 11 ? SRV_DEPTH : SRV_EFB, mode, (float)x / EFB_W, (float)y / EFB_H, (float)(x + w) / EFB_W, (float)(y + h) / EFB_H);
    barrier(t.r.Get(), t.st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); return id;
}
void r_blit(int id, int x, int y, int w, int h) {
    barrier(efb.Get(), efb_st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    target(cpu(rtvh.Get(), RTV_EFB, rtvs), (float)(x * SCALE), (float)(y * SCALE), (float)(w * SCALE), (float)(h * SCALE));
    blit(id, 1, 0, 0, 1, 1);
}
void r_clear(int x, int y, int w, int h, int color, int alpha, int z, const float c[4], float zv) {
    bind_efb(); D3D12_RECT r = {x * SCALE, y * SCALE, (x + w) * SCALE, (y + h) * SCALE}; (void)alpha;
    if (r.right > EFB_W * SCALE) r.right = EFB_W * SCALE; if (r.bottom > EFB_H * SCALE) r.bottom = EFB_H * SCALE;
    if (color) cl->ClearRenderTargetView(cpu(rtvh.Get(), RTV_EFB, rtvs), c, 1, &r);
    if (z) cl->ClearDepthStencilView(dsvh->GetCPUDescriptorHandleForHeapStart(), D3D12_CLEAR_FLAG_DEPTH, zv, 0, 1, &r);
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
void r_present(int id, float aspect) {
    if (!sc) { submit(); begin(); return; }
    if (resize_req) {
        resize_req = false; RECT c; GetClientRect(wnd, &c);
        if (c.right > 0 && c.bottom > 0 && (c.right != bbw || c.bottom != bbh)) { submit(); wait_idle(); for (auto& b : bb) b.Reset(); ck(sc->ResizeBuffers(3, c.right, c.bottom, DXGI_FORMAT_UNKNOWN, tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0), "resize"); make_backbuffers(); begin(); }
    }
    int i = sc->GetCurrentBackBufferIndex(); D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_PRESENT; barrier(bb[i].Get(), st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    auto h = cpu(rtvh.Get(), RTV_BB + i, rtvs); const float black[4] = {0, 0, 0, 1}; cl->ClearRenderTargetView(h, black, 0, nullptr);
    if (id > 0 && tex[id].r) { float w = (float)bbw, ht = (float)bbh; if (w > ht * aspect) w = ht * aspect; else ht = w / aspect; target(h, (bbw - w) / 2, (bbh - ht) / 2, w, ht); blit(id, 0, 0, 0, 1, 1); }
    bound = false; barrier(bb[i].Get(), st, D3D12_RESOURCE_STATE_PRESENT); submit(); { int iv = g_fast ? 0 : r_vsync_interval(); HRESULT pr = sc->Present(iv, 0); g_occluded = pr == DXGI_STATUS_OCCLUDED; ck(pr, "present"); } begin();
}
void r_capture(int id, const char* path) {
    if (id <= 0 || !tex[id].r) return; static const int M = getenv("JN_SHOTSCALE") ? atoi(getenv("JN_SHOTSCALE")) : 1, K = M < 1 || M > 4 ? 1 : M; const int W = 640 * K, H = 480 * K, P = W * 4; static ComPtr<ID3D12Resource> rt, rb; static D3D12_RESOURCE_STATES st;
    if (!rt) { D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}}; rt = make(D3D12_HEAP_TYPE_DEFAULT, img(W, H, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), st = D3D12_RESOURCE_STATE_RENDER_TARGET, &cv); rb = make(D3D12_HEAP_TYPE_READBACK, buf(P * H), D3D12_RESOURCE_STATE_COPY_DEST); dev->CreateRenderTargetView(rt.Get(), nullptr, cpu(rtvh.Get(), RTV_CAP, rtvs)); }
    barrier(rt.Get(), st, D3D12_RESOURCE_STATE_RENDER_TARGET); target(cpu(rtvh.Get(), RTV_CAP, rtvs), 0, 0, W, H); blit(id, 0, 0, 0, 1, 1); barrier(rt.Get(), st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION s = {rt.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, d = {rb.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}; d.PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, (UINT)W, (UINT)H, 1, (UINT)P}}; cl->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr);
    submit(); wait_idle(); u8* m; if (SUCCEEDED(rb->Map(0, nullptr, (void**)&m))) { write_png(path, m, P, W, H); rb->Unmap(0, nullptr); } begin();
}
}
