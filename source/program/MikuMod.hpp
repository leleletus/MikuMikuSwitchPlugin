#pragma once
namespace MikuMod {
    void Init();
    void ToggleLook();            // L3 in the song list: Mega Mix / Future Tone
    bool FutureTone();            // which of the two it is now
    void SongListFrame();         // once a frame in the song list
#ifdef MMSP_TEST_SONGS
    void TestList(int state, int id, int count, int d, int e);
#endif
    void BotPlayed();             // the bot is playing this song: its score isn't kept
    void KeepPoints();            // (before the game saves: the points as they were before the bot's song)
    void *ScoreFor(int id, void *real);   // the score to write to: a copy while the bot has played
    bool LogoWaits(void *task);   // true while the SEGA logo's task has to wait
}
