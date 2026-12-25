/*
 * Static hooks and the record mode (mmsp_static, a fork of MikuMikuSwitchPlugin; GPL-2.0 as the rest of it).
 *
 * Under nx2-flow's game loader (kaiHEN, Switch 2) a module may not write the game's code once it is loaded, so exlaunch's
 * runtime hooks and CodePatcher can't work. Two builds replace them:
 *
 *   EXL_STATIC_HOOKS (+ EXL_RECORD): the RECORD build. Nothing is written: every hook install and every CodePatcher write
 *   is logged (svcOutputDebugString, which nx2-flow puts in the game's log.txt) as one "[mmsp_rec] ..." line, and a
 *   trampoline hook gets the original function as its Orig, so the game runs as it is. Only the hooks of the generated
 *   table (exl_static.s; for the record build: nnMain alone, so that MMSP's start in MainHook runs and is recorded too)
 *   are real.
 *
 *   EXL_STATIC_HOOKS alone: the STATIC build. main was patched before loading (the .ips32 made from the record): every
 *   recorded hook site branches, through a bridge in main's padding, to its dispatch stub in this module
 *   (exl_static.s). A stub calls the hook's callback when it was installed (its slot, set here at install time) and
 *   runs the original code otherwise, so hooks a configuration leaves out stay harmless. CodePatcher writes do nothing:
 *   the .ips32 has made them.
 */
#ifdef EXL_STATIC_HOOKS

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "lib.hpp"

extern "C" {
    struct ExlStaticHook {
        u64 module;       // exl's ModuleIndex of the hooked module (1 main, 12 sdk...)
        u64 offset;       // offset of the hooked instruction in it
        u64 trampoline;   // its Orig: the original instruction, then back to the site + 4
        u64 cb_slot;      // address of the callback's slot (0: not installed: the dispatch stub runs the original)
        u64 site_slot;    // address of the slot with the site's address (filled by exl_static_setup)
        u64 kind;         // 0 trampoline, 1 replace, 2 inline, 3 inline with floats
    };
    extern const ExlStaticHook exl_static_hooks[];
    extern const u64 exl_static_hook_count;
    extern const uintptr_t exl_static_main_ptr;
    extern const u64 exl_static_main_data_start;

    uintptr_t exl_static_main_base() { return exl_static_main_ptr; }

    /* (svcOutputDebugString: nx2-flow writes it to the game's log.txt as "[game] ...") */
    static void exl_static_log(const char *fmt, ...) {
        char line[160];
        va_list va;
        va_start(va, fmt);
        int n = vsnprintf(line, sizeof line, fmt, va);
        va_end(va);
        if (n > 0) svcOutputDebugString(line, n < (int)sizeof line ? n : (int)sizeof line - 1);
    }

    int exl_record_phase = 'E';   // E: exl_main, M: MMSP's start in MainHook, R: while the game runs
    static u32 s_seq;

    static const ExlStaticHook *find(uintptr_t target) {
        for (u64 i = 0; i < exl_static_hook_count; i++)
            if (*reinterpret_cast<const uintptr_t *>(exl_static_hooks[i].site_slot) == target) return &exl_static_hooks[i];
        return nullptr;
    }

    /* Before any hook can run (exl_main's start): each hook's site, for its stubs. main by the relocation (as the .ips32
       saw it), another module by exl's layout. */
    void exl_static_setup() {
        for (u64 i = 0; i < exl_static_hook_count; i++) {
            const ExlStaticHook &h = exl_static_hooks[i];
            uintptr_t base = 0;
            if (h.module == 1) base = exl_static_main_base();
            else if (exl::util::HasModule(static_cast<exl::util::ModuleIndex>(h.module)))
                base = exl::util::GetModuleInfo(static_cast<exl::util::ModuleIndex>(h.module)).m_Total.m_Start;
            else EXL_ABORT("static hook in a module that isn't there");
            *reinterpret_cast<uintptr_t *>(h.site_slot) = base + h.offset;
        }
    }

    /* Where an address is: the module's index (exl's ModuleIndex: 0 rtld, 1 main, 2..11 subsdk0..9, 12 sdk) and the offset in it. */
    static void where(uintptr_t addr, int *module, uintptr_t *offset) {
        *module = -1, *offset = addr;
        for (int i = 0; i < (int)exl::util::ModuleIndex::End; i++) {
            if (!exl::util::HasModule(static_cast<exl::util::ModuleIndex>(i))) continue;
            const auto &info = exl::util::GetModuleInfo(static_cast<exl::util::ModuleIndex>(i));
            if (addr >= info.m_Total.m_Start && addr < info.m_Total.m_Start + info.m_Total.m_Size) {
                *module = i, *offset = addr - info.m_Total.m_Start;
                return;
            }
        }
    }

    /* A hook's install: kind 0 trampoline, 1 replace, 2 inline, 3 inline with floats. Returns its Orig. */
    uintptr_t exl_static_install(uintptr_t target, uintptr_t callback, int kind) {
        const ExlStaticHook *h = find(target);
        if (h) {
            if (h->kind != (u64)kind && !(h->kind <= 1 && kind <= 1)) EXL_ABORT("static hook of another kind");
            *reinterpret_cast<uintptr_t *>(h->cb_slot) = callback;
            return h->trampoline;
        }
#ifdef EXL_RECORD
        int module; uintptr_t offset;
        where(target, &module, &offset);
        const uintptr_t self = exl::util::modules::GetSelfStart();
        /* main+rel (by the relocation's main, as the .ips32 will see it), and the module and offset by exl's layout */
        exl_static_log("[mmsp_rec] %u %c H %d rel 0x%lx mod %d 0x%lx cb 0x%lx", s_seq++, exl_record_phase, kind,
                       target - exl_static_main_base(), module, offset, callback - self);
        /* the game runs as it is: a trampoline's Orig is the function itself */
        return target;
#else
        int module; uintptr_t offset;
        where(target, &module, &offset);
        exl_static_log("[mmsp_static] hook not in the static table: kind %d, module %d + 0x%lx (left out)", kind, module, offset);
        return kind == 0 ? target : 0;
#endif
    }

    /* A CodePatcher write at main + offset. */
    void exl_record_write(uintptr_t offset, unsigned size, u64 value) {
#ifdef EXL_RECORD
        exl_static_log("[mmsp_rec] %u %c W 0x%lx %u 0x%lx", s_seq++, exl_record_phase, offset, size, value);
#else
        /* code and read-only data: made by the .ips32 before loading. Data and bss are writable: made here. */
        if (offset >= exl_static_main_data_start)
            __builtin_memcpy(reinterpret_cast<void *>(exl_static_main_base() + offset), &value, size);
#endif
    }

    /* MMSP_HOOKTRACE builds (tools/static_hooks_rec.py): a hook's first calls since the last song began to load, for finding where
       a game that ends with no word was. Written before the hook's own code runs. */
    u8 exl_static_trace_count[256];
    int exl_static_trace_deep;   // set: each call told with who made it
    void exl_static_trace_callers(const char *what);
    void exl_static_trace(u32 i, uintptr_t lr, u64 x0, u64 x1) {
        exl_static_trace_count[i & 255]++;
        const uintptr_t base = exl_static_main_base();
        exl_static_log("[hk] %lx n%d from %lx x0 %lx x1 %lx t%x", (unsigned long)exl_static_hooks[i].offset, (int)exl_static_trace_count[i & 255],
                       (unsigned long)(lr - base), (unsigned long)x0, (unsigned long)x1, (unsigned)((reinterpret_cast<uintptr_t>(armGetTls()) >> 9) & 0xfff));
        if (exl_static_trace_deep) exl_static_trace_callers("^");
    }
    /* who called, by the frames: only from the game's own code, inside this thread's stack */
    void exl_static_trace_callers(const char *what) {
        if (*reinterpret_cast<const volatile u16 *>(static_cast<const u8 *>(armGetTls()) + 0x100)) return;   // (no system calls now)
        char line[200];
        int n = snprintf(line, sizeof line, "[bt] %s:", what);
        MemoryInfo mi = {};
        u32 page;
        const u64 *fp = static_cast<const u64 *>(__builtin_frame_address(0));
        if (R_FAILED(svcQueryMemory(&mi, &page, reinterpret_cast<u64>(fp)))) return;
        const uintptr_t base = exl_static_main_base();
        for (int k = 0; k < 14 && n < (int)sizeof line - 12; k++) {
            const u64 at = reinterpret_cast<u64>(fp);
            if ((at & 7) || at < mi.addr || at + 16 > mi.addr + mi.size) break;
            n += snprintf(line + n, sizeof line - n, " %lx", (unsigned long)(fp[1] - base));
            fp = reinterpret_cast<const u64 *>(fp[0]);
        }
        svcOutputDebugString(line, n < (int)sizeof line ? n : (int)sizeof line - 1);
    }
    void exl_static_trace_again() { __builtin_memset(exl_static_trace_count, 0, sizeof exl_static_trace_count); }

    /* At the start: where this module and main are, as exl's layout and the relocation see them. */
    void exl_static_report() {
        const uintptr_t self = exl::util::modules::GetSelfStart();
        exl_static_log("[mmsp_rec] start: main by relocation 0x%lx, by layout 0x%lx, self 0x%lx, %lu static hooks",
                       exl_static_main_base(), exl::util::GetMainModuleInfo().m_Total.m_Start, self,
                       (unsigned long)exl_static_hook_count);
        for (int i = 0; i < (int)exl::util::ModuleIndex::End; i++) {
            if (!exl::util::HasModule(static_cast<exl::util::ModuleIndex>(i))) continue;
            const auto &info = exl::util::GetModuleInfo(static_cast<exl::util::ModuleIndex>(i));
            exl_static_log("[mmsp_rec] module %d at 0x%lx, 0x%lx bytes", i, info.m_Total.m_Start, info.m_Total.m_Size);
        }
    }
}

#endif
