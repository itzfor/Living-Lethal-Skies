// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Smoke in a picture of its own (part of D3D11HwRenderer, gs_hw_renderer.inl).
// Each see-through layer drawn straight into the big picture writes all of its samples: at 6x with 8x MSAA a few layers over the whole view cost 5 ms and more, and a
// burning city has dozens. Smoke is soft: it is drawn into a picture of twice the game's own size, whatever the setting, with the scene's depth in the same size, and then
// laid over the scene once. At the edge of a plane or a house only those dots count that are as far away as what stands there, so the edge stays sharp.
// PS2X_BIG_SMOKE=1: the way before, for comparison.
        static constexpr const char *kSmokeShader = R"HLSL(
cbuffer C : register(b0) { float4 gSize; float4 gScale; } // xy: dots of the small picture, z: how many times smaller; x: the game's depth of nothing
#ifdef MANY
Texture2DMS<float> gDepth : register(t0);
float depthAt(int2 p) { return gDepth.Load(p, 0); }
#else
Texture2D<float> gDepth : register(t0);
float depthAt(int2 p) { return gDepth.Load(int3(p, 0)); }
#endif
Texture2D<float4> gSmoke : register(t1);
Texture2D<float> gSmall : register(t2);
float4 vsMain(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0.0, 1.0); }
float psDepth(float4 pos : SV_Position) : SV_Depth { return depthAt(int2(pos.xy * gSize.z)); }
float nearness(float stored) { return max(stored * 4294967296.0 - gScale.x, 1.0); } // goes with 1 / distance
float4 psLay(float4 pos : SV_Position) : SV_Target
{
    float2 at = pos.xy / gSize.z - 0.5, f = frac(at);
    int2 first = int2(floor(at)), last = int2(gSize.xy) - 1;
    float here = nearness(depthAt(int2(pos.xy))), sum = 0.0;
    float4 all = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        int2 o = int2(k & 1, k >> 1), p = clamp(first + o, 0, last);
        float there = nearness(gSmall.Load(int3(p, 0)));
        float w = ((o.x ? f.x : 1.0 - f.x) * (o.y ? f.y : 1.0 - f.y) + 1e-3) / (0.03 + abs(there - here) / max(there, here));
        all += gSmoke.Load(int3(p, 0)) * w;
        sum += w;
    }
    all /= sum;
    if (all.a <= 0.0 && dot(all.rgb, 1.0) <= 0.0)
        discard;
    return all;
}
)HLSL";
        bool smokeReady(const ColorTarget &ct)
        {
            if (m_smokeFailed)
                return false;
            const auto failed = [&]() { m_smokeFailed = true; std::fprintf(stderr, "[smoke] no picture of its own\n"); return false; };
            if (!m_smokeVs || m_smokeMsaa != m_msaa)
            {
                hwRelease(m_smokeVs), hwRelease(m_smokePs[0]), hwRelease(m_smokePs[1]);
                m_smokeMsaa = m_msaa;
                const D3D_SHADER_MACRO many[] = {{"MANY", "1"}, {nullptr, nullptr}};
                ID3DBlob *code[3] = {}, *err = nullptr;
                const char *const entry[3] = {"vsMain", "psDepth", "psLay"};
                bool ok = true;
                for (int k = 0; k < 3; ++k)
                {
                    ok = ok && SUCCEEDED(cachedD3DCompile(kSmokeShader, std::strlen(kSmokeShader), "gs_hw_smoke.hlsl", m_msaa > 1u ? many : nullptr, nullptr, entry[k], k == 0 ? "vs_5_0" : "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code[k], &err));
                    if (err)
                        std::fprintf(stderr, "[smoke] %s\n", static_cast<const char *>(err->GetBufferPointer()));
                    hwRelease(err);
                }
                ok = ok && SUCCEEDED(m_dev->CreateVertexShader(code[0]->GetBufferPointer(), code[0]->GetBufferSize(), nullptr, &m_smokeVs));
                for (int k = 0; k < 2; ++k)
                    ok = ok && SUCCEEDED(m_dev->CreatePixelShader(code[k + 1]->GetBufferPointer(), code[k + 1]->GetBufferSize(), nullptr, &m_smokePs[k]));
                for (ID3DBlob *&b : code)
                    hwRelease(b);
                if (!m_smokeCb)
                {
                    D3D11_BUFFER_DESC bd{};
                    bd.ByteWidth = 32;
                    bd.Usage = D3D11_USAGE_DYNAMIC;
                    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                    ok = ok && SUCCEEDED(m_dev->CreateBuffer(&bd, nullptr, &m_smokeCb));
                }
                if (!ok)
                    return failed();
            }
            const uint32_t less = (static_cast<uint32_t>(m_scale) + 1u) / 2u;
            uint32_t w = (ct.w + less - 1u) / less, h = (ct.h + less - 1u) / less;
            if (m_smokeTex && w <= m_smokeW && h <= m_smokeH && less == m_smokeLess) // the game's two picture buffers are of different height: large enough for both
                return true;
            if (m_smokeTex && less == m_smokeLess)
                w = std::max(w, m_smokeW), h = std::max(h, m_smokeH);
            dropSmoke();
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R16G16B16A16_UNORM; // finer than the big picture, and cut off at 1 like it
            td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            bool ok = SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &m_smokeTex)) && SUCCEEDED(m_dev->CreateRenderTargetView(m_smokeTex, nullptr, &m_smokeRtv)) && SUCCEEDED(m_dev->CreateShaderResourceView(m_smokeTex, nullptr, &m_smokeSrv));
            td.Format = DXGI_FORMAT_R32_TYPELESS;
            td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
            D3D11_DEPTH_STENCIL_VIEW_DESC vd{};
            vd.Format = DXGI_FORMAT_D32_FLOAT;
            vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            D3D11_SHADER_RESOURCE_VIEW_DESC rd{};
            rd.Format = DXGI_FORMAT_R32_FLOAT;
            rd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            rd.Texture2D.MipLevels = 1;
            ok = ok && SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &m_smokeDepth)) && SUCCEEDED(m_dev->CreateDepthStencilView(m_smokeDepth, &vd, &m_smokeDsv)) && SUCCEEDED(m_dev->CreateShaderResourceView(m_smokeDepth, &rd, &m_smokeDepthSrv));
            if (!ok)
                return dropSmoke(), failed();
            m_smokeW = w, m_smokeH = h, m_smokeLess = less;
            std::fprintf(stderr, "[smoke] %ux%u for a picture of %ux%u\n", w, h, ct.w, ct.h);
            return true;
        }
        void dropSmoke()
        {
            m_smokeCt = nullptr, m_smokeDt = nullptr;
            hwRelease(m_smokeSrv), hwRelease(m_smokeRtv), hwRelease(m_smokeTex), hwRelease(m_smokeDepthSrv), hwRelease(m_smokeDsv), hwRelease(m_smokeDepth);
        }
        // One pass over the part of the view that a rectangle covers (dots of the big picture).
        void smokePass(int k, const D3D11_RECT &part)
        {
            m_ctx->IASetInputLayout(nullptr);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_smokeVs, nullptr, 0);
            m_ctx->PSSetShader(m_smokePs[k], nullptr, 0);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(m_ctx->Map(m_smokeCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            {
                const float p[8] = {static_cast<float>(m_smokeW), static_cast<float>(m_smokeH), static_cast<float>(m_smokeLess), 0, static_cast<float>(m_zBase), 0, 0, 0};
                std::memcpy(m.pData, p, sizeof(p));
                m_ctx->Unmap(m_smokeCb, 0);
            }
            m_ctx->PSSetConstantBuffers(0, 1, &m_smokeCb);
            m_ctx->RSSetState(m_rs);
            const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(k == 0 ? m_smokeW : m_smokeCt->w), static_cast<float>(k == 0 ? m_smokeH : m_smokeCt->h), 0.0f, 1.0f};
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->RSSetScissorRects(1, &part);
            m_ctx->Draw(3, 0);
            ID3D11ShaderResourceView *const none[3] = {};
            m_ctx->PSSetShaderResources(0, 3, none);
            m_detailOn = false;
            m_vuBound = false;
            m_vuLastCt = nullptr, m_vuLastDt = nullptr;
        }
        bool beginSmoke(ColorTarget *ct, DepthTarget *dt)
        {
            if (m_smokeCt)
                return true;
            if (!smokeReady(*ct))
                return false;
            m_smokeCt = ct, m_smokeDt = dt;
            m_smokePart = {1 << 20, 1 << 20, 0, 0};
            const float none[4] = {};
            m_ctx->ClearRenderTargetView(m_smokeRtv, none);
            m_ctx->OMSetRenderTargets(0, nullptr, m_smokeDsv);
            m_ctx->OMSetBlendState(m_bs, none, 0xFFFFFFFFu);
            m_ctx->OMSetDepthStencilState(m_ds[3], 0); // always, writes
            m_ctx->PSSetShaderResources(0, 1, &dt->srv);
            smokePass(0, {0, 0, static_cast<LONG>(m_smokeW), static_cast<LONG>(m_smokeH)});
            return true;
        }
        void laySmoke()
        {
            ColorTarget *const ct = m_smokeCt;
            if (m_smokePart.right > m_smokePart.left && m_smokePart.bottom > m_smokePart.top)
            {
                const float none[4] = {};
                m_ctx->OMSetRenderTargets(1, &ct->rtv, nullptr);
                m_ctx->OMSetBlendState(blendState(kBlendPre | ((D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE) << 8)), none, 0xFFFFFFFFu);
                m_ctx->OMSetDepthStencilState(m_ds[2], 0);
                ID3D11ShaderResourceView *const in[3] = {m_smokeDt->srv, m_smokeSrv, m_smokeDepthSrv};
                m_ctx->PSSetShaderResources(0, 3, in);
                smokePass(1, m_smokePart);
                ct->dirty = true;
            }
            ++m_smokeLaid;
            if (static const bool log = std::getenv("PS2X_SMOKE_LOG") != nullptr; log && m_smokeLaid % 300u == 0u)
                std::fprintf(stderr, "[smoke] laid over the scene %llu times in %llu pictures\n", (unsigned long long)m_smokeLaid, (unsigned long long)m_frame);
            m_smokeCt = nullptr, m_smokeDt = nullptr;
        }
        ID3D11VertexShader *m_smokeVs = nullptr;
        ID3D11PixelShader *m_smokePs[2] = {};
        ID3D11Buffer *m_smokeCb = nullptr;
        ID3D11Texture2D *m_smokeTex = nullptr, *m_smokeDepth = nullptr;
        ID3D11RenderTargetView *m_smokeRtv = nullptr;
        ID3D11DepthStencilView *m_smokeDsv = nullptr;
        ID3D11ShaderResourceView *m_smokeSrv = nullptr, *m_smokeDepthSrv = nullptr;
        ColorTarget *m_smokeCt = nullptr; // where the smoke drawn so far belongs, nullptr = none waits
        DepthTarget *m_smokeDt = nullptr;
        D3D11_RECT m_smokePart{};
        uint32_t m_smokeW = 0, m_smokeH = 0, m_smokeLess = 0, m_smokeMsaa = 0;
        uint64_t m_smokeLaid = 0;
        bool m_smokeFailed = false, m_smokeNext = false; // what comes after this flush() is smoke too
