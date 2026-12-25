// miku_mod (our own mod: 120 fps, the Future Tone look on L3, the game's own text for what is on, the SEGA logo without the white),
// as a part of this plugin: a game takes one subsdk9 only. The bot is this plugin's (AutoPlay), on ZR.
// Everything is drawn with the game's text functions: ImGui needs the NVN driver's, which nx2-flow doesn't let a mod hook.
#include "MikuMod.hpp"
#include "lib.hpp"
#include "nn.hpp"
#include "AutoPlay.hpp"
#include "Config.hpp"
#include "Mode2DNoMV.hpp"
#include "logger.hpp"
#include "ModLoader.hpp"
#include "nc/diva_nc.hpp"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace MikuMod {
using s32 = int32_t; using s64 = int64_t; using u32 = uint32_t; using u64 = uint64_t; using u8 = uint8_t;

namespace offsets {
    constexpr uintptr_t MovieOpen = 0x43a1c0, MovieDraw = 0x439c10, TextDraw = 0x219be0, FrameTiming = 0x2019d0;
    constexpr uintptr_t FrameRateGlobal = 0xcdf848;   // GOT slot: the engine's frame state G (G+0x4 frames shown, G+0x16c frames a second)
    constexpr uintptr_t SysFrameRateDelta = 0x3b2430, DivaPvFrameRateDelta = 0x3b2490;
}

extern "C" u64 NnOsGetSystemTick() asm("_ZN2nn2os13GetSystemTickEv");
extern "C" s64 NnOsGetSystemTickFrequency() asm("_ZN2nn2os22GetSystemTickFrequencyEv");
static inline u64 Now() { return NnOsGetSystemTick(); }
static u64 TicksPerSecond() {
    static u64 f;
    if (!f) { const s64 q = NnOsGetSystemTickFrequency(); f = q > 1000000 ? (u64)q : 19200000; }
    return f;
}
#define TICKS_PER_SECOND TicksPerSecond()
static void Log(const char *fmt, ...) {
    char line[200]; va_list va;
    va_start(va, fmt); int n = vsnprintf(line, sizeof line, fmt, va); va_end(va);
    if (n > 0) svcOutputDebugString(line, n < (int)sizeof line ? n : (int)sizeof line - 1);
}

#ifdef MMSP_TEST_SONGS
#include "TestSongs.inc"
#endif
// --- Future Tone / Mega Mix (L3 in the song list), kept on the SD ---
static bool s_ft = false, s_ft_saved = false, s_loaded = false;
static uintptr_t g_pv_game;   // (the song being played, from main+0x1816e0)
static constexpr const char *CFG = "ExlSD:/MikuMikuSwitchPlugin/miku_mod.cfg";
static u32 s_adp_orig;
static u8 s_sss_orig, s_npr_orig;
static void ApplyLook() {
    uintptr_t q = *reinterpret_cast<uintptr_t *>(exl::util::modules::GetTargetOffset(0xcdf890));
    if (!q) return;
    u32 *const adp = reinterpret_cast<u32 *>(q + 0x65708f90);
    u8 *const sss = reinterpret_cast<u8 *>(q + 0x65708f95);
    u8 *const npr = reinterpret_cast<u8 *>(exl::util::modules::GetTargetOffset(0xbe38edf1));
    if (s_ft) {
        if (!s_ft_saved) s_ft_saved = true, s_adp_orig = *adp, s_sss_orig = *sss, s_npr_orig = *npr;
        *adp = 0, *sss |= 0x80, *npr = 1;
    } else if (s_ft_saved) {
        s_ft_saved = false;
        *adp = s_adp_orig, *sss = (u8)((*sss & 0x7f) | (s_sss_orig & 0x80)), *npr = s_npr_orig;
    }
}

bool FutureTone() { return s_ft; }
// Some songs ask for a cartoon drawing, scene by scene (npr_type in their pv_field) or in their chart (TOON): it all ends in
// main+0x4f44e0, which keeps the type for the renderer. Two-Sided Lovers, Deep Sea City Underground, Interviewer, Oha-Yo-del!!, Nyanyanya...
// and Negaposi*Continues have it in Future Tone as well, and need it (without it the characters of some are plain white). Catch the Wave
// has it from beginning to end only because it is a Mega Mix song: there it is left out with the Future Tone look.
static bool MegaMixOnly() { return game::GetGlobalPvID() == 268; }
static u32 s_asked_type;
HOOK_DEFINE_TRAMPOLINE(DrawingType) {   // (from its first instruction: it's so short that a far jump put any later would reach the next function)
    static void Callback(u32 type) {
        s_asked_type = MegaMixOnly() ? type : 0;
        Orig(s_ft && s_asked_type ? 0 : type);
    }
};
// The light of its scenes is made for that drawing: Future Tone's would leave skin and white clothes without detail. While they last,
// the characters' light is lowered (each time the song gives a new one) and the tone mapping is the one of all the other songs.
static void LightWithoutCartoon() {
    struct Light { float ambient[3], more, diffuse[3]; };   // (in the light set 0, from its 4th byte)
    static Light given, ours; static int given_tone; static bool on = false;
    const bool want = s_ft && s_asked_type != 0;
    if (!want && !on) return;
    const uintptr_t main = exl::util::modules::GetTargetOffset(0);
    const uintptr_t set = reinterpret_cast<uintptr_t (*)(int)>(main + 0x4082b0)(0), render = reinterpret_cast<uintptr_t (*)()>(main + 0x49bbd0)();
    if (!set || !render) return;
    Light *const now = reinterpret_cast<Light *>(set + 4);
    int *const tone = reinterpret_cast<int *>(render + 6608);
    const auto SetTone = [&](int v) { reinterpret_cast<void (*)(uintptr_t, int)>(main + 0x4a0140)(render, v); };
    const bool same = on && !std::memcmp(now, &ours, sizeof ours);   // (nobody has changed it since)
    if (want) {
        if (!same) {
            given = ours = *now;
            for (int i = 0; i < 3; i++) ours.diffuse[i] *= 0.45f, ours.ambient[i] += 0.18f;
            *now = ours;
        }
        if (!on) given_tone = *tone;
        if (*tone != 0) given_tone = *tone, SetTone(0);
    } else {
        if (same) *now = given;
        if (*tone == 0 && given_tone != 0) SetTone(given_tone);
    }
    on = want;
}

// Future Tone draws more, and without the lower 3D size many songs ask for in Mega Mix (their .adp files). For a Switch 1:
// config.toml's res_scaler (below 1) is the 3D size of a song with this look; menus and Mega Mix stay as the game does them.
static bool s_in_song = false;
static void SongPictureSize() {
    static bool low = false;
    const bool want = s_ft && s_in_song && !Config::disableAdp && Config::resScaler > 0.3f && Config::resScaler < 0.999f;
    const bool full = Config::fullResolution && !want;   // (whatever the song asked for: each frame, after it)
    if (!want && !low && !full) return;
    const uintptr_t q = *reinterpret_cast<uintptr_t *>(exl::util::modules::GetTargetOffset(0xcdf890));
    if (!q) return;
    for (int i = 0; i < 4; i++) reinterpret_cast<float *>(q + 0x6570907c)[i] = want ? Config::resScaler : 1.0f;   // (handheld, docked, and their most)
    if (want != low) Log("[miku_mod] 3D size of this song: %.2f", (double)(want ? Config::resScaler : 1.0f));
    low = want;
}

static void LoadLook() {
    nn::fs::FileHandle h;
    if (R_FAILED(nn::fs::OpenFile(&h, CFG, nn::fs::OpenMode_Read))) { Log("[miku_mod] look: none saved, Mega Mix"); return; }
    char t[8] = {}; s64 size = 0;
    nn::fs::GetFileSize(&size, h);
    if (size >= 4) nn::fs::ReadFile(h, 0, t, 4);
    nn::fs::CloseFile(h);
    s_ft = std::strncmp(t, "ft=1", 4) == 0;
    Log("[miku_mod] look saved: %s", s_ft ? "Future Tone" : "Mega Mix");
}
static void SaveLook() {
    nn::fs::CreateFile(CFG, 5);   // (fails if there is one: written over below)
    nn::fs::FileHandle h;
    if (R_FAILED(nn::fs::OpenFile(&h, CFG, nn::fs::OpenMode_Write))) { Log("[miku_mod] the look couldn't be saved"); return; }
    nn::fs::WriteFile(h, 0, s_ft ? "ft=1\n" : "ft=0\n", 5, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush));
    nn::fs::CloseFile(h);
}
// The pictures of the modules in the list's corner and the customization menu are other files with each look (DatabaseLoader.cpp): the
// ones in memory when it changes are read again. The game counts who uses each set: it is let go, and asked for, as many times.
static u32 s_reading[16]; static u32 s_readings = 0; static bool s_read_ft;
static void ReadPicturesAgain() {
    s_read_ft = s_ft;
    const uintptr_t main = exl::util::modules::GetTargetOffset(0);
    const uintptr_t db = *reinterpret_cast<uintptr_t *>(main + 0xcdf360), sets = *reinterpret_cast<uintptr_t *>(main + 0xcdf390);
    if (!db || !sets) return;
    const uintptr_t end = *reinterpret_cast<uintptr_t *>(db + 32);
    for (uintptr_t e = *reinterpret_cast<uintptr_t *>(db + 24); e < end && s_readings < 16; e += 56) {
        const char *const name = *reinterpret_cast<const char **>(e + 32);   // (a pair: the id, and its data from 8)
        if (!name || (std::strncmp(name, "spr_sel_md", 10) && std::strncmp(name, "spr_cmnitm_thmb", 15))) continue;
        const u32 id = *reinterpret_cast<u32 *>(e), index = *reinterpret_cast<u32 *>(e + 48);
        if (!reinterpret_cast<bool (*)(u32)>(main + 0x612150)(id)) continue;   // (not in memory)
        uintptr_t node = *reinterpret_cast<uintptr_t *>(sets + 8);   // (a std::map: the children, the key at 0x20, its set from 0x28)
        while (node && *reinterpret_cast<u32 *>(node + 32) != index) node = reinterpret_cast<uintptr_t *>(node)[*reinterpret_cast<u32 *>(node + 32) < index];
        const int users = node ? *reinterpret_cast<int *>(node + 80) : 0;
        if (users < 1 || users > 64) continue;
        u64 out[4] = {};
        for (int i = 0; i < users; i++) reinterpret_cast<void (*)(u32)>(main + 0x612180)(id);
        for (int i = 0; i < users; i++) reinterpret_cast<void (*)(u32, void *)>(main + 0x611fa0)(id, out);
        s_reading[s_readings++] = id;
    }
}
static void FollowPictures() {   // (each frame of the list: asking is what makes the reading go on)
    for (u32 i = 0; i < s_readings;)
        if (reinterpret_cast<bool (*)(u32)>(exl::util::modules::GetTargetOffset(0x6120a0))(s_reading[i])) i++;
        else if (s_reading[i] = s_reading[--s_readings]; !s_readings && s_read_ft != s_ft) { ReadPicturesAgain(); return; }   // (L3 again meanwhile)
}

void ToggleLook() {
    s_ft = !s_ft;
    SaveLook(); ApplyLook(); if (!s_readings) ReadPicturesAgain();
    if (s_ft) sound::PlayEnterSE(); else sound::PlayCancelSE();
    Log("[miku_mod] look: %s (L3)", s_ft ? "Future Tone" : "Mega Mix");
}

// --- no records with the bot: until the song list is back, the game writes to a copy of the song's score ---
static s32 s_bot_song;   // (only the song being played: the game also asks for the 492 songs' scores one after another, and those must be the real ones)
static struct { s32 id; alignas(8) u8 data[0x11F4]; } s_copy;
// (the player's points are one number in the save, not a part of the song's score: the result screen adds the song's, or takes the
// cost of a help item. They are put back as they were, before the game saves and once the list is back. The Player Rank needs
// nothing: the game counts it from all the songs' scores)
static struct { bool kept; u32 now, spent, more; } s_points;
static u32 *Points(int k) {   // (what there is to spend, what was spent, and what didn't fit in the first)
    if (k == 2) return *reinterpret_cast<u32 **>(exl::util::modules::GetTargetOffset(0xcdf0f8));
    return reinterpret_cast<u32 *>(exl::util::modules::GetTargetOffset(0x4d0f18cc) + 0x151e0c) + k;
}
void BotPlayed() {
    const s32 id = game::GetGlobalPvID();
    if (id <= 0) return;
    s_bot_song = id;
    if (!s_points.kept && Points(2)) s_points = {true, *Points(0), *Points(1), *Points(2)};
}
void KeepPoints() {
    if (!s_points.kept) return;
    if (*Points(0) != s_points.now || *Points(1) != s_points.spent || *Points(2) != s_points.more)
        Log("[miku_mod] bot: points %u back to %u", *Points(0) + *Points(2), s_points.now + s_points.more);
    *Points(0) = s_points.now, *Points(1) = s_points.spent, *Points(2) = s_points.more;
}
void *ScoreFor(int id, void *real) {
    if (!real || id <= 0 || id != s_bot_song) return real;
    if (s_copy.id != id) {
        std::memcpy(s_copy.data, real, sizeof s_copy.data), s_copy.id = id;
        Log("[miku_mod] bot: song %d writes to a copy of its score", id);
    }
    return s_copy.data;
}

// --- the song list ---
static u64 s_list_tick;
#ifdef MMSP_TEST_SONGS
void TestList(int state, int id, int count, int d, int e) { Test::On(state, id, count, d, e); }
#endif
void SongListFrame() {
    s_list_tick = Now(); s_in_song = false;
#ifdef MMSP_TEST_SONGS
    Test::List();
#endif
    KeepPoints(); s_points.kept = false;
    if (s_bot_song) { s_bot_song = s_copy.id = 0; Log("[miku_mod] bot: back in the list, no record kept"); }
    if (!s_loaded) { s_loaded = true; LoadLook(); if (s_ft) ApplyLook(); }
    FollowPictures();
}

// --- 120 fps ---
static float g_step = 1.0f;
   // (v16: cuántas veces juzga las notas (GetHitState) y lee el mando (KeyDown), para el registro)
static float g_sys_seen, g_pv_seen;   // (lo que devuelven Sys/DivaPvFrameRate, para el registro)   // (60 / los fps reales: 1,0 a 60; 0,5 a 120; lo dan también los controles de pausa de abajo)
static void FollowScreenRate() {
    // (v16, 2026-12-23: el motor lleva su reloj sumando 1 / G+0x16c en cada fotograma (main+0x172158: tiempo += velocidad / fps)
    // y pasa de tiempo a fotogramas con tiempo * G+0x16c (main+0x17b7b4); los personajes, con pv_game+0x2bf98/+0x2bf9c. Así que
    // G+0x16c tiene que ser, en cada fotograma, 1 / lo que tardó ESE fotograma, no una media: la v10/v11 daba fps suavizados y
    // nunca por debajo de 60, y con caídas (portátil a 1080p: 60-90) el vídeo se adelantaba o se quedaba atrás hasta el
    // siguiente corte. Aquí: lo que tardó el fotograma en pasos de la pantalla de 120 Hz (1/120 s; una de 60 Hz da pasos de 2),
    // con lo que sobra arrastrado al siguiente, para que la suma sea exactamente el tiempo real. A 60 fijos: 60, como sin mod)
    static u64 last_tick, said_tick;
    static float carry, smoothed, avg_dt;
    static u32 late, frames;   // (en los 5 s del registro: fotogramas, y los que tardaron más de 1,5 veces lo normal)
    static int said;
    ApplyLook(); LightWithoutCartoon(); SongPictureSize();
    uintptr_t g = *reinterpret_cast<uintptr_t *>(exl::util::modules::GetTargetOffset(offsets::FrameRateGlobal));
    if (!g) return;
    const u64 now = Now();
    if (last_tick) {
        float dt = (float)(now - last_tick) / (float)TICKS_PER_SECOND;
        if (dt > 1.0f / 15.0f) dt = 1.0f / 15.0f, carry = 0.0f;   // (una carga o un parón: como mucho 4 fotogramas de 60 de golpe)
        // (con una pantalla de ritmo fijo (60 o 120 Hz) las imágenes salen en sus pasos de 1/120 s y la medida solo tiembla un poco
        // alrededor: se usa el paso, y lo que tiembla se arrastra. Con ritmo variable (VRR, la pantalla de la consola en
        // portátil) salen cuando están: lejos de un paso, se usa el tiempo tal cual)
        const float owed = dt * 120.0f + carry;
        float n = (float)(int)(owed + 0.5f);
        if (n < 1.0f) n = 1.0f;
        const float d = owed - n;
        if (d > -0.2f && d < 0.2f) carry = d; else n = owed > 0.25f ? owed : 0.25f, carry = 0.0f;
        if (carry > 2.0f) carry = 2.0f;
        if (carry < -2.0f) carry = -2.0f;
        const float r = 120.0f / n;   // (lo que tardó este fotograma; solo para el registro desde la v18)
        // (v17, 2026-12-23: los personajes. Las órdenes del guion del vídeo (main+0x1857e8..0x18a1bc: cambiar de movimiento, su
        // velocidad, sus fundidos) leen los fps de la partida (+0x2bf98, y 60 / fps en +0x2bf9c) EN EL MOMENTO de la orden y
        // guardan con ellos un paso por fotograma, que el personaje avanza luego en cada fotograma hasta la orden siguiente. Con
        // los fps de un solo fotograma (v16) o casi (v11), una orden dada en uno lento guardaba un paso un 50 % equivocado:
        // medido en la consola, Miku fuera de su sitio con la cámara y las notas bien. Aquí: la media de los fps del último
        // segundo y medio, sin tope (y 60 o 120 exactos si está a menos de un 3 %): paso guardado x fotogramas que salen de verdad
        // = el tiempo real. Con un ritmo estable (60, 120, o el modo auto de nx2-flow) es exacto)
        // (los de más de 50 ms (cargas, parones) no cuentan: tras cargar la canción, sus primeras órdenes ya ven los fps de verdad)
        if (dt < 0.05f) avg_dt = avg_dt > 0.0f ? avg_dt + (dt - avg_dt) * (dt / 1.5f) : dt;
        if (avg_dt <= 0.0f) avg_dt = 1.0f / 60.0f;
        float ra = 1.0f / avg_dt;
        if (ra > 116.4f && ra < 123.6f) ra = 120.0f;
        else if (ra > 58.2f && ra < 61.8f) ra = 60.0f;
#ifdef MMSP_TEST_SONGS
        ra = Test::s_rate;
#endif
        smoothed = ra;   // (para el registro)
        frames++, late += dt > 1.5f / ra;
        // (v18, 2026-12-23: también G+0x16c (el motor entero: SysFrameRate, DivaPvFrameRate, el reloj del vídeo) con el valor
        // estable y no con el de cada fotograma (v16/v17). Medido por el usuario en portátil a 120 estables: algunos movimientos
        // acababan 1-2 s antes y Miku se quedaba quieta hasta la orden siguiente. Lo que lee G+0x16c al darse una orden (o
        // GetDeltaFrame en ese momento) se lo guarda: en un fotograma que tardó el doble (a 120, uno que se pierde) guardaba el
        // doble. Con ritmo estable el valor es 60 o 120 exactos; un fotograma perdido ya no cambia nada)
        g_step = 60.0f / ra;
        *reinterpret_cast<float *>(g + 0x16c) = ra;
        // (solo si los dos campos siguen siendo coherentes (fps entre 10 y 250 y fps * factor = 60): así no se escribe nunca en
        // una partida ya liberada)
        
        if (g_pv_game) {
            float *const fps = reinterpret_cast<float *>(g_pv_game + 0x2bf98), *const fac = reinterpret_cast<float *>(g_pv_game + 0x2bf9c);
            const float prod = *fps * *fac;
            if (*fps > 10.0f && *fps < 250.0f && prod > 59.9f && prod < 60.1f) *fps = ra, *fac = 60.0f / ra;
            else g_pv_game = 0;
        }
        if (!said) Log("[miku_mod] reloj: %lld ticks por segundo (nn::os)", (long long)TICKS_PER_SECOND);
        if (said < 4000 && now - said_tick > TICKS_PER_SECOND * 5) {
            const float secs = said_tick ? (float)(now - said_tick) / (float)TICKS_PER_SECOND : 5.0f;
            Log("[miku_mod] fps %d (%u de %u tardaron >1,5x; este %.0f), paso sys %.3f vid %.3f",
                (int)smoothed, late, frames, (double)r, 
                (double)g_sys_seen, (double)g_pv_seen);
            // (the 3D picture's real size: the screen's times the scale each song's .adp asks for, 0.56 to 0.75 in handheld)
            const u32 *const size = reinterpret_cast<u32 *>(exl::util::modules::GetTargetOffset(0xca896c));
            const float scale = reinterpret_cast<float (*)(void *)>(exl::util::modules::GetTargetOffset(0x20c190))(nullptr);
            Log("[miku_mod] picture %ux%u, 3D at %.3f: %d lines", size[0], size[1], (double)scale, (int)(scale * (float)size[1]));
            said++, said_tick = now, late = frames = 0;
        }
    }
    last_tick = now;
}
HOOK_DEFINE_TRAMPOLINE(PvGameSetup) {
    static void Callback(void *pv, void *a1, u32 a2) { Orig(pv, a1, a2); g_pv_game = reinterpret_cast<uintptr_t>(pv); s_in_song = true;
#ifdef MMSP_TEST_SONGS
        Test::SetUp();
#endif
    }
};
// --- the size of the picture, said to the driver's window ---
// The game never sets its window's crop: its picture is all of the texture. nx2-flow, which can't know, takes a Switch game in
// handheld for one that shows 1280x720 of it; at 1080p its menu and its panel were then drawn in two thirds of the screen, and said
// 1280x720. The game's own nvnWindowSetCrop, once for each window, with the whole picture: nothing changes on the screen.
#ifdef EXL_STATIC_HOOKS
static u64 (*s_present)(u64, u64, u64);
static u64 PresentWhole(u64 queue, u64 window, u64 index) {
    static u64 told; static u32 w, h;
    const u32 *const size = reinterpret_cast<u32 *>(exl::util::modules::GetTargetOffset(0xca896c));
    if (told != window || w != size[0] || h != size[1]) {
        told = window, w = size[0], h = size[1];
        const auto crop = **reinterpret_cast<void (***)(u64, int, int, int, int)>(exl::util::modules::GetTargetOffset(0xce40b0));
        if (crop && w >= 640 && w <= 1920 && h >= 360 && h <= 1080) { crop(window, 0, 0, (int)w, (int)h); Log("[miku_mod] the window shows all of its %ux%u", w, h); }
    }
    return s_present(queue, window, index);
}
static void WatchPresent() {   // (the game's pointer to nvnQueuePresentTexture, once it has it; the game may ask for its functions again)
    u64 *const at = *reinterpret_cast<u64 **>(exl::util::modules::GetTargetOffset(0xce4008));
    if (!at || !*at || *at == (u64)PresentWhole) return;
    s_present = reinterpret_cast<u64 (*)(u64, u64, u64)>(*at), *at = (u64)PresentWhole;
}
#else
static void WatchPresent() {}
#endif
HOOK_DEFINE_TRAMPOLINE(FrameTiming) { static void Callback() {
    Orig(); FollowScreenRate(); WatchPresent();
#ifdef MMSP_TEST_SONGS
    Test::Frame();
#endif
} };
HOOK_DEFINE_TRAMPOLINE(SysFrameRateDelta) { static float Callback(void *self) { return g_sys_seen = Orig(self); } };
HOOK_DEFINE_TRAMPOLINE(DivaPvFrameRateDelta) { static float Callback(void *self) { return g_pv_seen = Orig(self); } };
HOOK_DEFINE_TRAMPOLINE(HudPauseDelta) { static float Callback(void *) { return g_step; } };
HOOK_DEFINE_TRAMPOLINE(PauseDelta) { static float Callback(void *) { return g_step; } };
HOOK_DEFINE_TRAMPOLINE(PauseMenuSwitchDelta) { static float Callback(void *) { return g_step; } };
HOOK_DEFINE_TRAMPOLINE(PauseAuthSwitchDelta) { static float Callback(void *) { return g_step; } };


// --- texts: in the list's top bar, and [BOT PLAY] / [FT] before the title during the song ---
static constexpr uintptr_t TITLE_FROM = 0x1bfb38;   // (the in-game HUD's title: called from main+0x1bfb34)
#ifdef EXL_STATIC_HOOKS
constexpr float LABEL_X = 1130.0f, LABEL_Y = 30.0f, LABEL_GAP = 40.0f;
#else
constexpr float LABEL_X = 1130.0f, LABEL_Y = 150.0f, LABEL_GAP = 40.0f;   // (Atmosphère: under this plugin's own song search and AUTOPLAY boxes)
#endif
HOOK_DEFINE_TRAMPOLINE(TextDraw) {
    static void Callback(void *ctx, u32 a1, const char *text, u64 len) {
        const uintptr_t from = (uintptr_t)__builtin_return_address(0) - exl::util::modules::GetTargetOffset(0), c = (uintptr_t)ctx;
        static u32 drawn = ~0u;
        const uintptr_t g = *reinterpret_cast<uintptr_t *>(exl::util::modules::GetTargetOffset(offsets::FrameRateGlobal));
        const u32 frame = g ? *reinterpret_cast<const u32 *>(g + 0x4) : 0;
        // (only from a song name's settings: priority 14, black; other texts have other fonts and anchors)
        if (text && g && frame != drawn && *reinterpret_cast<const s32 *>(c + 0x28) == 14 &&
            *reinterpret_cast<const u32 *>(c + 0x04) == 0xFF000000u && Now() - s_list_tick < TICKS_PER_SECOND / 10) {
            drawn = frame;
            auto line = [&](const char *t, float x, float y, u32 rgba) {
                alignas(16) u8 copy[0x80];
                std::memcpy(copy, ctx, sizeof copy);
                float *pos = reinterpret_cast<float *>(copy + 0x30);
                u32 *col = reinterpret_cast<u32 *>(copy + 0x04);   // (+0x04 the text, +0x08 its fill)
                *reinterpret_cast<s32 *>(copy + 0x20) = 30;         // (above the top bar's dark band)
                col[0] = col[1] = 0xFF000000u;
                for (float d : {1.0f, 2.0f, 3.0f}) pos[0] = x + d, pos[1] = y + 2.0f, Orig(copy, a1, t, std::strlen(t));
                col[0] = col[1] = rgba;
                for (float d : {0.0f, 1.0f, 2.0f}) pos[0] = x + d, pos[1] = y, Orig(copy, a1, t, std::strlen(t));
                pos[0] = x + 1.0f, pos[1] = y + 1.0f, Orig(copy, a1, t, std::strlen(t));
            };
            line(s_ft ? "[L3]Future Tone" : "[L3]Mega Mix", LABEL_X, LABEL_Y, 0xFFFFFFFFu);
            char bot[64];
            std::snprintf(bot, sizeof bot, "[ZR]Bot Play: %s%s%s", AutoPlay::g_enabled ? "ON" : "OFF",
                          Mode2DNoMV::g_noMovie ? " (no video)" : "", Mode2DNoMV::g_force2D ? " (2D)" : "");
#ifdef EXL_STATIC_HOOKS
            const bool boxes = false;
#else
            const bool boxes = Config::enableImGUI;   // (they already say if the bot is on)
#endif
            if (!boxes && Config::botPlay) line(bot, LABEL_X, LABEL_Y + LABEL_GAP, 0xFFFFFFFFu);
        }
#ifdef MMSP_TEST_SONGS
        if (from == TITLE_FROM) Test::Title();
#endif
        char title[256];
        if ((AutoPlay::g_enabled || s_ft) && from == TITLE_FROM && text) {
            std::snprintf(title, sizeof title, "%s%s %.*s", AutoPlay::g_enabled ? "[BOT PLAY]" : "", s_ft ? "[FT]" : "", (int)len, text);
            text = title, len = std::strlen(title);
        }
        Orig(ctx, a1, text, len);
    }
};

// --- the SEGA logo without the white before it ---
constexpr float PAGE_FADE = 300.0f;   // (where the notice's fade begins, of its 320 pictures)
constexpr int SEGA_SKIP = 72, SEGA_BLACK = 62;   // (the movie has a second of black before the logo, at 30 pictures a second)
void *s_sega_movie = nullptr;
int s_sega_left = 0, s_sega_skipped = 0;
bool s_eden_page = false;   // (Eden Project's page is up: it stays under those black pictures, see LogoWaits)

bool PathHas(const u8 *str, const char *what) {   // std::string de libc++: larga (bit 0 del primer byte) o corta
    if (!str) return false;
    const char *data; size_t len;
    if (str[0] & 1) data = *reinterpret_cast<const char *const *>(str + 0x10), len = *reinterpret_cast<const size_t *>(str + 8);
    else data = reinterpret_cast<const char *>(str + 1), len = str[0] >> 1;
    const size_t n = std::strlen(what);
    for (size_t i = 0; data && i + n <= len; i++)
        if (std::memcmp(data + i, what, n) == 0) return true;
    return false;
}

HOOK_DEFINE_TRAMPOLINE(MovieOpen) {
    static u64 Callback(void *movie, const u8 *path, s32 a2) {
        if (PathHas(path, "SEGAlogo")) {
            s_sega_movie = movie, s_sega_left = s_eden_page ? SEGA_BLACK : SEGA_SKIP, s_sega_skipped = 0;
            Log("[miku_mod] vídeo del logo de SEGA: sin dibujar sus primeros %d fotogramas", s_sega_left);
        }
        return Orig(movie, path, a2);
    }
};

HOOK_DEFINE_TRAMPOLINE(MovieDraw) {
    static void Callback(void *movie) {
        if (movie && *reinterpret_cast<const u8 *>(reinterpret_cast<uintptr_t>(movie) + 0xb9)) return;
        if (movie && movie == s_sega_movie && s_sega_left > 0) {
            s_sega_left--, s_sega_skipped++;
            if (!s_sega_left) Log("[miku_mod] vídeo del logo de SEGA: %d dibujos saltados, ya se ve", s_sega_skipped);
            return;
        }
        Orig(movie);
    }
};


// --- the start: the notices skipped, and a mod pack's own page in their place ---
// A pack with a start page (Eden Project's: its spr_nswgam_adv.farc has it in the notice's picture) says so in a start_page.txt in
// its folder: "seconds=3.2", "sound=eden_project" (a sound effect, said as the page comes up), "x=850", "y=350" (its picture's
// centre). The start animation is changed in memory, so nobody needs a file of the game: the page takes the notice's place. SEGA's movie
// is opened as the page comes up and kept waiting (opening it stops the picture for close to a second on a console: unseen, with a
// page that doesn't move). The page ends with its fade to white, the white goes down to black, and the second of black the movie
// begins with keeps both apart. A button ends the page at once.
struct AetCurve { u32 keys; const float *value; };
struct AetMarker { float frame; const char *name; };
struct AetLayer {
    const char *name; float start, end, offset, speed; u8 kind[8];
    void *item, *parent; u64 markers; AetMarker *marker; u8 *video; void *audio;
};
static_assert(sizeof(AetLayer) == 0x50);
struct AetComp { u32 layers; AetLayer *layer; };
struct StartPage { bool found; float seconds, x, y; char sound[48]; } s_page;
AetLayer *s_page_layer = nullptr;               // (the page in the animation)
float s_page_sega = 0.0f;
constexpr float PAGE_LONG = 320.0f;             // (its pictures)
constexpr float WHITE_FADE = 12.0f;             // (pictures from the page's last white to black)
AetLayer *s_white = nullptr;                    // (the white under SEGA's logo; first it takes the page's last white down to black)
float s_white_end = 0.0f, s_white_opacity = 1.0f;
enum class PageEnd { Shown, Fades, Black, Over };
PageEnd s_page_end = PageEnd::Shown;
bool s_page_pressed = false;
u64 s_page_from = 0, s_page_before = 0;         // (when it came up, and the last picture's time)
float s_page_at = 0.0f;                         // (which of its pictures is shown)

static void ReadStartPage() {
    for (const std::string &dir : ModLoader::modDirectoryPaths) {
        nn::fs::FileHandle h;
        if (R_FAILED(nn::fs::OpenFile(&h, (dir + "/start_page.txt").c_str(), nn::fs::OpenMode_Read))) continue;
        char t[256] = {}; s64 size = 0;
        nn::fs::GetFileSize(&size, h);
        nn::fs::ReadFile(h, 0, t, size < 255 ? size : 255);
        nn::fs::CloseFile(h);
        s_page = {true, 3.2f, 960.0f, 540.0f, ""};
        for (char *l = t, *n; l && *l; l = n) {
            n = std::strchr(l, '\n'); if (n) *n++ = 0;
            if (char *r = std::strchr(l, '\r')) *r = 0;
            if (!std::strncmp(l, "seconds=", 8)) s_page.seconds = std::strtof(l + 8, nullptr);
            else if (!std::strncmp(l, "x=", 2)) s_page.x = std::strtof(l + 2, nullptr);
            else if (!std::strncmp(l, "y=", 2)) s_page.y = std::strtof(l + 2, nullptr);
            else if (!std::strncmp(l, "sound=", 6)) std::snprintf(s_page.sound, sizeof s_page.sound, "%s", l + 6);
        }
        if (!(s_page.seconds >= 1.0f)) s_page.seconds = 1.0f;
        if (s_page.seconds > 10.0f) s_page.seconds = 10.0f;
        Log("[miku_mod] start: a page from %s, %.1f s", dir.c_str(), (double)s_page.seconds);
        return;
    }
}
// (the start animation's layer of that name, in the sets the game has loaded; null: none, or more than one)
static AetLayer *StartLayer(const char *name) {
    const auto at = [](uintptr_t o) { return exl::util::modules::GetTargetOffset(o); };
    const uintptr_t db = *reinterpret_cast<uintptr_t *>(at(0xcdf520)), mgr = *reinterpret_cast<uintptr_t *>(at(0xcdf700));
    if (!db || !mgr) return nullptr;
    const uintptr_t info = reinterpret_cast<uintptr_t (*)(uintptr_t, u32)>(at(0x1e26c0))(db, 0x52a);
    if (!info) return nullptr;
    const u32 id = *reinterpret_cast<const u32 *>(info + 0x18), set = id >> 16, index = id & 0xffff;
    uintptr_t node = *reinterpret_cast<uintptr_t *>(mgr + 0x70);   // (std::map: the sets loaded)
    while (node && *reinterpret_cast<const u32 *>(node + 0x20) != set)
        node = *reinterpret_cast<uintptr_t *>(node + (*reinterpret_cast<const u32 *>(node + 0x20) < set ? 8 : 0));
    if (!node) return nullptr;
    const uintptr_t v = node + 0x28;
    if (!*reinterpret_cast<const u8 *>(v + 0x28) || index >= *reinterpret_cast<const u32 *>(v + 0x18)) return nullptr;
    const uintptr_t scene = (*reinterpret_cast<uintptr_t **>(v + 0x10))[index];
    const u32 comps = *reinterpret_cast<const u32 *>(scene + 0x28);
    const AetComp *comp = *reinterpret_cast<const AetComp *const *>(scene + 0x30);
    AetLayer *r = nullptr;
    for (u32 c = 0; c < comps; c++)
        for (u32 l = 0; l < comp[c].layers; l++)
            if (comp[c].layer[l].name && !std::strcmp(comp[c].layer[l].name, name)) { if (r) return nullptr; r = &comp[c].layer[l]; }
    return r;
}
static bool PlaceStartPage() {   // (true: the animation now has the page)
    AetLayer *const all = StartLayer("logo_all"), *const page = StartLayer("txt_caution"), *const second = StartLayer("txt_kabin"),
             *const white = StartLayer("white_bg"), *const pic = StartLayer("nswgam_adv_txt_caution.pic");
    if (!all || !page || !second || !white || !pic || !all->marker || !pic->video || !white->video) return false;
    AetMarker *first = nullptr, *sega = nullptr;
    for (u32 m = 0; m < (u32)all->markers; m++)
        if (!std::strcmp(all->marker[m].name, "st_lp")) first = &all->marker[m]; else if (!std::strcmp(all->marker[m].name, "sega")) sega = &all->marker[m];
    // (only the game's own times: another start animation is left as it is)
    if (!first || !sega || page->start != 0.0f || page->end != 320.0f || second->end != 640.0f || white->start != 640.0f) return false;
    AetCurve *const centre = reinterpret_cast<AetCurve *>(pic->video + 8), *const opacity = reinterpret_cast<AetCurve *>(white->video + 8) + 7;
    if (centre[0].keys != 1 || centre[1].keys != 1 || opacity->keys != 1) return false;   // (origin, position, rotation, scale, opacity)
    static float xy[2]; xy[0] = s_page.x, xy[1] = s_page.y;
    page->start = sega->frame, page->end = sega->frame + PAGE_LONG, page->speed = 1.0f;   // (from here on: PageRuns)
    second->start = second->end;                                                 // (not drawn)
    s_white = white, s_white_end = white->end, white->start = white->end;         // (it would cover the page)
    opacity->value = &s_white_opacity;
    centre[0].value = &xy[0], centre[1].value = &xy[1];
    // (the notice after the logos, in the same file of pictures, is as large as the page: the same centre, or it is seen low and to the right)
    if (AetLayer *const rights = StartLayer("nswgam_adv_txt_font_rights.pic"); rights && rights->video) {
        AetCurve *const own = reinterpret_cast<AetCurve *>(rights->video + 8);
        if (own[0].keys == 1 && own[1].keys == 1) own[0].value = &xy[0], own[1].value = &xy[1];
    }
    first->frame = s_page_sega = sega->frame;                                    // (where the game starts when it skips the notices, and where SEGA's part begins)
    s_page_layer = page;
    return true;
}
// Called for each picture of the logos: the page and its end, by the clock and not by the animation's time, which stands still while
// the movie waits. True: the game's task is not to run now, or it would start the movie.
static bool PageRuns(uintptr_t task, float now, bool logo_seen, u64 clock, int ms) {
    const bool opened = *reinterpret_cast<const u8 *>(task + 0x8d), playing = *reinterpret_cast<const u8 *>(task + 0x8e);
    const float past = (float)(clock - s_page_before) / (float)TICKS_PER_SECOND, shown = (float)(clock - s_page_from) / (float)TICKS_PER_SECOND;
    if (past > 0.1f && s_page_end != PageEnd::Over)
        Log("[miku_mod] start: %d ms: %d ms without a picture (movie opened %d, playing %d, drawn %d; page %d)", ms, (int)(past * 1000.0f), opened, playing, s_sega_skipped, (int)s_page_end);
    s_page_before = clock;
    if (s_page_end == PageEnd::Shown) {
        s_page_at = shown < s_page.seconds ? PAGE_FADE * shown / s_page.seconds : PAGE_FADE;   // (held where its fade begins)
        if (s_page_pressed || s_sega_skipped > 0 || shown > s_page.seconds + 4.0f) {
            s_page_end = PageEnd::Fades, s_page_at = PAGE_FADE;
            Log("[miku_mod] start: %d ms: the page fades (button %d, movie opened %d, playing %d, drawn %d)", ms, s_page_pressed, opened, playing, s_sega_skipped);
        }
    } else if (s_page_end == PageEnd::Fades) {
        s_page_at += 60.0f * (past < 1.0f / 30.0f ? past : 1.0f / 30.0f);
        if (s_page_at >= PAGE_LONG + WHITE_FADE) {
            s_page_end = PageEnd::Black;
            Log("[miku_mod] start: %d ms: black (movie opened %d, playing %d, drawn %d)", ms, opened, playing, s_sega_skipped);
        }
    }
    const bool page = s_page_at < PAGE_LONG, white = s_page_end == PageEnd::Fades && s_page_at >= PAGE_LONG - 3.0f;   // (its picture ends before it does)
    s_page_layer->start = page ? now - s_page_at : now + PAGE_LONG, s_page_layer->end = s_page_layer->start + (page ? PAGE_LONG : 0.0f);
    if (logo_seen && s_page_end != PageEnd::Over) {
        s_page_end = PageEnd::Over;
        s_white->start = now + 10.0f, s_white->end = s_white_end, s_white_opacity = 1.0f;   // (under the movie, which covers it)
        Log("[miku_mod] start: %d ms: SEGA's logo is seen", ms);
    } else if (s_page_end != PageEnd::Over) {
        s_white->start = white ? now - 1.0f : s_white_end, s_white->end = white ? now + 10.0f : s_white_end;
        s_white_opacity = page ? 1.0f : 1.0f - (s_page_at - PAGE_LONG) / WHITE_FADE;
    }
    // (after a button the movie starts in the black: starting it may stop the picture too)
    return opened && !playing && (s_page_end == PageEnd::Shown ? shown < s_page.seconds : s_page_end == PageEnd::Fades);
}
// With the pack's page, each press of a button ends one part of the start and no more: the page, then the logos (on to the opening movie),
// then the movie (on to the title). The game goes to the title with the first one, wherever it is (main+0xe5310, which runs this task).
enum class Start { Page, Logos, Movie };
static Start s_part = Start::Page;
static bool s_held = false;   // (the button that ended a part is still down)
static bool StartPressed() {   // (as the game asks: its button, or a touch)
    const auto at = [](uintptr_t o) { return exl::util::modules::GetTargetOffset(o); };
    const uintptr_t pad = reinterpret_cast<uintptr_t (*)(int)>(at(0x1fd450))(0);
    return reinterpret_cast<bool (*)(uintptr_t, int, int)>(at(0x1fc910))(pad, 10, 2) || reinterpret_cast<bool (*)(uintptr_t, int)>(at(0x1fc740))(pad, 0x5f);
}
static bool PartSkipped(uintptr_t task, bool logo_seen) {   // (true: the game's task doesn't run in this frame, nor sees the button)
    const auto at = [](uintptr_t o) { return exl::util::modules::GetTargetOffset(o); };
    const auto set = [&](u32 id, float f) { reinterpret_cast<void (*)(u32, float)>(at(0x21ffa0))(id, f); };
    if (s_part == Start::Page && logo_seen) s_part = Start::Logos;
    if (*reinterpret_cast<const s32 *>(task + 0x88)) s_part = Start::Movie;   // (the opening movie has been asked for)
    const bool down = StartPressed(), pressed = down && !s_held;
    if (!down) s_held = false;
    if (s_part == Start::Movie) return false;   // (from here the button is the game's: to the title)
    if (!pressed) return down;
    const u32 id = *reinterpret_cast<const u32 *>(task + 0x6c);
    s_held = true;
    if (s_part == Start::Page) {
        if (s_page_end != PageEnd::Shown || s_page_pressed) return true;   // (it is ending already: nothing to skip before the logo is seen)
        s_page_pressed = true;
        if (s_page.sound[0]) sound::ReleaseCue(1, s_page.sound, true);   // (each part's voice ends with it; 1: where PlaySoundEffectWrapped plays)
        Log("[miku_mod] start: button, the page ends: SEGA's logo");
        return true;
    }
    // (what the game does when the logos end: their movie stopped, and the animation taken to just before the opening movie)
    if (!*reinterpret_cast<const u8 *>(task + 0x8f)) {
        const auto movie = reinterpret_cast<uintptr_t (*)(int)>(at(0x43a630));
        reinterpret_cast<void (*)(uintptr_t)>(at(0x439bb0))(movie(0));
        reinterpret_cast<void (*)(uintptr_t)>(at(0x21d930))(movie(0));
        *reinterpret_cast<u8 *>(task + 0x8f) = 1;
    }
    *reinterpret_cast<u8 *>(task + 0x91) = 1, *reinterpret_cast<s32 *>(task + 0x84) = 0;
    reinterpret_cast<void (*)(u32)>(at(0x21fb60))(id);
    set(id, reinterpret_cast<float (*)(u32, const char *, const char *)>(at(0x21f7d0))(0x52a, "logo_all", "ed_lp") - 10.0f);
    reinterpret_cast<void (*)(int)>(at(0x6094b0))(0);   // (SEGA's voice, played as music: stopped)
    s_part = Start::Movie;
    Log("[miku_mod] start: button, the logos end: the opening movie");
    return true;
}
HOOK_DEFINE_TRAMPOLINE(LogoState) {   // (true: on to the title)
    static bool Callback(void *state) {
        if (s_eden_page && (s_part != Start::Movie || s_held) && StartPressed()) return false;
        return Orig(state);
    }
};
bool LogoWaits(void *task) {   // (without a page: half a second of black before the logo's movie is opened, so that the game's fade ends)
    static u64 first;
    static s32 before = -1;
    const s32 state = *reinterpret_cast<const s32 *>(reinterpret_cast<uintptr_t>(task) + 0x64);
    const u64 now = Now();
    if (!first) {
        first = now;
        if (Config::skipNotices) {
            *reinterpret_cast<u8 *>(exl::util::modules::GetTargetOffset(0x4d0eb5e8)) = 1;   // (the game's "notices already seen")
            ReadStartPage();
            if (s_page.found) s_eden_page = PlaceStartPage();
        }
        Log("[miku_mod] start: %s", s_eden_page ? "with the pack's page" : Config::skipNotices ? "notices skipped" : "as the game does it");
    }
    // (back here from the title: the animation may have been read again, without the page)
    if (s_eden_page && state == 0 && before > 0) {
        AetLayer *const page = StartLayer("txt_caution");
        if (page != s_page_layer || (page && page->start == 0.0f)) {
            s_eden_page = PlaceStartPage();
            Log("[miku_mod] start: again, the animation was read anew: %s", s_eden_page ? "with the pack's page" : "as the game does it");
        }
    }
    if (s_eden_page && state == 2) {
        static bool voice = false;
        if (before != 2) {   // (the title goes back to the start after a while)
            voice = false, s_sega_skipped = 0, s_part = Start::Page, s_held = StartPressed();
            s_page_end = PageEnd::Shown, s_white->start = s_white->end = s_white_end;
            s_page_pressed = false, s_page_from = s_page_before = now;
            if (s_page.sound[0]) sound::PlaySoundEffectWrapped(s_page.sound, 1.0f);
            // (from SEGA's part, whose movie the game opens then; it would go back to its first picture when the movie starts)
            reinterpret_cast<void (*)(u32, float)>(exl::util::modules::GetTargetOffset(0x21ffa0))(*reinterpret_cast<const u32 *>(reinterpret_cast<uintptr_t>(task) + 0x6c), s_page_sega);
            Log("[miku_mod] start: the page's sound, %d ms after the task's first call", (int)((now - first) * 1000 / TICKS_PER_SECOND));
        }
        // (SEGA's voice: the game starts it half a second before the logo is seen. Its "already playing" flag is held until the
        // movie's first drawn picture; if the logo is skipped with a button, no voice)
        if (!voice) {
            voice = s_sega_skipped > 0 && s_sega_left == 0;
            *(reinterpret_cast<u8 *>(task) + 0x90) = !voice;
            if (voice) Log("[miku_mod] start: SEGA's voice, with its logo");
        }
        const uintptr_t self = reinterpret_cast<uintptr_t>(task);
        const float picture = reinterpret_cast<float (*)(u32)>(exl::util::modules::GetTargetOffset(0x220030))(*reinterpret_cast<const u32 *>(self + 0x6c));
        const bool waits = PageRuns(self, picture, voice, now, (int)((now - first) * 1000 / TICKS_PER_SECOND));
        if (PartSkipped(self, voice) || waits) { before = state; return true; }
    }
    before = state;
    return Config::skipNotices && !s_eden_page && state == 0 && (float)(now - first) / (float)TICKS_PER_SECOND < 0.5f;
}

// --- Mix Mode's list: only songs with notes for it. The game shows every song in both modes, as all of its own have both kinds of notes;
// those of a PC pack only have the usual ones (the PC game has no Mix Mode), and played there with no note at all. ---
static bool HasMixChart(uintptr_t pv) {
    for (auto *v = reinterpret_cast<uintptr_t *>(pv + 152), *end = v + 5 * 3; v != end; v += 3)   // (the charts of each difficulty)
        for (uintptr_t c = v[0]; c != v[1]; c += 0x458) {
            const u8 n = *reinterpret_cast<u8 *>(c + 0x430);   // (std::string: the .csv of pv_db_switch.txt)
            if (n & 1 ? *reinterpret_cast<u64 *>(c + 0x438) : n >> 1) return true;
        }
    return false;
}
HOOK_DEFINE_TRAMPOLINE(SongInTab) {
    static bool Callback(uintptr_t *song, int tab, int a2, int sort, u32 difficulty, u32 edition) {
#ifdef MMSP_TEST_SONGS
        if (song && !Test::Wanted(*reinterpret_cast<const s32 *>(*song), difficulty, edition)) return false;
#endif
        return Orig(song, tab, a2, sort, difficulty, edition)
            && (!song || !(reinterpret_cast<u32 (*)()>(exl::util::modules::GetTargetOffset(0x710d50))() & 1) || HasMixChart(*song));   // (is it Mix Mode?)
    }
};

// --- recorded hair and skirts for Eden's dances: the game plays them (rom/osage_play_data) only in a song whose every
// motion set is CMN or in a fixed list, EDT, EDT2, EDTF1; Eden adds EDTF2 (903), used by all its Edit songs. The PC's
// OldMan.dll writes it over the list's end; here the end goes in the padding behind it, which nothing refers to ---
static void RecordedOsageSets() {
    s32 *list = reinterpret_cast<s32 *>(exl::util::GetMainModuleInfo().m_Total.m_Start + 0xcb9408);
    if (list[0] != 51 || list[1] != 194 || list[2] != 797 || list[3] != -1 || list[4] != 0) { Log("[miku_mod] lista de física grabada distinta: %d %d %d %d %d, no se toca", list[0], list[1], list[2], list[3], list[4]); return; }
    list[4] = -1, list[3] = 903;
    Log("[miku_mod] física grabada también para EDTF2");
}

void Init() {
#ifdef MMSP_TEST_SONGS
    Test::Start();
#endif
    RecordedOsageSets();
    MovieOpen::InstallAtOffset(offsets::MovieOpen);
    MovieDraw::InstallAtOffset(offsets::MovieDraw);
    TextDraw::InstallAtOffset(offsets::TextDraw);
    FrameTiming::InstallAtOffset(offsets::FrameTiming);
    PvGameSetup::InstallAtOffset(0x1816e0);
    DrawingType::InstallAtOffset(0x4f44e0);
    SongInTab::InstallAtOffset(0x5d4740);
    LogoState::InstallAtOffset(0xe5310);
    HudPauseDelta::InstallAtOffset(0x68e1c0);
    PauseDelta::InstallAtOffset(0x5a4710);
    PauseMenuSwitchDelta::InstallAtOffset(0x7172c0);
    PauseAuthSwitchDelta::InstallAtOffset(0x7172e0);
    SysFrameRateDelta::InstallAtOffset(offsets::SysFrameRateDelta);
    DivaPvFrameRateDelta::InstallAtOffset(offsets::DivaPvFrameRateDelta);
    Log("[miku_mod] v19, inside MMSP: texts, L3 look, bot on ZR, 120 fps, SEGA logo");
}
}  // namespace MikuMod
