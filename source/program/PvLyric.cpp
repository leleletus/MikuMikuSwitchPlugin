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
namespace PvLyric {
    constexpr u64 GAME_CAP = 0x4C;
    static char s_whole[0x400];

    HOOK_DEFINE_TRAMPOLINE(BoundedCopyHook) {      // (dst, src, cap) -> the length of src
        static u64 Callback(char *dst, const char *src, u64 cap) {
            const u64 length = Orig(dst, src, cap);
            if (cap == GAME_CAP) {
                if (length >= GAME_CAP) Orig(s_whole, src, sizeof(s_whole));
                else s_whole[0] = 0;
            }
            return length;
        }
    };

    HOOK_DEFINE_INLINE(LyricDrawHook) {
        static void Callback(exl::hook::InlineCtx* ctx) {
            const char *shown = reinterpret_cast<const char *>(ctx->X[1]);
            if (shown && s_whole[0] && std::strlen(shown) == GAME_CAP - 1 && !std::memcmp(shown, s_whole, GAME_CAP - 1))
                ctx->X[1] = reinterpret_cast<u64>(s_whole);
        }
    };

    void init() {
        BoundedCopyHook::InstallAtOffset(0x00058930);
        LyricDrawHook::InstallAtOffset(0x00175ebc);
    }
}
