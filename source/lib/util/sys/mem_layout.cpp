#include "mem_layout.hpp"

#include <lib/log/logger_mgr.hpp>
#include <lib/util/strings.hpp>
#include <program/loggers.hpp>
#include <program/setting.hpp>
#ifdef EXL_STATIC_HOOKS
#include <cstdarg>
#include <cstdio>
#include <nn/fs.hpp>
#endif


/* Provided by linkerscript, the start of our executable. */
extern "C" {
    extern char __module_start;
}

namespace exl::util {

    #if defined EXL_AS_MODULE
    namespace mem_layout {
        ModuleIndex s_SelfModuleIdx = ModuleIndex::End;
    }
    #endif

    namespace impl::mem_layout {
        std::array<ModuleInfo, static_cast<int>(ModuleIndex::End)> s_ModuleInfos;
        std::bitset<static_cast<int>(ModuleIndex::End)> s_ModuleBitset;
    }

    static void FindModulesByWalk() {
        /* Setup loop, starting address zero. */
        MemoryInfo meminfo { };
        u32 pageinfo;

        auto& moduleInfos = impl::mem_layout::s_ModuleInfos;
        auto& moduleBitset = impl::mem_layout::s_ModuleBitset;

        enum class State {
            LookingForCodeStatic,
            ExpectingRodata,
            ExpectingData,
        } state = State::LookingForCodeStatic;
        int nextModIdx = static_cast<int>(ModuleIndex::Start);

        uintptr_t offset = 0;
        uintptr_t prevOffset = 0;
        util::ModuleInfo curModInfo {};

        /* Utility to reset state.  */
        auto reset = [&curModInfo, &state] {
            curModInfo = {};
            state =  State::LookingForCodeStatic;
        };

        do {
            /* Ensure we don't find too many modules. */
            if(static_cast<int>(util::ModuleIndex::End) <= nextModIdx)
                R_ABORT_UNLESS(result::TooManyStaticModules);

            prevOffset = offset;

            /* Query next range. */
            R_ABORT_UNLESS(svcQueryMemory(&meminfo, &pageinfo, meminfo.addr + meminfo.size));

            /* Setup variables for state machine. */
            u32 memtype = meminfo.type & MemState_Type;
            offset = meminfo.addr;

            switch (state) {
                case State::LookingForCodeStatic: {
                    if(memtype != MemType_CodeStatic || meminfo.perm != Perm_Rx) {
                        /* No module here, keep going... */
                        continue;
                    }

                    /* Store text/total info and move to next state. */
                    curModInfo.m_Total.m_Start = meminfo.addr;
                    curModInfo.m_Text.m_Start = meminfo.addr;
                    curModInfo.m_Text.m_Size = meminfo.size;
                    state =  State::ExpectingRodata;
                    break;
                }
                case State::ExpectingRodata: {
                    if(memtype != MemType_CodeStatic || meminfo.perm != Perm_R) {
                        /* Not a proper module, reset. */
                        reset();
                        continue;
                    }

                    /* Store rodata range and move to next state. */
                    curModInfo.m_Rodata.m_Start = meminfo.addr;
                    curModInfo.m_Rodata.m_Size = meminfo.size;
                    state =  State::ExpectingData;
                    break;
                }
                case State::ExpectingData: {
                    if(memtype != MemType_CodeMutable || meminfo.perm != Perm_Rw) {
                        /* Not a proper module, reset. */
                        reset();
                        continue;
                    }

                    auto& total = curModInfo.m_Total;
                    auto& data = curModInfo.m_Data;

                    /* Assign the data range and finish total range. */
                    data.m_Start = meminfo.addr;
                    data.m_Size = meminfo.size;
                    total.m_Size = data.GetEnd() - total.m_Start;

                    /* Get the MOD0 pointer. */
                    struct {
                        std::uint32_t m_EntrypointInstruction;
                        std::uint32_t m_Mod0Offset;
                    }* header = reinterpret_cast<decltype(header)>(curModInfo.m_Text.m_Start);
                    curModInfo.m_Mod = reinterpret_cast<const Mod0*>(curModInfo.m_Text.m_Start + header->m_Mod0Offset);

                    /* Store built module info. */
                    moduleInfos[nextModIdx] = curModInfo;
                    moduleBitset[nextModIdx] = true;
                    nextModIdx++;

                    /* Back to initial state. */
                    reset();
                    break;
                }
                EXL_UNREACHABLE_DEFAULT_CASE();
            }

        /* Exit once we've wrapped the address space. */
        } while(offset >= prevOffset);

        /* We must find at least one module. */
        EXL_ASSERT(moduleBitset[static_cast<int>(ModuleIndex::Rtld)]);

        #ifdef EXL_AS_MODULE
        /* There also must be a main module. */
        EXL_ASSERT(moduleBitset[static_cast<int>(ModuleIndex::Main)]);
        /* Move the last module found to the sdk index, if it's not there already. */
        if(nextModIdx != static_cast<int>(ModuleIndex::End)) {
            moduleInfos[static_cast<int>(ModuleIndex::Sdk)] = moduleInfos[nextModIdx-1];
            moduleInfos[nextModIdx-1] = {};
            moduleBitset[static_cast<int>(ModuleIndex::Sdk)] = true;
            moduleBitset[nextModIdx-1] = false;
        }

        /* Note where our current module is. */
        size_t i = 0;
        for(const auto& info : moduleInfos) {
            /* Ignore if this module is not found. */
            if(!moduleBitset[i]) {
                i++;
                continue;
            }

            /* If the start of the module is the start of us, we found ourselves. */
            if(info.m_Total.m_Start == reinterpret_cast<uintptr_t>(&__module_start)) {
                mem_layout::s_SelfModuleIdx = static_cast<ModuleIndex>(i);
                break;
            }
            i++;
        }

        /* Ensure we found a valid self index. */
        EXL_ASSERT(mem_layout::s_SelfModuleIdx < ModuleIndex::End);
        EXL_ASSERT(moduleBitset[static_cast<int>(mem_layout::s_SelfModuleIdx)]);
        #endif
    }
#ifdef EXL_STATIC_HOOKS
    /* nx2-flow (a Switch game on a Switch 2): there's no rtld, main and sdk are mapped whole by the loader service as
       ModuleCodeStatic, and the other modules (compat*, subsdk*, this one) are merged into one image whose data was moved
       away from its code. exl's walk (CodeStatic rx, r, rw in a row) finds none of them. Here:
       - main: its base by the relocation (exl_static_main_base), as the .ips32 saw it;
       - sdk: the module that has nn::fs::OpenFile (resolved by the loader);
       - this module: __module_start, in subsdk9's slot.
       Only main and sdk get their MOD0 (symbol lookups): a merged module's MOD0 offsets point at where its data used to
       be, so it is left without (exl::reloc::GetSymbol skips it). Other merged modules (subsdk1...) aren't listed. */
    extern "C" uintptr_t exl_static_main_base();

    static void StaticLog(const char *fmt, ...) {
        char line[160];
        va_list va;
        va_start(va, fmt);
        int n = vsnprintf(line, sizeof line, fmt, va);
        va_end(va);
        if (n > 0) svcOutputDebugString(line, n < (int)sizeof line ? n : (int)sizeof line - 1);
    }

    /* The code stretch that has addr, as the system answers (nx2-flow says it begins at the module's base); the region
       after it, if read-only, is taken as its read-only data. */
    static bool StaticModuleAt(uintptr_t addr, ModuleInfo *out, bool with_mod0) {
        MemoryInfo mi { };
        u32 pi;
        if (R_FAILED(svcQueryMemory(&mi, &pi, addr))) return false;
        const u32 type = mi.type & MemState_Type;
        StaticLog("[mmsp_rec] layout: %lx in %lx..%lx type %x perm %x", addr, mi.addr, mi.addr + mi.size, type, mi.perm);
        if ((mi.perm & Perm_X) == 0) return false;
        *out = {};
        out->m_Text.m_Start = out->m_Total.m_Start = mi.addr;
        out->m_Text.m_Size = out->m_Total.m_Size = mi.size;
        MemoryInfo ro { };
        if (R_SUCCEEDED(svcQueryMemory(&ro, &pi, mi.addr + mi.size)) && ro.perm == Perm_R && ro.addr == mi.addr + mi.size) {
            out->m_Rodata.m_Start = ro.addr;
            out->m_Rodata.m_Size = ro.size;
            out->m_Total.m_Size += ro.size;
        }
        if (with_mod0) {
            const u32 mod0_off = reinterpret_cast<const u32 *>(mi.addr)[1];
            const auto *mod0 = reinterpret_cast<const Mod0 *>(mi.addr + mod0_off);
            /* A module mapped whole has its data right after its read-only data, and MOD0's dynamic section in it; a
               merged one's data is elsewhere, and its MOD0 isn't taken. */
            MemoryInfo rw { };
            const uintptr_t dyn = reinterpret_cast<uintptr_t>(mod0) + (mod0_off < mi.size ? mod0->m_DynamicStartOffset : 0);
            const bool whole = mod0_off < mi.size && __builtin_memcmp(mod0->m_Magic, "MOD0", 4) == 0 && out->m_Rodata.m_Size &&
                               R_SUCCEEDED(svcQueryMemory(&rw, &pi, dyn)) && rw.perm == Perm_Rw &&
                               rw.addr == out->m_Rodata.GetEnd();
            if (whole) {
                out->m_Mod = mod0;
                out->m_Data.m_Start = rw.addr;
                out->m_Data.m_Size = rw.size;
                out->m_Total.m_Size = rw.addr + rw.size - out->m_Total.m_Start;
            } else StaticLog("[mmsp_rec] layout: %lx not taken as whole (MOD0 +%x, dynamic %lx in %lx perm %x)", mi.addr,
                             mod0_off, dyn, rw.addr, rw.perm);
        }
        return true;
    }

    static bool LooksLikeModule(uintptr_t base, uintptr_t end) {
        const u32 mod0_off = reinterpret_cast<const u32 *>(base)[1];
        /* (a module's MOD0 is right after its first two words; the loader's header page before a module mapped whole points
           at that module's, a page further: not a module) */
        return mod0_off >= 8 && mod0_off < 0x1000 && base + mod0_off + sizeof(Mod0) <= end &&
               __builtin_memcmp(reinterpret_cast<const Mod0 *>(base + mod0_off)->m_Magic, "MOD0", 4) == 0;
    }

    /* Whether two modules mapped whole are the same file. */
    static bool SameFile(const ModuleInfo &a, const ModuleInfo &b) {
        return a.m_Text.m_Size == b.m_Text.m_Size && a.m_Rodata.m_Size == b.m_Rodata.m_Size && a.m_Mod && b.m_Mod &&
               __builtin_memcmp(a.m_Mod, b.m_Mod, sizeof(Mod0)) == 0;
    }

    /* How many of the things main takes from other modules by name are in this one. Its data references count as well as its
       jump slots: a console fills the slots as they are first called, and nx2-flow sends each through a table of its own until
       then; the references have the address itself from the start on both. */
    static int CallsOfMain(const ModuleInfo &in) {
        const uintptr_t base = exl_static_main_base();
        const auto *mod0 = reinterpret_cast<const Mod0 *>(base + reinterpret_cast<const u32 *>(base)[1]);
        uintptr_t table[2] {}, size[2] {};
        for (const Elf_Dyn *d = mod0->GetDynamic(); d->d_tag; d++) {
            if (d->d_tag == DT_RELA) table[0] = d->d_un.d_ptr;
            if (d->d_tag == DT_RELASZ) size[0] = d->d_un.d_val;
            if (d->d_tag == DT_JMPREL) table[1] = d->d_un.d_ptr;
            if (d->d_tag == DT_PLTRELSZ) size[1] = d->d_un.d_val;
        }
        int count = 0;
        for (int t = 0; t < 2; t++) {
            if (!table[t]) continue;
            const auto *r = reinterpret_cast<const Elf_Rela *>((table[t] < base ? base : 0) + table[t]);
            for (uintptr_t i = 0; i < size[t] / sizeof(Elf_Rela); i++) {
                if (!ELF_R_SYM(r[i].r_info)) continue;
                const uintptr_t to = *reinterpret_cast<const uintptr_t *>(base + r[i].r_offset);
                count += to >= in.m_Total.m_Start && to < in.m_Total.GetEnd();
            }
        }
        return count;
    }

    static void FindModulesNx2() {
        auto& moduleInfos = impl::mem_layout::s_ModuleInfos;
        auto& moduleBitset = impl::mem_layout::s_ModuleBitset;
        auto put = [&](ModuleIndex index, const ModuleInfo &info, const char *name) {
            moduleInfos[static_cast<int>(index)] = info;
            moduleBitset[static_cast<int>(index)] = true;
            StaticLog("[mmsp_rec] layout: %s (slot %d) %lx..%lx, read-only data %lx, MOD0 %p", name, static_cast<int>(index),
                      info.m_Total.m_Start, info.m_Total.GetEnd(), info.m_Rodata.m_Start, info.m_Mod);
        };

        /* Every module base in code memory: nx2-flow answers a query in its code with that module's part (from its base to the
           next one's); the first page of a stretch is the loader's header, not a module. */
        constexpr int Max = 24;
        uintptr_t bases[Max];
        int n = 0;
        MemoryInfo mi { };
        u32 pi;
        uintptr_t at = 0;
        for (int guard = 0; guard < 4096; guard++) {
            if (R_FAILED(svcQueryMemory(&mi, &pi, at))) break;
            const uintptr_t r_end = mi.addr + mi.size;
            if ((mi.type & MemState_Type) == MemType_ModuleCodeStatic && mi.perm == Perm_Rx) {
                uintptr_t a = mi.addr;
                for (int step = 0; step < 64 && a < r_end; step++) {
                    MemoryInfo q { };
                    if (R_FAILED(svcQueryMemory(&q, &pi, a))) break;
                    const uintptr_t q_end = q.addr + q.size;
                    if (q.addr == a && LooksLikeModule(a, q_end) && n < Max) bases[n++] = a;
                    if (q_end < r_end && q_end > a) a = q_end;
                    else if (a == mi.addr) a += 0x1000;
                    else break;
                }
            }
            if (r_end <= at) break;
            at = r_end;
        }
        StaticLog("[mmsp_rec] layout: %d module bases in code memory", n);
        for (int i = 0; i < n; i++) StaticLog("[mmsp_rec] layout: base %lx", bases[i]);

        /* main, by the relocation */
        ModuleInfo info;
        if (StaticModuleAt(exl_static_main_base(), &info, true)) put(ModuleIndex::Main, info, "main");
        /* the modules other than main that are mapped whole: the sdk, and with it (when the loader keeps it whole too) the copy
           of it Mega Mix has as subsdk2, which is the same file */
        ModuleInfo wholes[4] {};
        int n_whole = 0;
        for (int i = 0; i < n; i++) {
            if (bases[i] == exl_static_main_base() || bases[i] == reinterpret_cast<uintptr_t>(&__module_start)) continue;
            if (n_whole < 4 && StaticModuleAt(bases[i], &info, true) && info.m_Mod) wholes[n_whole++] = info;
        }
        int same_a = -1, same_b = -1;
        for (int i = 0; i < n_whole && same_a < 0; i++)
            for (int j = i + 1; j < n_whole; j++)
                if (SameFile(wholes[i], wholes[j])) { same_a = i, same_b = j; break; }
        if (same_a >= 0) {
            /* two of them: subsdk2 is the one main's calls go to, as on a console, where it comes first */
            const int to_a = CallsOfMain(wholes[same_a]), to_b = CallsOfMain(wholes[same_b]);
            StaticLog("[mmsp_rec] layout: main's calls: %d to %lx, %d to %lx", to_a, wholes[same_a].m_Total.m_Start, to_b,
                      wholes[same_b].m_Total.m_Start);
            const int first = to_a >= to_b ? same_a : same_b;
            put(ModuleIndex::Subsdk2, wholes[first], "subsdk2, whole");
            put(ModuleIndex::Sdk, wholes[first == same_a ? same_b : same_a], "sdk");
        } else if (n_whole) {
            const ModuleInfo sdk = wholes[0];
            put(ModuleIndex::Sdk, sdk, "sdk");
            /* a merged copy of the sdk: the game's calls go there. Its symbols are read through the sdk's MOD0 (the same
               offsets). */
            const u32 mod0_off = reinterpret_cast<const u32 *>(sdk.m_Text.m_Start)[1];
            for (int i = 0; i < n; i++) {
                if (bases[i] == sdk.m_Text.m_Start || bases[i] == exl_static_main_base()) continue;
                if (reinterpret_cast<const u32 *>(bases[i])[1] != mod0_off ||
                    __builtin_memcmp(reinterpret_cast<const void *>(bases[i] + mod0_off), sdk.m_Mod, sizeof(Mod0)) != 0 ||
                    __builtin_memcmp(reinterpret_cast<const void *>(bases[i]), reinterpret_cast<const void *>(sdk.m_Text.m_Start), 8) != 0)
                    continue;
                if (StaticModuleAt(bases[i], &info, false)) {
                    info.m_Mod = sdk.m_Mod;
                    put(ModuleIndex::Subsdk2, info, "merged copy of the sdk");
                }
                break;
            }
        }
        /* this module */
        if (StaticModuleAt(reinterpret_cast<uintptr_t>(&__module_start), &info, false)) put(ModuleIndex::Subsdk9, info, "self");
        EXL_ASSERT(moduleBitset[static_cast<int>(ModuleIndex::Main)]);
        EXL_ASSERT(moduleBitset[static_cast<int>(ModuleIndex::Subsdk9)]);
        #ifdef EXL_AS_MODULE
        mem_layout::s_SelfModuleIdx = ModuleIndex::Subsdk9;
        #endif
    }

    static void FindModules() {
        /* a console or an emulator maps the game's code as CodeStatic: exl's own walk; nx2-flow, as ModuleCodeStatic */
        MemoryInfo mi { };
        u32 pi;
        R_ABORT_UNLESS(svcQueryMemory(&mi, &pi, exl_static_main_base()));
        const bool walk = (mi.type & MemState_Type) == MemType_CodeStatic;
        StaticLog("[mmsp_rec] layout: main's code is of type %x: %s", mi.type & MemState_Type, walk ? "console" : "nx2-flow");
        walk ? FindModulesByWalk() : FindModulesNx2();
        /* (which copy of the sdk the game uses, for the log: the same count FindModulesNx2 chooses by) */
        for (auto index : { ModuleIndex::Subsdk2, ModuleIndex::Sdk })
            if (impl::mem_layout::s_ModuleBitset[static_cast<int>(index)])
                StaticLog("[mmsp_rec] layout: %d of main's calls go to slot %d", CallsOfMain(impl::mem_layout::s_ModuleInfos[static_cast<int>(index)]),
                          static_cast<int>(index));
    }
#else
    static void FindModules() { FindModulesByWalk(); }
#endif

    static Result TryGetAddressFromInfo(InfoType type, uintptr_t* ptr) {
        return svcGetInfo(static_cast<u64*>(ptr), type, CUR_PROCESS_HANDLE, 0);
    }

    static uintptr_t GetAddressFromInfo(InfoType type) {
        uintptr_t addr;
        R_ABORT_UNLESS(TryGetAddressFromInfo(type, &addr));
        return addr;
    }

    static Result InferAslrAndStack() {
        Result rc = svcUnmapMemory((void*)0xFFFFFFFFFFFFE000UL, (void*)0xFFFFFE000UL, 0x1000);
        if (R_VALUE(rc) == KERNELRESULT(InvalidMemoryState)) {
            // Invalid src-address error means that a valid 36-bit address was rejected.
            // Thus we are 32-bit.
            util::mem_layout::s_Aslr    = util::Range(0x200000ull, 0x100000000ull);
            util::mem_layout::s_Stack   = util::Range(0x200000ull, 0x40000000ull);
        }
        else if (R_VALUE(rc) == KERNELRESULT(InvalidMemoryRange)) {
            // Invalid dst-address error means our 36-bit src-address was valid.
            // Thus we are 36-bit.
            util::mem_layout::s_Aslr    = util::Range(0x8000000ull, 0x1000000000ull);
            util::mem_layout::s_Stack   = util::Range(0x8000000ull, 0x80000000ull);
        }
        else {
            // Wat.
            return MAKERESULT(Module_Libnx, LibnxError_WeirdKernel);
        }

        return result::Success;
    }

    static void FindRegions() {
        util::mem_layout::s_Alias = util::Range(
            GetAddressFromInfo(InfoType_AliasRegionAddress),
            GetAddressFromInfo(InfoType_AliasRegionSize)
        );

        util::mem_layout::s_Heap = util::Range(
            GetAddressFromInfo(InfoType_HeapRegionAddress),
            GetAddressFromInfo(InfoType_HeapRegionSize)
        );

        if(R_FAILED(TryGetAddressFromInfo(InfoType_AslrRegionAddress,   &mem_layout::s_Aslr.m_Start)) ||
           R_FAILED(TryGetAddressFromInfo(InfoType_AslrRegionSize,      &mem_layout::s_Aslr.m_Size)) ||
           R_FAILED(TryGetAddressFromInfo(InfoType_StackRegionAddress,  &mem_layout::s_Stack.m_Start)) ||
           R_FAILED(TryGetAddressFromInfo(InfoType_StackRegionSize,     &mem_layout::s_Stack.m_Size))
        )
        {
            R_ASSERT(InferAslrAndStack());
        }
    }

    static void LogLayout() {
        Logging.Log(EXL_LOG_PREFIX "Static module layout:");

        /* Collect up the module names and measure the longest length. */
        std::string_view moduleNames[static_cast<size_t>(ModuleIndex::End)];
        size_t maxModuleName = 0;
        for(size_t i = 0; i < static_cast<size_t>(ModuleIndex::End); i++) {
            /* Ignore if this module is not found. */
            if(!impl::mem_layout::s_ModuleBitset[i])
                continue;

            const auto& mod = GetModuleInfo(static_cast<ModuleIndex>(i));
            moduleNames[i] = mod.GetModuleName();
            maxModuleName = std::max(maxModuleName, moduleNames[i].size());
        }

        /* Print the module names. */
        for(size_t i = 0; i < static_cast<size_t>(ModuleIndex::End); i++) {
            /* Ignore if this module is not found. */
            if(!impl::mem_layout::s_ModuleBitset[i])
                continue;

            const auto& mod = GetModuleInfo(static_cast<ModuleIndex>(i));

            /* Copy name into it's own buffer so it can be null terminated. */
            char nameBuffer[util::ModuleInfo::s_ModulePathLengthMax+1];
            util::CopyString(nameBuffer, moduleNames[i]);

            Logging.Log(EXL_LOG_PREFIX "[ %-*s ]: \t%016lx-%016lx", maxModuleName, nameBuffer, mod.m_Total.m_Start, mod.m_Total.GetEnd());
        }

        Logging.Log("");
        Logging.Log(EXL_LOG_PREFIX "Alias: \t%016lx-%016lx", mem_layout::s_Alias.m_Start,    mem_layout::s_Alias.GetEnd());
        Logging.Log(EXL_LOG_PREFIX "Heap: \t%016lx-%016lx",  mem_layout::s_Heap.m_Start,     mem_layout::s_Heap.GetEnd());
        Logging.Log(EXL_LOG_PREFIX "Aslr: \t%016lx-%016lx",  mem_layout::s_Aslr.m_Start,     mem_layout::s_Aslr.GetEnd());
        Logging.Log(EXL_LOG_PREFIX "Stack: \t%016lx-%016lx", mem_layout::s_Stack.m_Start,    mem_layout::s_Stack.GetEnd());
    }

    void impl::InitMemLayout() {
        FindModules();
        FindRegions();

        #ifndef EXL_STATIC_HOOKS   /* (module names are read from read-only data that a merged module may not have) */
        if(Logging.IsEnabled())
            LogLayout();
        #endif
    }
};