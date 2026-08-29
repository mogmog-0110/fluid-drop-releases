// fluidtetris: WebGPU 側のシミュレーションが回っているかを確かめる最小の経路。
//
// ゲーム層は使わない。粒子の塊を 1 つ置いて 120 フレーム進め、重心が下がるかを見る。
// カーネルの取り違え・束の順番違い・間接引数の潰し合いは、ここで必ず「動かない」
// として出る。ブラウザで開き window.__simtest を読む
// (tools/build_web.py --selftest でビルドし、tools/shot_web.py で開く)。

#include <cstdio>
#include <cstring>

#include <emscripten.h>
#include <emscripten/html5.h>
#include <webgpu/webgpu_cpp.h>

#include "GameState.hpp"
#include "SimGpuWeb.hpp"

namespace
{
wgpu::Instance g_instance;
wgpu::Device g_device;
ft::SimGpuWeb g_sim;
ft::GameState g_gs;
int g_frame = 0;

void report(const char* text)
{
    std::printf("[simtest] %s\n", text);
    EM_ASM({ window.__simtest = UTF8ToString($0); }, text);
}

// 10x10 セルの塊を y=100 付近に置く。材質は弾性体（ゼリー帯）
std::uint32_t makeBlock(CpuParticle* out)
{
    std::uint32_t n = 0;
    for (int gy = 0; gy < 12; ++gy)
    {
        for (int gx = 0; gx < 12; ++gx)
        {
            CpuParticle p = {};
            p.px = 30.0f + static_cast<float>(gx) * 0.5f;
            p.py = 100.0f + static_cast<float>(gy) * 0.5f;
            p.f00 = 1.0f; p.f11 = 1.0f;
            p.liquidDensity = 1.0f;
            p.mass = 0.25f;
            p.material = 1.0f; // MaterialElastic
            p.volume = 0.25f;
            p.logJp = 1.0f;
            p.enabled = 1.0f;
            out[n++] = p;
        }
    }
    return n;
}

void step()
{
    if (g_frame == 0)
    {
        const std::uint32_t n = makeBlock(g_sim.piece());
        g_sim.count()[0] = n;
        g_gs.lastCount = 0;
        g_gs.pendingSpawn = n;
    }
    g_gs.worldYaruki = 0.5f;
    g_sim.fillSimConstants(0.0f, 0.0f, 0.0f, 0.0f, g_gs);
    g_sim.beginFrame();
    if (g_frame == 0)
    {
        g_sim.recordPieceAppend(0, g_gs.pendingSpawn);
        g_gs.lastCount = static_cast<int>(g_gs.pendingSpawn);
        g_gs.pendingSpawn = 0;
    }
    g_sim.recordSim(false);
    g_sim.recordEmitAndIndirect();
    g_sim.recordBukkitize();
    g_sim.recordReadbacks(g_gs.lastCount);
    g_sim.submitFrame();
    if (g_sim.particleCount() > 0) { g_gs.lastCount = g_sim.particleCount(); }

    ++g_frame;
    if (g_frame == 120)
    {
        const CpuParticle* ps = g_sim.particleData();
        char buf[256];
        if (ps == nullptr)
        {
            report("粒子の読み戻しが届かない");
        }
        else
        {
            double sy = 0.0, sx = 0.0;
            int live = 0;
            for (int i = 0; i < g_sim.particleCount(); ++i)
            {
                if (ps[i].enabled == 0.0f) { continue; }
                sx += ps[i].px; sy += ps[i].py; ++live;
            }
            std::snprintf(buf, sizeof(buf),
                          "count=%d live=%d 重心=(%.2f, %.2f) 初期 y=102.75",
                          g_sim.particleCount(), live,
                          live ? sx / live : 0.0, live ? sy / live : 0.0);
            report(buf);
        }
        emscripten_cancel_main_loop();
    }
}
} // namespace

int main()
{
    g_instance = wgpu::CreateInstance(nullptr);
    g_instance.RequestAdapter(nullptr, wgpu::CallbackMode::AllowSpontaneous,
        [](wgpu::RequestAdapterStatus st, wgpu::Adapter adapter, wgpu::StringView, ...) {
            if (st != wgpu::RequestAdapterStatus::Success) { report("adapter 取得失敗"); return; }
            adapter.RequestDevice(nullptr, wgpu::CallbackMode::AllowSpontaneous,
                [](wgpu::RequestDeviceStatus ds, wgpu::Device dev, wgpu::StringView, ...) {
                    if (ds != wgpu::RequestDeviceStatus::Success)
                    {
                        report("device 取得失敗");
                        return;
                    }
                    g_device = dev;
                    if (!g_sim.init(dev)) { report("SimGpuWeb::init 失敗"); return; }
                    emscripten_set_main_loop(step, 0, 0);
                });
        });
    return 0;
}
