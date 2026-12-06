#pragma once
// VISUAL EFFECTS: the game's own engine effects, each shown or left out to lighten the GPU and CPU on a phone
// (effects_fx.cpp, hooks.cpp, native/vulkan.cpp). Every effect is shown by default, as the game has it
#include <array>
#include <cstdint>
#include <initializer_list>

#include "common/options.h"

namespace effects {

enum Effect : uint32_t {
    kLampGlow,
    kExplosionFire,
    kSmokeParticles,
    kRibbonTrails,
    kExplosionFlares,
    kWallImpactDust,
    kBulletFx,
    kMuzzleFlash,
    kBulletHoles,
    kGlassDebris,
    kShellCasings,
    kWeatherFx,
    kGroundCover,
    kAtmosphericFog,
    kScreenBlur,
    kDropShadows,
    kSpecularLighting,
    kLightTextureFilter,
    kAggressiveLod,
    kFastPhysicsSleep,
    kEffects,
};
inline constexpr uint32_t kAllEffects = (1u << kEffects) - 1;

// an effect's row reads ON while the effect is shown. The last four are no effect but the engine's full quality
// (specular light, trilinear and anisotropic textures, the game's LOD, the physics' own rest), named so ON is still
// the game's own
inline constexpr std::array<const char*, kEffects> kLabels{{
    "LAMP GLOW AND BLOOM",
    "EXPLOSION FIRE",
    "SMOKE PARTICLES",
    "ROCKET AND DEBRIS TRAILS",
    "EXPLOSION FLARES",
    "WALL IMPACT DUST",
    "BULLET TRACERS",
    "MUZZLE FLASH",
    "BULLET HOLES",
    "GLASS DEBRIS",
    "SHELL CASINGS",
    "WEATHER EFFECTS",
    "GRASS AND BUSHES",
    "DISTANCE FOG",
    "SCREEN BLUR AND DISTORTION",
    "DROP SHADOWS",
    "SPECULAR LIGHTING",
    "TRILINEAR TEXTURE FILTER",
    "FULL DETAIL LOD",
    "FULL PHYSICS",
}};

// EFFECTS QUALITY: the effects left out a level, each with the last's. MEDIUM leaves out the full screen passes and
// what is hardly seen, LOW the particles, decals and costlier shading besides, LOWEST every one. Not stored: the
// rows as they are name it, CUSTOM any other set, so a row changed by hand shows CUSTOM
enum Quality : uint32_t { kLowest, kLow, kMedium, kHigh, kCustom, kQualities };
inline constexpr const char* kQualityNames[kQualities] = {"LOWEST", "LOW", "MEDIUM", "HIGH", "CUSTOM"};
constexpr uint32_t Bits(std::initializer_list<Effect> list) {
    uint32_t mask = 0;
    for (Effect e : list) mask |= 1u << e;
    return mask;
}
inline constexpr uint32_t kMediumOff = Bits({kLampGlow, kScreenBlur, kWeatherFx, kExplosionFlares, kDropShadows,
                                             kShellCasings, kFastPhysicsSleep});
inline constexpr uint32_t kLowOff =
    kMediumOff | Bits({kSmokeParticles, kRibbonTrails, kWallImpactDust, kBulletHoles, kGlassDebris, kGroundCover,
                       kSpecularLighting, kLightTextureFilter});
inline constexpr uint32_t kQualityOff[kQualities] = {kAllEffects, kLowOff, kMediumOff, 0, 0};

inline Quality CurrentQuality() {
    uint32_t off = game::Opt().effects_off & kAllEffects;
    for (uint32_t q = kLowest; q <= kHigh; q++)
        if (off == kQualityOff[q]) return Quality(q);
    return kCustom;
}
inline void SetQuality(Quality q) {
    if (q <= kHigh) game::Opt().effects_off = kQualityOff[q];
}

// any thread: the effect is left out now
inline bool Prune(Effect e) { return game::Opt().effects_off >> e & 1; }

// the particle groups' look (the type's +0x68 blend, +0xD4 flags, 0x158B70): 0 alpha (smoke, dust, steam), 1 additive
// (fire, fireballs, sparks), 2 subtractive (a car blast's black smoke); flag 2 self lit, drawn in the glow bucket 3
inline bool DropParticle(uint32_t blend, uint8_t flags, uint32_t bucket) {
    if (bucket == 3) return Prune(kExplosionFire) || Prune(kLampGlow);
    bool fire = blend == 1 || (flags & 2);
    return Prune(fire ? kExplosionFire : kSmokeParticles);
}

}  // namespace effects
