// The cheats page's enemy aids, drawn over the finished frame with the view the scene was drawn with:
// ESP LINES a line from the top middle of the frame to each living enemy, ESP BOX a box round it, ESP LINE SIZE their
// thickness. ENEMY HEALTH BAR: ON HIT over an enemy the player has hit lately, fading out; ALWAYS over every enemy the
// player can see, the game's own ray test of a bullet from the eye. AIMBOT: while the player aims in the view turns
// to the body of the living enemy nearest the crosshair. AIM ASSIST: while the player turns or fires, the view is
// pulled a little toward that body and slowed over it
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

#include "common/options.h"
#include "game/layout.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

using namespace kernel;
using namespace layout;

namespace touch {
bool Firing();  // native/touch.cpp: a fire button of the touch controls, or a controller's right trigger, is held
}

namespace {

using Clock = std::chrono::steady_clock;

// character: kind 1 an enemy or a squad mate (the game's aim assist takes only those), its position the one its
// update makes a velocity of. The world is Y up: that update zeroes Y for the speed along the ground
constexpr uint32_t kCharKind = 0xC4;
constexpr uint32_t kCharPosition = 0xA0;  // its feet
constexpr uint32_t kCharHealth = 0x2F0;   // float
constexpr uint32_t kCharDying = 0x384;
constexpr uint32_t kEnemyKind = 1;
// a soldier's foe flag: the crosshair over a soldier is red with it, green without (0x139E18), as over a squad mate
constexpr uint32_t kCharHostile = 0x39C;

// the player's controller: yaw positive left, pitch positive down, in degrees (mouse.cpp)
constexpr uint32_t kControllerYaw = 0x18;
constexpr uint32_t kControllerPitch = 0x1C;
// the player's eye and the zoom of the aim, above 1 while it aims in (hooks.cpp's ZoomStep)
constexpr uint32_t kPlayerEye = 0x100;
constexpr uint32_t kPlayerZoom = 0x2A4;

constexpr float kHeight = 1.8f;    // world units are metres: the near plane is 0.08
constexpr float kHead = 1.7f;      // over the feet, the top of a standing soldier
constexpr float kOverHead = 2.0f;  // a health bar's place
constexpr float kChest = 1.2f;     // where the aimbot and the aim assist aim: the body, a bigger hit than the head
constexpr float kNear = 0.08f;     // clip w nearer than this is behind the camera
constexpr float kCone = 30.0f;     // degrees from the crosshair the aimbot takes an enemy in
constexpr float kPull = 1.0f;      // of the aimbot's turn to the target, a frame
constexpr float kDegrees = 180.0f / 3.14159265f;

// an enemy counts while its update ran this recently: none once the game pauses, no flicker between ticks
constexpr auto kSeen = std::chrono::milliseconds(250);
constexpr size_t kMaxEnemies = 64;

struct Seen {
    uint32_t who;
    Clock::time_point at;
};
Seen g_seen[kMaxEnemies];
size_t g_count;

// the scene's view and projection, row vectors: clip = position * view * projection
float g_view[16], g_projection[16];
bool g_camera;
uint32_t g_camera_frame;  // counts the scene's draws: the aimbot and the aim assist turn once for each view they read

bool Guest(uint32_t p, uint32_t bytes) { return p >= 0x80000000u && p <= 0x84000000u - bytes; }

uint32_t Me() { return R32(kWorld) ? R32(kWorld) + kWorldPlayer : 0; }

// another side than the player's: a squad mate is kind 1 too, without the foe flag
bool Enemy(uint32_t who) {
    uint32_t me = Me();
    if (!me || who == me || !Guest(who, kCharHostile + 4) || R32(who + kCharKind) != kEnemyKind) return false;
    return R32(who + kCharHostile) != 0;
}

bool Alive(uint32_t who) { return !R32(who + kCharDying) && G<float>(who + kCharHealth) > 0; }

void Remember(uint32_t who) {
    auto now = Clock::now();
    for (size_t i = 0; i < g_count; i++)
        if (g_seen[i].who == who) {
            g_seen[i].at = now;
            return;
        }
    if (g_count < kMaxEnemies) {
        g_seen[g_count++] = {who, now};
        return;
    }
    // full: the one seen longest ago goes
    Seen* oldest = g_seen;
    for (Seen& s : g_seen)
        if (s.at < oldest->at) oldest = &s;
    *oldest = {who, now};
}

// the living enemies updated within kSeen
template <typename F>
void EachEnemy(F&& f) {
    auto now = Clock::now();
    for (size_t i = 0; i < g_count; i++) {
        uint32_t who = g_seen[i].who;
        if (now - g_seen[i].at > kSeen || !Enemy(who) || R32(who + kCharDying)) continue;
        f(who);
    }
}

// clip space; false behind the camera
bool Clip(const float p[3], float clip[4]) {
    float eye[4];
    for (int c = 0; c < 4; c++)
        eye[c] = p[0] * g_view[c] + p[1] * g_view[4 + c] + p[2] * g_view[8 + c] + g_view[12 + c];
    for (int c = 0; c < 4; c++)
        clip[c] = eye[0] * g_projection[c] + eye[1] * g_projection[4 + c] + eye[2] * g_projection[8 + c] +
                  eye[3] * g_projection[12 + c];
    return clip[3] > kNear;
}

// the angles of a point from the middle of the view, yaw and pitch as the controller takes them; false behind it
bool Angles(const float p[3], float& yaw, float& pitch) {
    float clip[4];
    if (!Clip(p, clip)) return false;
    yaw = -std::atan(clip[0] / clip[3] / g_projection[0]) * kDegrees;
    pitch = -std::atan(clip[1] / clip[3] / g_projection[5]) * kDegrees;
    return std::isfinite(yaw) && std::isfinite(pitch);
}

// the living enemy whose chest is nearest the crosshair within the cone
bool Nearest(float cone, float& yaw, float& pitch, uint32_t* found_who = nullptr) {
    float best = cone;
    bool found = false;
    EachEnemy([&](uint32_t who) {
        const float* at = &G<float>(who + kCharPosition);
        float chest[3] = {at[0], at[1] + kChest, at[2]}, y, p;
        if (!Angles(chest, y, p)) return;
        float off = std::sqrt(y * y + p * p);
        if (off >= best) return;
        best = off, yaw = y, pitch = p, found = true;
        if (found_who) *found_who = who;
    });
    return found;
}

// ---- enemy health bars ------------------------------------------------------------------------------------------

constexpr auto kShown = std::chrono::milliseconds(3000);
constexpr auto kFade = std::chrono::milliseconds(500);
constexpr float kBarNear = 40.0f, kBarFar = 20.0f;  // whole within kBarNear, faded out over kBarFar past it
constexpr uint32_t kBarsAlways = 2;

// 0x1DAFF0: eax the start, ecx the end (16 byte points), then the world, what it hits (3 the level, as a new bullet's
// test), 0, 1 and where it writes the hit (a bullet: +0x20 how far along): al whether anything was hit
constexpr uint32_t kRayTest = 0x1DAFF0, kLevelMask = 3, kHitAlong = 0x20, kHitSize = 0x90;
constexpr float kClear = 0.97f;  // a hit this far along is the enemy's own wall behind it, not one between

// whether the level stands between the eye and a point, on a stack of the caller's own below its context's
bool Clear(X86Context& ctx, uint32_t world, const float* eye, const float* to) {
    uint32_t sp = (ctx.esp & ~0xFu) - 0x1800;
    uint32_t from = sp + 0x10, end = sp + 0x20, hit = sp + 0x40;
    float a[4] = {eye[0], eye[1], eye[2], 1}, b[4] = {to[0], to[1], to[2], 1};
    std::memcpy(HostPtr(from), a, 16);
    std::memcpy(HostPtr(end), b, 16);
    std::memset(HostPtr(hit), 0, kHitSize);
    X86Context call = ctx;
    call.esp = sp;
    call.eax = from;
    call.ecx = end;
    bool blocked = (CallGuest(call, kRayTest, {world, kLevelMask, 0, 1, hit}) & 0xFF) != 0;
    float along = G<float>(hit + kHitAlong);
    return !blocked || !std::isfinite(along) || along >= kClear;
}

struct Fought {
    float full = 0;  // the most health seen of it: a soldier first hit is whole
    Clock::time_point hit;
    bool dead = false;
    Clock::time_point died;
};
std::map<uint32_t, Fought> g_fought;
uint32_t g_fought_world = 0;

struct Bar {
    float head[3];
    float alpha;  // the fade after its last hit and with the distance
    float share;  // of its health left
};
std::vector<Bar> g_bars;  // the last tick's, game thread's as the draw is

// ---- drawing ----------------------------------------------------------------------------------------------------

// the 2D layer's untextured triangles (eax triangles, ecx their points; float x, y of the points' offset, then a
// float rgba of each point, 16 aligned): in its batch, drawn with its shader and states at the next flush
constexpr uint32_t kTriangles = 0xD5A00;
struct Vertex {
    float x, y;
};
struct Rgba {
    float r, g, b, a;
};
constexpr size_t kSegments = 5;  // the line and the box's four sides
constexpr size_t kBarQuads = 3;  // its outline, its well and its fill
constexpr size_t kMaxVertices = kMaxEnemies * (kSegments + kBarQuads) * 6;

constexpr float kLineWidths[] = {0.0012f, 0.0022f, 0.0035f};  // of the frame's height: ESP LINE SIZE
constexpr float kBoxWidth = 0.45f;                               // of the box's height: a standing soldier's
constexpr float kBarWidth = 0.06f, kBarHeight = 0.008f;         // a health bar's, of the frame's height
constexpr Rgba kEspColour = {70 / 255.0f, 190 / 255.0f, 75 / 255.0f, 150 / 255.0f};

struct Batch {
    Vertex* v;
    Rgba* c;
    size_t n = 0;
    void Quad(const float (&corner)[4][2], Rgba colour) {
        if (n + 6 > kMaxVertices) return;
        for (int i : {0, 1, 2, 2, 1, 3}) {
            v[n] = {corner[i][0], corner[i][1]};
            c[n++] = colour;
        }
    }
    // a segment as a quad of two triangles, its width across it
    void Segment(float x0, float y0, float x1, float y1, float width, Rgba colour) {
        float dx = x1 - x0, dy = y1 - y0;
        float length = std::sqrt(dx * dx + dy * dy);
        if (!(length > 0)) return;
        float nx = -dy / length * width * 0.5f, ny = dx / length * width * 0.5f;
        Quad({{x0 + nx, y0 + ny}, {x0 - nx, y0 - ny}, {x1 + nx, y1 + ny}, {x1 - nx, y1 - ny}}, colour);
    }
    void Rect(float x0, float y0, float x1, float y1, Rgba colour) {
        Quad({{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}}, colour);
    }
};

// the health bar's fill: the HUD's green, orange to red when low
Rgba BarColour(float share, float alpha) {
    constexpr float kLow = 0.19f;
    float r = 70, g = 190, b = 75;
    if (share <= kLow) {
        float t = share / kLow;  // 1 orange to 0 red
        r = 205 + (190 - 205) * t;
        g = 35 + (110 - 35) * t;
        b = 30 + (35 - 30) * t;
    }
    return {r / 255, g / 255, b / 255, alpha};
}

// AIM ASSIST's levels: low, medium, high
struct Assist {
    float cone;      // degrees from the crosshair
    float pull;      // of the way to the target, a frame
    float friction;  // the turn's share over the target
    float track;     // of the target's own move followed
};
constexpr Assist kAssists[] = {{4.0f, 0.04f, 0.75f, 0.35f}, {6.0f, 0.07f, 0.6f, 0.55f}, {8.0f, 0.11f, 0.5f, 0.75f}};
constexpr float kOnTarget = 0.35f;
constexpr auto kEngaged = std::chrono::milliseconds(400);
constexpr float kTrackTurn = 1.5f, kMaxSlide = 3.0f;

}  // namespace

namespace game {

// the device's view and projection as the scene draws them (D3DDevice_SetTransform, view 0 and projection 1)
void EspCamera() {
    uint32_t transforms = SYM(D3D_Device) + XDK_CDevice_Transforms;
    std::memcpy(g_view, HostPtr(transforms), sizeof(g_view));
    std::memcpy(g_projection, HostPtr(transforms + 64), sizeof(g_projection));
    g_camera = true;
    g_camera_frame++;
}

// esi the player's controller in its look update, before the game clamps the pitch and wraps the yaw; while the
// player aims in. The turn is read off the projection, the angles of the target from the middle of the view
void Aimbot(X86Context& ctx) {
    static uint32_t turned;
    uint32_t me = Me();
    if (!Opt().aimbot || !g_camera || !me || turned == g_camera_frame || !(G<float>(me + kPlayerZoom) > 1.01f)) return;
    turned = g_camera_frame;
    float yaw = 0, pitch = 0;
    if (!Nearest(kCone, yaw, pitch)) return;
    G<float>(ctx.esi + kControllerYaw) += yaw * kPull;
    G<float>(ctx.esi + kControllerPitch) += pitch * kPull;
}

// AIM ASSIST, in the same look update. Within the cone the view is pulled toward the nearest enemy's chest, follows
// it as it moves, and the turn is slowed (the friction returned) while the crosshair is on it. Only while the player
// turns or fires, so a still view is never dragged
float AssistAim(X86Context& ctx, bool turning) {
    static uint32_t pulled;
    static float friction = 1;
    static Clock::time_point engaged;
    static uint32_t last_who = 0, last_frame = 0;
    static float last_yaw = 0, last_pitch = 0, last_view_yaw = 0, last_view_pitch = 0;
    uint32_t level = Opt().aim_assist;
    if (!level || !g_camera || !Me()) return 1;
    const Assist& a = kAssists[std::min(level, 3u) - 1];
    auto now = Clock::now();
    if (turning || touch::Firing()) engaged = now;
    if (now - engaged > kEngaged) {
        last_who = 0;
        return 1;
    }
    if (pulled == g_camera_frame) return friction;
    pulled = g_camera_frame;
    friction = 1;
    float& view_yaw = G<float>(ctx.esi + kControllerYaw);
    float& view_pitch = G<float>(ctx.esi + kControllerPitch);
    float yaw = 0, pitch = 0;
    uint32_t who = 0;
    bool found = Nearest(a.cone, yaw, pitch, &who);
    // the target's own move since the last view, less the player's turn: followed in part
    float slide_yaw = 0, slide_pitch = 0;
    if (found && who == last_who && last_frame + 1 == g_camera_frame) {
        float turned_yaw = std::remainder(view_yaw - last_view_yaw, 360.0f);
        float turned_pitch = view_pitch - last_view_pitch;
        if (std::abs(turned_yaw) < kTrackTurn && std::abs(turned_pitch) < kTrackTurn) {
            slide_yaw = std::clamp(yaw - (last_yaw - turned_yaw), -kMaxSlide, kMaxSlide);
            slide_pitch = std::clamp(pitch - (last_pitch - turned_pitch), -kMaxSlide, kMaxSlide);
        }
    }
    last_who = found ? who : 0;
    last_frame = g_camera_frame;
    last_yaw = yaw;
    last_pitch = pitch;
    if (found) {
        float off = std::sqrt(yaw * yaw + pitch * pitch) / a.cone;
        float weight = 1 - off * off;
        view_yaw += yaw * a.pull * weight + slide_yaw * a.track * weight;
        view_pitch += (pitch * a.pull + slide_pitch * a.track) * weight * 0.5f;
        if (off < kOnTarget) friction = a.friction;
    }
    last_view_yaw = view_yaw;
    last_view_pitch = view_pitch;
    return friction;
}

// game thread: another side than the player's (cheats.cpp, before a bullet: a kill may hand its side back)
bool IsEnemy(uint32_t who) { return Enemy(who); }

// game thread, after a soldier's bullet handler (cheats.cpp): its victim, attacker, health and side before the bullet
void EnemyHit(uint32_t victim, uint32_t attacker, float health_before, bool enemy) {
    uint32_t world = R32(kWorld);
    if (!Opt().enemy_bars || !world || !victim || attacker != world + kWorldPlayer) return;
    if (!enemy || !(health_before > 0) || !std::isfinite(health_before)) return;
    if (world != g_fought_world) {
        g_fought.clear();  // another level: its characters are others at the same places
        g_fought_world = world;
    }
    if (g_fought.size() >= kMaxEnemies && !g_fought.count(victim)) return;
    Fought& f = g_fought[victim];
    f.full = std::max(f.full, health_before);
    f.hit = Clock::now();
}

// game thread, a frame (hooks.cpp MenuTick, its context for the game's ray test): the health bars placed
void EspTick(X86Context& ctx) {
    g_bars.clear();
    uint32_t world = R32(kWorld);
    uint32_t when = Opt().enemy_bars;
    if (!when || !world) {
        g_fought.clear();
        return;
    }
    if (world != g_fought_world) {
        g_fought.clear();
        g_fought_world = world;
    }
    auto now = Clock::now();
    if (when == kBarsAlways) {
        // every live enemy about counts as hit now: its bar stays while the game updates it
        EachEnemy([&](uint32_t who) {
            float health = G<float>(who + kCharHealth);
            if (!(health > 0) || !std::isfinite(health)) return;
            if (g_fought.size() >= kMaxEnemies && !g_fought.count(who)) return;
            Fought& f = g_fought[who];
            if (f.dead) return;
            f.full = std::max(f.full, health);
            f.hit = now;
        });
    }
    uint32_t me = world + kWorldPlayer;
    const float* eye = &G<float>(me + kPlayerEye);
    for (auto it = g_fought.begin(); it != g_fought.end();) {
        uint32_t who = it->first;
        Fought& f = it->second;
        float health = G<float>(who + kCharHealth);
        if (!f.dead && !Alive(who)) {
            f.dead = true;
            f.died = now;
        }
        if (f.dead) health = 0;
        bool gone = f.dead ? now - f.died > kFade : now - f.hit > kShown;
        if (gone || !(f.full > 0) || (!f.dead && !Enemy(who))) {
            it = g_fought.erase(it);
            continue;
        }
        ++it;
        const float* feet = &G<float>(who + kCharPosition);
        // ALWAYS shows only what the player can see: its chest or its head clear of the level
        if (when == kBarsAlways && !f.dead) {
            float chest[3] = {feet[0], feet[1] + kChest, feet[2]}, top[3] = {feet[0], feet[1] + kHead, feet[2]};
            if (!Clear(ctx, world, eye, chest) && !Clear(ctx, world, eye, top)) continue;
        }
        Bar bar{{feet[0], feet[1] + kOverHead, feet[2]}, 0, 0};
        float dx = bar.head[0] - eye[0], dy = bar.head[1] - eye[1], dz = bar.head[2] - eye[2];
        float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        auto left = f.dead ? kFade - (now - f.died) : kShown - (now - f.hit);
        float fade = left < kFade ? std::chrono::duration<float>(left) / std::chrono::duration<float>(kFade) : 1.0f;
        bar.alpha = fade * std::clamp(1.0f - (distance - kBarNear) / kBarFar, 0.0f, 1.0f);
        bar.share = std::clamp(health / f.full, 0.0f, 1.0f);
        if (bar.alpha > 0) g_bars.push_back(bar);
    }
}

// fps_counter.cpp: whether DrawEsp has anything to draw this frame
bool EspShown() { return Opt().esp || Opt().esp_box || !g_bars.empty(); }

// D3DVIEWPORT8: x, y, width, height. Called between the 2D layer's begin and end
void DrawEsp(X86Context& ctx, float) {
    if (!g_camera || !R32(kWorld)) return;
    const Options& o = Opt();
    bool lines = o.esp, boxes = o.esp_box;
    if (!lines && !boxes && g_bars.empty()) return;
    uint32_t viewport = SYM(D3D_Device) + XDK_CDevice_Viewport;
    float vx = float(R32(viewport)), vy = float(R32(viewport + 4));
    float vw = float(R32(viewport + 8)), vh = float(R32(viewport + 12));
    if (!(vw > 0) || !(vh > 0)) return;
    static const uint32_t points = mem::AllocSystem(kMaxVertices * sizeof(Vertex), 16);
    static const uint32_t colours = mem::AllocSystem(kMaxVertices * sizeof(Rgba), 16);
    static const uint32_t offset = mem::AllocSystem(8, 16);
    Batch batch{static_cast<Vertex*>(HostPtr(points)), static_cast<Rgba*>(HostPtr(colours))};
    // screen position in viewport pixels; false behind the camera
    auto project = [&](const float p[3], float out[2]) {
        float clip[4];
        if (!Clip(p, clip)) return false;
        out[0] = vx + (clip[0] / clip[3] + 1) * 0.5f * vw;
        out[1] = vy + (1 - clip[1] / clip[3]) * 0.5f * vh;
        return std::isfinite(out[0]) && std::isfinite(out[1]);
    };
    float width = std::max(1.0f, vh * kLineWidths[std::min(o.esp_size, 2u)]);
    // the list kept to the living ones: the game no longer updates the rest
    auto now = Clock::now();
    size_t kept = 0;
    for (size_t i = 0; i < g_count; i++)
        if (now - g_seen[i].at <= kSeen && !R32(g_seen[i].who + kCharDying)) g_seen[kept++] = g_seen[i];
    g_count = kept;
    if (lines || boxes) {
        EachEnemy([&](uint32_t who) {
            const float* at = &G<float>(who + kCharPosition);
            float feet[3] = {at[0], at[1], at[2]};
            float head[3] = {at[0], at[1] + kHeight, at[2]};
            float f[2], h[2];
            if (!project(head, h)) return;
            if (lines) batch.Segment(vx + vw * 0.5f, vy, h[0], h[1], width, kEspColour);
            if (!boxes || !project(feet, f)) return;
            float half = (f[1] - h[1]) * kBoxWidth * 0.5f;
            if (!(half > 0)) return;
            float x = (h[0] + f[0]) * 0.5f, left = x - half, right = x + half;
            batch.Segment(left, h[1], right, h[1], width, kEspColour);
            batch.Segment(left, f[1], right, f[1], width, kEspColour);
            batch.Segment(left, h[1], left, f[1], width, kEspColour);
            batch.Segment(right, h[1], right, f[1], width, kEspColour);
        });
    }
    float bar_w = std::round(std::max(24.0f, vh * kBarWidth)), bar_h = std::round(std::max(3.0f, vh * kBarHeight));
    for (const Bar& bar : g_bars) {
        float at[2];
        if (!project(bar.head, at)) continue;
        float x0 = std::floor(at[0] - bar_w / 2), y0 = std::floor(at[1] - bar_h), x1 = x0 + bar_w, y1 = y0 + bar_h;
        float a = std::clamp(bar.alpha, 0.0f, 1.0f);
        batch.Rect(x0 - 1, y0 - 1, x1 + 1, y1 + 1, {0, 0, 0, a * 0.75f});
        batch.Rect(x0, y0, x1, y1, {25 / 255.0f, 25 / 255.0f, 25 / 255.0f, a * 0.6f});
        if (bar.share > 0)
            batch.Rect(x0, y0, x0 + std::max(1.0f, std::round(bar_w * bar.share)), y1, BarColour(bar.share, a));
    }
    if (!batch.n) return;
    W32(offset, 0);
    W32(offset + 4, 0);
    uint32_t eax = ctx.eax, ecx = ctx.ecx;
    ctx.eax = uint32_t(batch.n / 3);
    ctx.ecx = points;
    CallGuest(ctx, kTriangles, {offset, colours});
    ctx.eax = eax;
    ctx.ecx = ecx;
}

}  // namespace game

// The characters' update, a frame (ecx the character, its class's own; the player's is 0x1E5FA0): the enemies
// that ran it are the ones the aids see
X86_EXTERN_FUNC(__imp__sub_001DFD90);
X86_FUNC(sub_001DFD90) {
    uint32_t who = ctx.ecx;
    __imp__sub_001DFD90(ctx, base);
    if (who && Enemy(who) && !R32(who + kCharDying)) Remember(who);
}
