// VISUAL EFFECTS' cuts in the engine (effects.h): the game's routines for an effect left out before they draw or
// spawn anything, each returning as its own ret would (its stack arguments popped). The effect's other routines run
// on: an update with nothing spawned, a pass with nothing to draw. The rest of the cuts are hooks.cpp's (muzzle flash,
// tracers, physics sleep, LOD, ground cover, reload blur) and native/vulkan.cpp's (specular, fog, texture filter,
// bloom's composite)
#include <algorithm>
#include <cstdint>

#include "game/effects.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;
using effects::Prune;

namespace {

bool Mapped(uint32_t address, uint32_t size) {
    return address >= 0x10000u && address <= UINT32_MAX - size && mem::IsCommitted(address) &&
           mem::IsCommitted(address + size - 1);
}

// particle groups a bucket, sorted for the frame (0x159910): the counts and the lists, 150 a bucket. Buckets 0 to 2
// are the full and the offscreen resolutions, 3 the self lit glow's
constexpr uint32_t kBucketCounts = 0x2D9EA0;
constexpr uint32_t kBucketLists = 0x2D9540;
constexpr uint32_t kBucketList = 0x258;
constexpr uint32_t kBucketCap = 150;
constexpr uint32_t kGroupType = 0;
constexpr uint32_t kTypeBlend = 0x68;
constexpr uint32_t kTypeFlags = 0xD4;

}  // namespace

// LAMP GLOW: the lamps' glare halos (display+0xCAB4, 0x178C20, edi its render targets, ret 0). Its normal way out
// leaves the targets' first two words 0, which the next frame's tests
X86_EXTERN_FUNC(__imp__sub_00178C20);
X86_FUNC(sub_00178C20) {
    if (Prune(effects::kLampGlow)) {
        if (Mapped(ctx.edi, 8)) {
            W32(ctx.edi, 0);
            W32(ctx.edi + 4, 0);
        }
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_00178C20(ctx, base);
}

// and bloom's three full screen passes (0x171A10, called three times by 0x177BF0, ret 0x10)
X86_EXTERN_FUNC(__imp__sub_00171A10);
X86_FUNC(sub_00171A10) {
    if (Prune(effects::kLampGlow)) {
        Return(ctx, 0, 4);
        return;
    }
    __imp__sub_00171A10(ctx, base);
}

// EXPLOSION FIRE, SMOKE PARTICLES: the frame's particle groups as sorted into buckets (0x159910, ret 4), each dropped
// by its look, so fire goes and smoke stays or the other way round
X86_EXTERN_FUNC(__imp__sub_00159910);
X86_FUNC(sub_00159910) {
    __imp__sub_00159910(ctx, base);
    if (!Prune(effects::kExplosionFire) && !Prune(effects::kSmokeParticles) &&
        !Prune(effects::kLampGlow))
        return;
    for (uint32_t bucket = 0; bucket < 4; bucket++) {
        uint32_t counted = kBucketCounts + bucket * 4;
        int32_t count = int32_t(R32(counted));
        if (count <= 0) continue;
        uint32_t list = kBucketLists + bucket * kBucketList;
        uint32_t kept = 0;
        for (uint32_t i = 0; i < std::min(uint32_t(count), kBucketCap); i++) {
            uint32_t group = R32(list + i * 4);
            if (!Mapped(group, 4)) continue;
            uint32_t type = R32(group + kGroupType);
            bool drop = Mapped(type, kTypeFlags + 4) &&
                        effects::DropParticle(R32(type + kTypeBlend), G<uint8_t>(type + kTypeFlags), bucket);
            if (!drop) W32(list + kept++ * 4, group);
        }
        W32(counted, kept);
    }
}

// ROCKET AND DEBRIS TRAILS: the ribbon trails' pass (world+0x2D020, 0x16FC40, ret 0), before it sets any state
X86_EXTERN_FUNC(__imp__sub_0016FC40);
X86_FUNC(sub_0016FC40) {
    if (Prune(effects::kRibbonTrails)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_0016FC40(ctx, base);
}

// EXPLOSION FLARES: the blasts' and flashes' flares (world+0x82B20, 0x165300, ret 0), a picture only
X86_EXTERN_FUNC(__imp__sub_00165300);
X86_FUNC(sub_00165300) {
    if (Prune(effects::kExplosionFlares)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_00165300(ctx, base);
}

// WALL IMPACT DUST: a bullet's puff of dust and plaster where it strikes (world+0x68AF0, 0x15F2E0, ret 0)
X86_EXTERN_FUNC(__imp__sub_0015F2E0);
X86_FUNC(sub_0015F2E0) {
    if (Prune(effects::kWallImpactDust)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_0015F2E0(ctx, base);
}

// BULLET HOLES: the decals' three draw loops (world+0x33030, ret 0 each)
X86_EXTERN_FUNC(__imp__sub_0016C510);
X86_FUNC(sub_0016C510) {
    if (Prune(effects::kBulletHoles)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_0016C510(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_0016C4C0);
X86_FUNC(sub_0016C4C0) {
    if (Prune(effects::kBulletHoles)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_0016C4C0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_0016C440);
X86_FUNC(sub_0016C440) {
    if (Prune(effects::kBulletHoles)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_0016C440(ctx, base);
}

// GLASS DEBRIS: no shards spawned (0x165AD0, ret 8). Their update and draw run on, with none: the draw's tail (into
// 0x16F920) puts render states back that later passes may count on
X86_EXTERN_FUNC(__imp__sub_00165AD0);
X86_FUNC(sub_00165AD0) {
    if (Prune(effects::kGlassDebris)) {
        Return(ctx, 0, 2);
        return;
    }
    __imp__sub_00165AD0(ctx, base);
}

// SHELL CASINGS: the spent cases' physics (0x16BAA0, ret 4) and their meshes' pass (world+0x506D0, 0x173650, ret 4).
// Their spawn (0x162FE0) is left alone: its result is used
X86_EXTERN_FUNC(__imp__sub_0016BAA0);
X86_FUNC(sub_0016BAA0) {
    if (Prune(effects::kShellCasings)) {
        Return(ctx, 0, 1);
        return;
    }
    __imp__sub_0016BAA0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00173650);
X86_FUNC(sub_00173650) {
    if (Prune(effects::kShellCasings)) {
        Return(ctx, 0, 1);
        return;
    }
    __imp__sub_00173650(ctx, base);
}

// WEATHER EFFECTS: the full screen rain, snow and falling ash (world+0x5B40, 0x1777A0, ret 4); its callers set
// their own state after it
X86_EXTERN_FUNC(__imp__sub_001777A0);
X86_FUNC(sub_001777A0) {
    if (Prune(effects::kWeatherFx)) {
        Return(ctx, 0, 1);
        return;
    }
    __imp__sub_001777A0(ctx, base);
}

// SCREEN BLUR AND DISTORTION: the blur (0x1772E0, ret 4) and the screen effect's pass (0x173C30, ret 0) after bloom
// in 0x177BF0: a reload's, a hit's and a blast's blur and warp
X86_EXTERN_FUNC(__imp__sub_001772E0);
X86_FUNC(sub_001772E0) {
    if (Prune(effects::kScreenBlur)) {
        Return(ctx, 0, 1);
        return;
    }
    __imp__sub_001772E0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00173C30);
X86_FUNC(sub_00173C30) {
    if (Prune(effects::kScreenBlur)) {
        Return(ctx, 0, 0);
        return;
    }
    __imp__sub_00173C30(ctx, base);
}

// DROP SHADOWS: the blob under characters and objects (0x1700B0, ret 4)
X86_EXTERN_FUNC(__imp__sub_001700B0);
X86_FUNC(sub_001700B0) {
    if (Prune(effects::kDropShadows)) {
        Return(ctx, 0, 1);
        return;
    }
    __imp__sub_001700B0(ctx, base);
}

// BULLET TRACERS: a bullet's spark and ricochet slot (0x1BAA40, ret 0x18), its result unused
X86_EXTERN_FUNC(__imp__sub_001BAA40);
X86_FUNC(sub_001BAA40) {
    if (Prune(effects::kBulletFx)) {
        Return(ctx, ctx.eax, 6);
        return;
    }
    __imp__sub_001BAA40(ctx, base);
}
