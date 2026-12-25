#pragma once

#include <common.hpp>
#include "sys/mem_layout.hpp"

namespace exl::util::modules {
    
    inline uintptr_t GetSelfStart() {
        return GetSelfModuleInfo().m_Total.m_Start;
    }
    
    #ifdef EXL_STATIC_HOOKS
    /* main's base from a relocation in exl_static.s (made by tools/static_hooks_rec.py), as the .ips32 assumes it */
    extern "C" uintptr_t exl_static_main_base();
    inline uintptr_t GetTargetOffset(uintptr_t offset) {
        return exl_static_main_base() + offset;
    }
    #else
    inline uintptr_t GetTargetOffset(uintptr_t offset) {
        return GetMainModuleInfo().m_Total.m_Start + offset;
    }
    #endif

    inline uintptr_t GetTargetStart() {
        return GetTargetOffset(0);
    }

}