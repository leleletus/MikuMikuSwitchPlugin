// Testing on a computer only (never in what is given out; build with MMSP_TEST_SONGS=1): test_songs.txt says which songs the list shows
// ("id difficulty extra" a line; "rate=30": each picture counts as 1/30 s, however long it took, so that an emulator without its speed
// limit plays a whole song sooner), and the log says when a song is set up, seen and over, and each C++ exception thrown (nx2-flow has
// to unwind it).
namespace Test {
    static std::string s_list; static float s_rate = 60.0f; static bool s_read = false; static u32 s_drawn; static int s_state;   // (1: set up, 2: its title was drawn)
    static void Read() {
        s_read = true; s_list = "\n";
        nn::fs::FileHandle h;
        if (R_FAILED(nn::fs::OpenFile(&h, "ExlSD:/MikuMikuSwitchPlugin/test_songs.txt", nn::fs::OpenMode_Read))) { Log("[test] no list"); return; }
        s64 size = 0; nn::fs::GetFileSize(&size, h);
        std::string t((size_t)size, 0); nn::fs::ReadFile(h, 0, t.data(), size); nn::fs::CloseFile(h);
        s_list += t;
        if (const char *r = std::strstr(s_list.c_str(), "rate=")) s_rate = std::strtof(r + 5, nullptr);
        Log("[test] list: %d bytes, rate %.0f", (int)size, (double)s_rate);
    }
    static bool Wanted(int id, u32 d, u32 e) {
        if (!s_read) Read();
        static u32 said = 99;
        if (said != d * 2 + e) said = d * 2 + e, Log("[test] shows difficulty %u extra %u", d, e);
        char k[40]; std::snprintf(k, sizeof k, "\n%d %u %u\n", id, d, e);
        return s_list.find(k) != std::string::npos;
    }
    static u32 s_steps;   // (pictures of this song: over the rate, how long it was)
    // (the song's time is a clock's, given to main+0x16f840 in nanoseconds with what the last picture took: here a clock that goes on with
    // the pictures. The song's sound and its movie go on at their own pace)
    HOOK_DEFINE_TRAMPOLINE(SongStep) {
        static int Callback(void *pv, s64 now, float) {
            static s64 clock;
            if (s_state == 2) s_steps++;
            s32 *const life = reinterpret_cast<s32 *>(reinterpret_cast<uintptr_t>(pv) + 0x2cffc);   // (kept full: the song goes on to its end, whatever the bot misses at that speed)
            if (s_state == 2 && *life >= 0 && *life < 255) *life = 255;
            clock = clock ? clock + (s64)(1e9 / s_rate) : now;
            return Orig(pv, clock, 1.0f / s_rate);
        }
    };
    static bool s_gone = false;
    static void List() { if (s_gone) { s_gone = false; Log("[test] the list again"); } }
    static void On(int state, int id, int count, int d, int e) {   // (what the list is on, each time it changes)
        static int was[5]; const int now[5] = {state, id, count, d, e};
        if (std::memcmp(was, now, sizeof was)) std::memcpy(was, now, sizeof was), Log("[test] list state %d on %d of %d, difficulty %d %d", state, id, count, d, e);
    }
    static void SetUp() { s_steps = 0; s_state = 1, s_gone = true; Log("[test] set up %d", (int)game::GetGlobalPvID()); }
    static void Title() { if (s_state == 1) { s_state = 2; Log("[test] playing %d", (int)game::GetGlobalPvID()); } s_drawn = 0; }
    static void WatchThrows();
    static void Frame() {
        static u32 n; static u64 t;
        WatchThrows();
        if (s_state == 2 && ++s_drawn == 40) { s_state = 0; Log("[test] over, %d s of song", (int)((float)s_steps / s_rate)); }
        if (++n % 600 == 0) { const u64 now = Now(); Log("[test] frame %u, %d ms for 600", n, (int)((now - t) * 1000 / TICKS_PER_SECOND)); t = now; }
    }
    static void (*s_throw)(void *, void *, void *);
    static void Throw(void *what, void *type, void *end) {
        const uintptr_t name = *reinterpret_cast<const uintptr_t *>(reinterpret_cast<uintptr_t>(type) + 8) & 0x7fffffffffffffff;
        Log("[test] throws %s from main+%x", reinterpret_cast<const char *>(name), (u32)((uintptr_t)__builtin_return_address(0) - exl::util::modules::GetTargetOffset(0)));
        // (the first time the slot still holds the way to look the function up: put back, and gone through as the game does)
        *reinterpret_cast<u64 *>(exl::util::modules::GetTargetOffset(0xcddad8)) = (u64)s_throw;
        reinterpret_cast<void (*)(void *, void *, void *)>(exl::util::modules::GetTargetOffset(0x9f8a30))(what, type, end);
    }
    static void WatchThrows() {
        u64 *const got = reinterpret_cast<u64 *>(exl::util::modules::GetTargetOffset(0xcddad8));
        if (*got != (u64)Throw) s_throw = reinterpret_cast<void (*)(void *, void *, void *)>(*got), *got = (u64)Throw;
    }
    static void Start() {
        SongStep::InstallAtOffset(0x16f840);
        // (after each song the game asks for the network, for its rankings; the emulator's answer to that, half made, ends the game now and then)
        *reinterpret_cast<u64 *>(exl::util::modules::GetTargetOffset(0xcde518)) = (u64)+[]() -> bool { return false; };
        Log("[test] build for testing songs");
    }
}
