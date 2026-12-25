#pragma once

#include "fs_types.hpp"

namespace nn::fs {

    /*
        Mount SD card. Must have explicit permission.
        mount: drive to mount to.
    */
    Result MountSdCardForDebug(char const* mount);

    /* false: a failed call gives its result to who made it (a name that isn't mounted, too) instead of ending the program. */
    void SetEnabledAutoAbort(bool enabled);
};