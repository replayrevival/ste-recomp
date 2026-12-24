/* SPDX-License-Identifier: GPL-2.0-or-later */
/* ste_postfx.c (c487): extras drawn on the presented picture by the exe itself, called from ste_overlay_frame before the in-game menu. Everything is off by default.
 *   - [video] show_fps = 0 | 1 (env STE_VIDEO_SHOW_FPS): game frames per second (the game's D3DDevice_Swap calls, not the number of presents), top-left corner.
 *   - [video] cas = 0 (off) | 0.01 .. 1 (env STE_VIDEO_CAS): sharpening of the presented picture (c488). The filter is a port of the no-scaling path of AMD FidelityFX CAS
 *     (ffx_cas.h, GPUOpen-Effects/FidelityFX-CAS commit 9fabcc9), Copyright (c) 2017-2019 Advanced Micro Devices, Inc., MIT licence:
 *       Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software
 *       without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
 *       persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice and this permission notice shall be included in all copies
 *       or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 *       MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 *       LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#include <windows.h>
#define COBJMACROS
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ste_smaa_hlsl.h"
#include "AreaTex.h"    /* SMAA lookup textures, unchanged upstream files (MIT, notice in ste_smaa_hlsl.h) */
#include "SearchTex.h"

extern volatile unsigned ste_swap_count;   /* ste_pb_hook.c */

static int g_show_fps;
static float g_cas;   /* 0 = off */
static int g_aa;      /* 1 = SMAA */

void ste_postfx_set_aa(const char *value) { g_aa = value && strstr(value, "smaa") ? 1 : 0; }   /* "off", "smaa"; the MSAA words of the menu spec are not implemented */

static int truthy(const char *v) { return v && v[0] && strcmp(v, "0") && _stricmp(v, "off") && _stricmp(v, "false") && _stricmp(v, "no"); }

void ste_postfx_set_show_fps(const char *value) { g_show_fps = truthy(value); }

void ste_postfx_set_cas(const char *value)
{
    float v = value ? (float)atof(value) : 0.0f;
    g_cas = v > 1.0f ? 1.0f : v > 0.0f ? v : 0.0f;
}

void ste_postfx_read_ini(const char *ini)
{
    char b[32] = ""; const char *e = getenv("STE_VIDEO_SHOW_FPS");
    if (ini && *ini) GetPrivateProfileStringA("video", "show_fps", "0", b, sizeof b, ini);
    ste_postfx_set_show_fps(e && *e ? e : b);
    b[0] = 0; e = getenv("STE_VIDEO_CAS");
    if (ini && *ini) GetPrivateProfileStringA("video", "cas", "0", b, sizeof b, ini);
    ste_postfx_set_cas(e && *e ? e : b);
    b[0] = 0; e = getenv("STE_VIDEO_AA");
    if (ini && *ini) GetPrivateProfileStringA("video", "aa", "off", b, sizeof b, ini);
    ste_postfx_set_aa(e && *e ? e : b);
    fprintf(stderr, "[POSTFX] show_fps=%d cas=%.2f aa=%s\n", g_show_fps, g_cas, g_aa ? "smaa" : "off"); fflush(stderr);
}

/* seven-segment digits drawn with ClearView rectangles: no shader, no font, no pipeline state touched */
static void fill(ID3D11DeviceContext1 *c, ID3D11RenderTargetView *rtv, int x, int y, int w, int h, float r, float g, float b)
{
    float col[4]; D3D11_RECT rc;
    col[0] = r; col[1] = g; col[2] = b; col[3] = 1.0f;
    rc.left = x; rc.top = y; rc.right = x + w; rc.bottom = y + h;
    ID3D11DeviceContext1_ClearView(c, (ID3D11View *)rtv, col, &rc, 1);
}

static void draw_number(ID3D11DeviceContext1 *c, ID3D11RenderTargetView *rtv, unsigned n, int height)
{
    /* segments a b c d e f g = bits 0..6 */
    static const unsigned char seg[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    int t = height / 360 > 1 ? height / 360 : 1;   /* stroke: 3 px at 1080p */
    int w = 5 * t, h = 9 * t, gap = 2 * t, x, y, i, digits;
    unsigned v, div;
    if (n > 999) n = 999;
    digits = n > 99 ? 3 : n > 9 ? 2 : 1;
    x = 4 * t; y = 4 * t;
    fill(c, rtv, x - 2 * t, y - 2 * t, digits * w + (digits - 1) * gap + 4 * t, h + 4 * t, 0.0f, 0.0f, 0.0f);
    for (i = 0, div = digits == 3 ? 100 : digits == 2 ? 10 : 1; i < digits; ++i, div /= 10, x += w + gap) {
        unsigned char s; int mid = y + (h - t) / 2;
        v = (n / div) % 10; s = seg[v];
        if (s & 0x01) fill(c, rtv, x, y, w, t, 1, 1, 1);
        if (s & 0x02) fill(c, rtv, x + w - t, y, t, mid - y + t, 1, 1, 1);
        if (s & 0x04) fill(c, rtv, x + w - t, mid, t, y + h - mid, 1, 1, 1);
        if (s & 0x08) fill(c, rtv, x, y + h - t, w, t, 1, 1, 1);
        if (s & 0x10) fill(c, rtv, x, mid, t, y + h - mid, 1, 1, 1);
        if (s & 0x20) fill(c, rtv, x, y, t, mid - y + t, 1, 1, 1);
        if (s & 0x40) fill(c, rtv, x, mid, w, t, 1, 1, 1);
    }
}

/* ---- sharpening: the back buffer is copied, then drawn back through the filter ---- */
static const char g_cas_hlsl[] =
    "Texture2D tx : register(t0);\n"
    "cbuffer C : register(b0) { float peak; float3 pad; };\n"
    "float4 vs(uint id : SV_VertexID) : SV_POSITION { return float4((id == 2) ? 3.0 : -1.0, (id == 1) ? 3.0 : -1.0, 0.0, 1.0); }\n"
    "float3 L(int2 p, int2 m) { return tx.Load(int3(clamp(p, int2(0, 0), m), 0)).rgb; }\n"
    "float4 ps(float4 pos : SV_POSITION) : SV_TARGET {\n"
    "  uint tw, th; tx.GetDimensions(tw, th); int2 m = int2(tw, th) - 1; int2 p = int2(pos.xy);\n"
    "  float3 a = L(p + int2(-1,-1), m), b = L(p + int2(0,-1), m), c = L(p + int2(1,-1), m);\n"
    "  float3 d = L(p + int2(-1, 0), m), e = L(p, m),              f = L(p + int2(1, 0), m);\n"
    "  float3 g = L(p + int2(-1, 1), m), h = L(p + int2(0, 1), m), i = L(p + int2(1, 1), m);\n"
    "  float3 mn = min(min(min(d, e), f), min(b, h)); mn += min(min(min(mn, a), c), min(g, i));\n"
    "  float3 mx = max(max(max(d, e), f), max(b, h)); mx += max(max(max(mx, a), c), max(g, i));\n"
    "  float3 amp = sqrt(saturate(min(mn, 2.0 - mx) / max(mx, 1.0 / 1024.0)));\n"
    "  float w = amp.g * peak;\n"   /* upstream default: the green weight for all channels */
    "  return float4(saturate((b * w + d * w + f * w + h * w + e) / (1.0 + 4.0 * w)), 1.0);\n"
    "}\n";

static ID3D11Device *g_dev;
static ID3D11VertexShader *g_vs;
static ID3D11PixelShader *g_ps;
static ID3D11Buffer *g_cb;
static ID3D11Texture2D *g_copy;
static ID3D11ShaderResourceView *g_srv;
static D3D11_TEXTURE2D_DESC g_desc;
static int g_cas_failed;

static int cas_shaders(ID3D11Device *dev)
{
    ID3DBlob *vb = NULL, *pb = NULL, *err = NULL; D3D11_BUFFER_DESC bd; int ok = 0;
    if (FAILED(D3DCompile(g_cas_hlsl, sizeof g_cas_hlsl - 1, "cas", NULL, NULL, "vs", "vs_4_0", 0, 0, &vb, &err))) goto done;
    if (FAILED(D3DCompile(g_cas_hlsl, sizeof g_cas_hlsl - 1, "cas", NULL, NULL, "ps", "ps_4_0", 0, 0, &pb, &err))) goto done;
    if (FAILED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vb), ID3D10Blob_GetBufferSize(vb), NULL, &g_vs))) goto done;
    if (FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(pb), ID3D10Blob_GetBufferSize(pb), NULL, &g_ps))) goto done;
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_cb));
done:
    if (!ok) fprintf(stderr, "[POSTFX] cas disabled: %s\n", err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "could not create the shader objects");
    if (vb) ID3D10Blob_Release(vb); if (pb) ID3D10Blob_Release(pb); if (err) ID3D10Blob_Release(err);
    return ok;
}

static void cas_pass(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11RenderTargetView *rtv)
{
    ID3D11Resource *res = NULL; ID3D11Texture2D *bb = NULL; D3D11_TEXTURE2D_DESC d; D3D11_VIEWPORT vp;
    ID3D11ShaderResourceView *nul = NULL; float cb[4] = { 0, 0, 0, 0 };
    if (g_cas_failed) return;
    if (dev != g_dev) { g_dev = dev; g_vs = NULL; g_ps = NULL; g_cb = NULL; g_copy = NULL; g_srv = NULL; }   /* a new device (not released: the old one is gone) */
    if (!g_vs && !cas_shaders(dev)) { g_cas_failed = 1; return; }
    ID3D11View_GetResource((ID3D11View *)rtv, &res);
    if (!res) return;
    if (FAILED(ID3D11Resource_QueryInterface(res, &IID_ID3D11Texture2D, (void **)&bb))) { ID3D11Resource_Release(res); return; }
    ID3D11Texture2D_GetDesc(bb, &d);
    if (!g_copy || d.Width != g_desc.Width || d.Height != g_desc.Height || d.Format != g_desc.Format) {
        D3D11_TEXTURE2D_DESC c = d;
        if (g_srv) { ID3D11ShaderResourceView_Release(g_srv); g_srv = NULL; }
        if (g_copy) { ID3D11Texture2D_Release(g_copy); g_copy = NULL; }
        c.Usage = D3D11_USAGE_DEFAULT; c.BindFlags = D3D11_BIND_SHADER_RESOURCE; c.CPUAccessFlags = 0; c.MiscFlags = 0; c.MipLevels = 1; c.ArraySize = 1;
        if (d.SampleDesc.Count != 1 || FAILED(ID3D11Device_CreateTexture2D(dev, &c, NULL, &g_copy)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_copy, NULL, &g_srv))) {
            fprintf(stderr, "[POSTFX] cas disabled: cannot copy the back buffer (format %d)\n", (int)d.Format); g_cas_failed = 1; goto out;
        }
        g_desc = d;
        fprintf(stderr, "[POSTFX] cas active on %ux%u\n", d.Width, d.Height); fflush(stderr);
    }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)g_copy, res);
    cb[0] = -1.0f / (8.0f - 3.0f * g_cas);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g_cb, 0, NULL, cb, 0, 0);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)d.Width; vp.Height = (float)d.Height; vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_VSSetShader(ctx, g_vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_cb);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &g_srv);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &nul);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
out:
    ID3D11Texture2D_Release(bb); ID3D11Resource_Release(res);
}

/* ---- c490: SMAA 1x (Jimenez et al., https://github.com/iryoku/smaa, MIT; see ste_smaa_hlsl.h) on the presented picture: colour edge detection, blend weights, neighbourhood blending ---- */
static const char g_smaa_head[] =
    "cbuffer C : register(b0) { float4 rt; };\n#define SMAA_RT_METRICS rt\n#define SMAA_HLSL_4_1 1\n#define SMAA_PRESET_HIGH 1\n";
static const char g_smaa_tail[] =
    "\nTexture2D t0 : register(t0); Texture2D t1 : register(t1); Texture2D t2 : register(t2);\n"
    "struct V { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float2 pix : TEXCOORD1; float4 o0 : TEXCOORD2; float4 o1 : TEXCOORD3; float4 o2 : TEXCOORD4; };\n"
    "V full(uint id) { V v = (V)0; v.uv = float2((id << 1) & 2, id & 2); v.pos = float4(v.uv * float2(2, -2) + float2(-1, 1), 0, 1); return v; }\n"
    "V evs(uint id : SV_VertexID) { V v = full(id); float4 o[3]; SMAAEdgeDetectionVS(v.uv, o); v.o0 = o[0]; v.o1 = o[1]; v.o2 = o[2]; return v; }\n"
    "float4 eps(V v) : SV_TARGET { float4 o[3] = { v.o0, v.o1, v.o2 }; return float4(SMAAColorEdgeDetectionPS(v.uv, o, t0), 0, 0); }\n"
    "V wvs(uint id : SV_VertexID) { V v = full(id); float4 o[3]; SMAABlendingWeightCalculationVS(v.uv, v.pix, o); v.o0 = o[0]; v.o1 = o[1]; v.o2 = o[2]; return v; }\n"
    "float4 wps(V v) : SV_TARGET { float4 o[3] = { v.o0, v.o1, v.o2 }; return SMAABlendingWeightCalculationPS(v.uv, v.pix, o, t0, t1, t2, float4(0, 0, 0, 0)); }\n"
    "V nvs(uint id : SV_VertexID) { V v = full(id); SMAANeighborhoodBlendingVS(v.uv, v.o0); return v; }\n"
    "float4 nps(V v) : SV_TARGET { return SMAANeighborhoodBlendingPS(v.uv, v.o0, t0, t1); }\n";

static struct {
    ID3D11Device *dev; ID3D11VertexShader *vs[3]; ID3D11PixelShader *ps[3]; ID3D11Buffer *cb; ID3D11SamplerState *smp[2];
    ID3D11Texture2D *area, *search, *copy, *edges, *weights; ID3D11ShaderResourceView *area_v, *search_v, *copy_v, *edges_v, *weights_v;
    ID3D11RenderTargetView *edges_t, *weights_t; D3D11_TEXTURE2D_DESC desc; int failed;
} S;

static int smaa_init(ID3D11Device *dev)
{
    static const char *const vn[3] = { "evs", "wvs", "nvs" }, *const pn[3] = { "eps", "wps", "nps" };
    size_t a = sizeof g_smaa_head - 1, b = sizeof g_smaa_hlsl, c = sizeof g_smaa_tail - 1; char *src = (char *)malloc(a + b + c);
    D3D11_BUFFER_DESC bd; D3D11_SAMPLER_DESC sd; D3D11_TEXTURE2D_DESC td; D3D11_SUBRESOURCE_DATA init; int i, ok = 0; ID3DBlob *blob = NULL, *err = NULL;
    if (!src) return 0;
    memcpy(src, g_smaa_head, a); memcpy(src + a, g_smaa_hlsl, b); memcpy(src + a + b, g_smaa_tail, c);
    for (i = 0; i < 3; ++i) {
        if (FAILED(D3DCompile(src, a + b + c, "smaa", NULL, NULL, vn[i], "vs_4_1", 0, 0, &blob, &err))) goto done;
        if (FAILED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &S.vs[i]))) goto done;
        ID3D10Blob_Release(blob); blob = NULL; if (err) { ID3D10Blob_Release(err); err = NULL; }
        if (FAILED(D3DCompile(src, a + b + c, "smaa", NULL, NULL, pn[i], "ps_4_1", 0, 0, &blob, &err))) goto done;
        if (FAILED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &S.ps[i]))) goto done;
        ID3D10Blob_Release(blob); blob = NULL; if (err) { ID3D10Blob_Release(err); err = NULL; }
    }
    memset(&bd, 0, sizeof bd); bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &S.cb))) goto done;
    memset(&sd, 0, sizeof sd); sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(ID3D11Device_CreateSamplerState(dev, &sd, &S.smp[0]))) goto done;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (FAILED(ID3D11Device_CreateSamplerState(dev, &sd, &S.smp[1]))) goto done;
    memset(&td, 0, sizeof td); td.MipLevels = 1; td.ArraySize = 1; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.Width = AREATEX_WIDTH; td.Height = AREATEX_HEIGHT; td.Format = DXGI_FORMAT_R8G8_UNORM; memset(&init, 0, sizeof init); init.pSysMem = areaTexBytes; init.SysMemPitch = AREATEX_PITCH;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, &init, &S.area)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)S.area, NULL, &S.area_v))) goto done;
    td.Width = SEARCHTEX_WIDTH; td.Height = SEARCHTEX_HEIGHT; td.Format = DXGI_FORMAT_R8_UNORM; init.pSysMem = searchTexBytes; init.SysMemPitch = SEARCHTEX_PITCH;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, &init, &S.search)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)S.search, NULL, &S.search_v))) goto done;
    ok = 1;
done:
    if (!ok) fprintf(stderr, "[POSTFX] smaa disabled: %s\n", err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "could not create the objects");
    if (blob) ID3D10Blob_Release(blob); if (err) ID3D10Blob_Release(err); free(src);
    return ok;
}

static int smaa_target(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *bb, DXGI_FORMAT fmt, ID3D11Texture2D **tex, ID3D11ShaderResourceView **srv, ID3D11RenderTargetView **rt)
{
    D3D11_TEXTURE2D_DESC d = *bb;
    if (rt && *rt) { ID3D11RenderTargetView_Release(*rt); *rt = NULL; }
    if (*srv) { ID3D11ShaderResourceView_Release(*srv); *srv = NULL; }
    if (*tex) { ID3D11Texture2D_Release(*tex); *tex = NULL; }
    d.Format = fmt; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (rt ? D3D11_BIND_RENDER_TARGET : 0); d.CPUAccessFlags = 0; d.MiscFlags = 0; d.MipLevels = 1; d.ArraySize = 1;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &d, NULL, tex)) && SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)*tex, NULL, srv))
        && (!rt || SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)*tex, NULL, rt)));
}

static void smaa_draw(ID3D11DeviceContext *ctx, int pass, ID3D11RenderTargetView *out, ID3D11ShaderResourceView *t0, ID3D11ShaderResourceView *t1, ID3D11ShaderResourceView *t2)
{
    ID3D11ShaderResourceView *v[3], *nul[3] = { NULL, NULL, NULL };
    v[0] = t0; v[1] = t1; v[2] = t2;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &out, NULL);
    ID3D11DeviceContext_VSSetShader(ctx, S.vs[pass], NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, S.ps[pass], NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 3, v);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 3, nul);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
}

static void smaa_pass(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11RenderTargetView *rtv)
{
    ID3D11Resource *res = NULL; ID3D11Texture2D *bb = NULL; D3D11_TEXTURE2D_DESC d; D3D11_VIEWPORT vp; float m[4]; static const float zero[4] = { 0, 0, 0, 0 };
    if (dev != S.dev) { memset(&S, 0, sizeof S); S.dev = dev; if (!smaa_init(dev)) S.failed = 1; }
    if (S.failed) return;
    ID3D11View_GetResource((ID3D11View *)rtv, &res);
    if (!res) return;
    if (FAILED(ID3D11Resource_QueryInterface(res, &IID_ID3D11Texture2D, (void **)&bb))) { ID3D11Resource_Release(res); return; }
    ID3D11Texture2D_GetDesc(bb, &d);
    if (!S.copy || d.Width != S.desc.Width || d.Height != S.desc.Height || d.Format != S.desc.Format) {
        if (d.SampleDesc.Count != 1 || !smaa_target(dev, &d, d.Format, &S.copy, &S.copy_v, NULL) || !smaa_target(dev, &d, DXGI_FORMAT_R8G8_UNORM, &S.edges, &S.edges_v, &S.edges_t)
            || !smaa_target(dev, &d, DXGI_FORMAT_R8G8B8A8_UNORM, &S.weights, &S.weights_v, &S.weights_t)) {
            fprintf(stderr, "[POSTFX] smaa disabled: cannot create the targets (format %d)\n", (int)d.Format); S.failed = 1; goto out;
        }
        S.desc = d;
        fprintf(stderr, "[POSTFX] smaa active on %ux%u\n", d.Width, d.Height); fflush(stderr);
    }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)S.copy, res);
    m[0] = 1.0f / (float)d.Width; m[1] = 1.0f / (float)d.Height; m[2] = (float)d.Width; m[3] = (float)d.Height;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)S.cb, 0, NULL, m, 0, 0);
    vp.TopLeftX = 0; vp.TopLeftY = 0; vp.Width = (float)d.Width; vp.Height = (float)d.Height; vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_RSSetState(ctx, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &S.cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &S.cb);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 2, S.smp);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, S.edges_t, zero);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, S.weights_t, zero);
    smaa_draw(ctx, 0, S.edges_t, S.copy_v, NULL, NULL);
    smaa_draw(ctx, 1, S.weights_t, S.edges_v, S.area_v, S.search_v);
    smaa_draw(ctx, 2, rtv, S.copy_v, S.weights_v, NULL);
out:
    ID3D11Texture2D_Release(bb); ID3D11Resource_Release(res);
}

void ste_postfx_frame(void *device, void *rtv, int w, int h)
{
    static ULONGLONG since; static unsigned first, shown; static int have;
    ID3D11DeviceContext *ctx = NULL; ID3D11DeviceContext1 *ctx1 = NULL;
    ULONGLONG now; unsigned frames;
    (void)w;
    if (!device || !rtv) return;
    if (g_aa) {   /* anti-aliasing first, sharpening after it */
        ID3D11Device_GetImmediateContext((ID3D11Device *)device, &ctx);
        if (ctx) { smaa_pass((ID3D11Device *)device, ctx, (ID3D11RenderTargetView *)rtv); ID3D11DeviceContext_Release(ctx); ctx = NULL; }
    }
    if (g_cas > 0.0f) {   /* before the counter, so the digits are not sharpened */
        ID3D11Device_GetImmediateContext((ID3D11Device *)device, &ctx);
        if (ctx) { cas_pass((ID3D11Device *)device, ctx, (ID3D11RenderTargetView *)rtv); ID3D11DeviceContext_Release(ctx); ctx = NULL; }
    }
    if (!g_show_fps) { have = 0; return; }
    now = GetTickCount64();
    frames = ste_swap_count;
    if (!have) { have = 1; since = now; first = frames; shown = 0; }
    else if (now - since >= 500) {
        shown = (unsigned)(((unsigned long long)(frames - first) * 1000u + (now - since) / 2) / (now - since));
        since = now; first = frames;
    }
    ID3D11Device_GetImmediateContext((ID3D11Device *)device, &ctx);
    if (ctx && SUCCEEDED(ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1)) && ctx1) {
        draw_number(ctx1, (ID3D11RenderTargetView *)rtv, shown, h);
        ID3D11DeviceContext1_Release(ctx1);
    }
    if (ctx) ID3D11DeviceContext_Release(ctx);
}
