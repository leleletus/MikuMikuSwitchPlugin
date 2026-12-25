#include "PvLyric.hpp"
#include "lib.hpp"
#include <cstring>

// A song's lyric line longer than 75 bytes, shown whole. Found and first done by lsmsmx (MikuMikuSwitchPlugin v13, PvLyric.cpp).
//
// pv_game::set_lyric (0x174710) copies the line into an inline char[76] with a bounded copy (0x58930: dst, src, cap; the cap 0x4C
// is only its own), which cuts it at 75 bytes, even in the middle of a character. pv_game_play_data::disp (0x175DC0) hands that
// buffer to the text renderer, in x1 at 0x175EBC.
//
// Here the whole line is kept aside only when it was cut, and drawn only while the buffer still holds its first 75 bytes: every
// other line, and an emptied one, is drawn as the game does.
//
// The game draws it at a fixed size (18 of 1920 for each Latin letter, from 172 on), so that some 97 letters reach the end of the
// screen, and Eden Project has lines of 136. The text renderer (0x1BF8C0) leaves TextArgs::max_width, over which the game squeezes
// a text by itself, without a limit: a whole line gets here the room there is. One with a line break in it is put in one row, as the
// game draws the second one over the gauge.
namespace PvLyric {
    constexpr u64 GAME_CAP = 0x4C;
    static char s_whole[0x400];
    static char s_cut[GAME_CAP];       // what the game keeps of it

    static void OneRow(char *text) {   // (the break: the character, or \ and n as in the song list)
        char *out = text;
        for (const char *in = text; *in; in++) {
            const bool two = in[0] == '\\' && in[1] == 'n';
            if (two) in++;
            *out++ = two || *in == '\n' ? ' ' : *in;
        }
        *out = 0;
    }

    HOOK_DEFINE_TRAMPOLINE(BoundedCopyHook) {      // (dst, src, cap) -> the length of src
        static u64 Callback(char *dst, const char *src, u64 cap) {
            const u64 length = Orig(dst, src, cap);
            if (cap == GAME_CAP) {
                s_whole[0] = 0;
                if (length >= GAME_CAP) {
                    std::memcpy(s_cut, dst, GAME_CAP);
                    Orig(s_whole, src, sizeof(s_whole));
                    OneRow(s_whole);
                }
            }
            return length;
        }
    };

    HOOK_DEFINE_INLINE(LyricDrawHook) {
        static void Callback(exl::hook::InlineCtx* ctx) {
            const char *shown = reinterpret_cast<const char *>(ctx->X[1]);
            if (shown && s_whole[0] && !std::strncmp(shown, s_cut, GAME_CAP))
                ctx->X[1] = reinterpret_cast<u64>(s_whole);
        }
    };

    HOOK_DEFINE_INLINE(LyricFitHook) {             // in 0x1BF8C0: x0 the TextArgs, x19 the text, w20 bit 0 centred, w23 its x (a float)
        static void Callback(exl::hook::InlineCtx* ctx) {
            if (ctx->X[19] != reinterpret_cast<u64>(s_whole)) return;
            constexpr float SCREEN = 1920.0f, MARGIN = 60.0f;
            const u32 bits = static_cast<u32>(ctx->X[23]); float x; std::memcpy(&x, &bits, sizeof(x));
            const float right = SCREEN - MARGIN - x, left = x - MARGIN;
            const float room = (ctx->X[20] & 1) ? 2.0f * (left < right ? left : right) : right;
            if (room > 0.0f) std::memcpy(reinterpret_cast<void *>(ctx->X[0]), &room, sizeof(room));   // TextArgs::max_width
        }
    };

    void init() {
        BoundedCopyHook::InstallAtOffset(0x00058930);
        LyricDrawHook::InstallAtOffset(0x00175ebc);
        LyricFitHook::InstallAtOffset(0x001bf938);
    }
}
