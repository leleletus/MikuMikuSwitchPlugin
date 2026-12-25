#include "lib.hpp"

#include "SaveDataSystem.hpp"

#include "SpriteLoader.hpp"
#include "Config.hpp"
#include "ModLoader.hpp"
#include "DatabaseLoader.hpp"
#include "DebugMode.hpp"
#include "freecam.hpp"
#include "FsHooks.hpp"
#include "FTRestoration.hpp"
#include "lib.hpp"
#include "ImGui.hpp"
#include "MikuMod.hpp"
#include "nvn_hooks.hpp"
#include "PvLoader.hpp"
#include "ThumbnailLoader.hpp"
#include "patches.hpp"
#include "fs.hpp"
#include "StrArray.hpp"
#include "AetDB.hpp"
#include "SpriteDrawLimitPatch.hpp"
#include "keyboard.hpp"
#include "AutoPlay.hpp"
#include "Sound.hpp"
#include "Mode2DNoMV.hpp"
#include "SprBackFix.hpp"
#include "Dimming.hpp"
#include "UsmSupport.hpp"
#include "PvLyric.hpp"
#include "TheaterRestoration.hpp"
#include "OpdMakerFix.hpp"
#include "overlays/SongQuickJump.hpp"
#include "overlays/VolumeOverlay.hpp"
#include "overlays/SaveBackup.hpp"

//#include "ft_ui/ft_ui.hpp"
#include "nc/nc.hpp"
#include "nc/save_data.hpp"
#include "shared_nc_ft/shared_hooks.hpp"

#include "MemoryHooks.hpp"

#include "logger.hpp"

#define MOUNT_NAME          "ExlSD"

#include <stdint.h>
#include <string.h>

// nvn function from ImGUI
void MyOnPresent(NVNqueue *queue, NVNwindow *window, int texture_index);

// =========================================================
// INITIALIZATION
// =========================================================

extern "C" void nnMain();
#ifdef EXL_STATIC_HOOKS
/* lib/hook/static_hooks.cpp: the record build logs every patch and hook; the phase says when (E exl_main, M MMSP's start
   below, R while the game runs) */
extern "C" int exl_record_phase;
extern "C" void exl_static_report();
extern "C" void exl_static_setup();
#endif
#include "trace.hpp"
#ifdef EXL_STATIC_HOOKS
#define MMSP_STEP(what) svcOutputDebugString("[mmsp_rec] step: " what, sizeof("[mmsp_rec] step: " what) - 1)
#else
#define MMSP_STEP(what)
#endif
HOOK_DEFINE_TRAMPOLINE(MainHook) {
    static void Callback() {
#ifdef EXL_STATIC_HOOKS
        exl_record_phase = 'M';
#endif
        MMSP_STEP("nn::fs::MountSdCardForDebug(MOUNT_NAME);");
        /* No card for the game (nx2-flow with sdcard=off): the plugin goes on without packs, with its settings by default. The SDK
           ends the program at the first path of a name that isn't mounted, unless told to give the error back. */
#ifdef MMSP_TEST_NOCARD
        Result mounted = 0x202;
        MMSP_TRACE("control: %lx", *reinterpret_cast<volatile unsigned long *>(8));   // (the emulator goes on; tools/nulos must see it)
#else
        Result mounted = nn::fs::MountSdCardForDebug(MOUNT_NAME);
#endif
        MMSP_TRACE("mount %s: %x", MOUNT_NAME, mounted);
        if (R_FAILED(mounted)) nn::fs::SetEnabledAutoAbort(false);

        MMSP_STEP("Config::init();");
        Config::init();
        MMSP_STEP("ModLoader::init();");
        ModLoader::init();
        MMSP_STEP("DebugMode::Init();");
        DebugMode::Init();
        MMSP_STEP("ApplyCustomPatches();");
        ApplyCustomPatches();
        MMSP_STEP("FTRestoration::init();");
        FTRestoration::init();
        MMSP_STEP("Dimming::init();");
        Dimming::init();
        MMSP_STEP("InitFreeCam();");
        InitFreeCam();

#ifndef EXL_STATIC_HOOKS
        nvn_hooks::InstallHooks(&MyOnPresent);
        ImGui::Init();
#else
        /* ImGui's overlay hooks the NVN driver's own functions, out of main: not under nx2-flow (left out) */
        svcOutputDebugString("[mmsp_rec] ImGui/NVN overlay left out", sizeof("[mmsp_rec] ImGui/NVN overlay left out") - 1);
#endif

        MMSP_STEP("nc::init();");
        nc::init();
        MMSP_STEP("shared_hooks::init();");
        shared_hooks::init();

        MMSP_STEP("keyboard::init();");
        keyboard::init();

        MMSP_STEP("FsHooks::Init();");
        FsHooks::Init();
        MMSP_STEP("SustainAudio::Init();");
        SustainAudio::Init();
        MMSP_STEP("SaveBackup::Init();");
        SaveBackup::Init();
        MMSP_STEP("Mode2DNoMV::init();");
        Mode2DNoMV::init();
        MMSP_STEP("VolumeOverlay::Init();");
        VolumeOverlay::Init();
        MMSP_STEP("MemoryHooks::Init();");
        MemoryHooks::Init();

        MMSP_STEP("UsmSupport::init();");
        UsmSupport::init();
        PvLyric::init();

#ifdef EXL_STATIC_HOOKS
        svcOutputDebugString("[mmsp_rec] MainHook done", sizeof("[mmsp_rec] MainHook done") - 1);
        exl_record_phase = 'R';
#endif
        Orig();
    }
};


extern "C" void exl_main(void* x0, void* x1) {

#ifdef EXL_STATIC_HOOKS
    exl_static_setup();
    exl_static_report();
#endif
    exl::hook::Initialize();

    nn::hid::Initialize();

    MainHook::InstallAtFuncPtr(nnMain);

    SaveDataSystem::init();

    DatabaseLoader::init();
    StrArray::init();
    SpriteLoader::init();
    PvLoader::init();
    ThumbnailLoader::init();
    AetDB::init();
    SpriteDrawLimitPatch::init();
    AutoPlay::init();
    BackgroundScaleFix::init();
    TheaterRestoration::init();
    OpdMakerFix::init();
    MikuMod::Init();

#ifdef EXL_STATIC_HOOKS
    svcOutputDebugString("[mmsp_rec] exl_main done", sizeof("[mmsp_rec] exl_main done") - 1);
#endif
};
