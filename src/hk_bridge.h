#ifndef HK_BRIDGE_H
#define HK_BRIDGE_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "mod_native.h"

_Static_assert(RM_NATIVE_API_VERSION >= 17, "build with Relink v17+ SDK");
_Static_assert(offsetof(RmHostApi, hit_context) == 168 &&
                   offsetof(RmHostApi, call_next) == 176 &&
                   offsetof(RmHostApi, shared_set) == 568 &&
                   offsetof(RmHostApi, data_delete) == 600 &&
                   offsetof(RmHostApi, guest_call_fp) == 904 &&
                   offsetof(RmHostApi, guest_scan) == 912 &&
                   offsetof(RmHostApi, last_error) + sizeof(void *) == 992,
               "unexpected Relink x64 RmHostApi layout");

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int16_t s16;
typedef int32_t s32;

enum { HK_LOG_DEBUG = 0, HK_LOG_INFO = 1, HK_LOG_WARN = 2, HK_LOG_ERROR = 3 };

#define HK_GUEST_BASE 0x10000000000ull
static inline u8 *hk_g2h(u32 addr) {
    return (u8 *)(uintptr_t)(HK_GUEST_BASE + (u64)addr);
}

static const RmHostApi *g_api = NULL;
static u32 g_base = 0;
static u32 g_arena = 0;
static u32 g_frames = 0;
static bool g_ready = false;
static wchar_t g_mod_dir[1024];
static char g_last_err[256];

// 32-bit guest scratch arena (16 KiB allocated via guest_alloc, freed on shutdown)
#define HK_ARENA_SIZE       16384u
#define GA_FAKE_LIST_CTRL   (g_arena + 0x0000u)                  // 0x40 B
#define GA_UIOPAGE_PARAM    (g_arena + 0x0040u)                  // 0x80 B
#define GA_GUEST_PARAM      (g_arena + 0x0100u)                  // 0x600 B (PLAYER_PARAM_SIZE = 0x560)
#define GA_SKIN_FMT         (g_arena + 0x0700u)                  // 0x10 B ("%s")
#define GA_SKIN_REL         (g_arena + 0x0710u)                  // 0x40 B ("arc\\hk\\0001")
#define GA_ROW_STR(row)     (g_arena + 0x0800u + 0x100u * (u32)(row)) // 7 * 0x100 B

static void hk_set_err(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_last_err, sizeof(g_last_err), fmt, ap);
    va_end(ap);
}

static void hk_log(int level, const char *fmt, ...) {
    if (!g_api || !g_api->log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_api->log(g_api, level, buf);
}

static inline bool hk_sane(u32 a) {
    return a >= 0x01000000u && a < 0xF0000000u && !(a & 3u);
}

static inline bool hk_sane_any(u32 a) {
    return a >= 0x00200000u && a < 0xF0000000u;
}

static inline u32 RD32(u32 a) {
    u32 v = 0;
    if (!hk_sane_any(a) || !g_api) return 0;
    g_api->guest_read_u32(g_api, a, &v);
    return v;
}

static inline void WR32(u32 a, u32 v) {
    if (!hk_sane_any(a) || !g_api) return;
    g_api->guest_write_u32(g_api, a, v);
}

static inline u16 RD16(u32 a) {
    u16 v = 0;
    if (!hk_sane_any(a) || !g_api) return 0;
    g_api->guest_read_bytes(g_api, a, &v, 2);
    return v;
}

static inline void WR16(u32 a, u16 v) {
    if (!hk_sane_any(a) || !g_api) return;
    g_api->guest_write_bytes(g_api, a, &v, 2);
}

static inline u8 RD8(u32 a) {
    u8 v = 0;
    if (!hk_sane_any(a) || !g_api) return 0;
    g_api->guest_read_bytes(g_api, a, &v, 1);
    return v;
}

static inline void WR8(u32 a, u8 v) {
    if (!hk_sane_any(a) || !g_api) return;
    g_api->guest_write_bytes(g_api, a, &v, 1);
}

static inline float RDF(u32 a) {
    float f = 0.0f;
    if (!hk_sane_any(a) || !g_api) return 0.0f;
    g_api->guest_read_bytes(g_api, a, &f, 4);
    return f;
}

static inline void WRF(u32 a, float f) {
    if (!hk_sane_any(a) || !g_api) return;
    g_api->guest_write_bytes(g_api, a, &f, 4);
}

static inline int RD_BYTES(u32 a, void *dst, int len) {
    if (!hk_sane_any(a) || !g_api || len <= 0) return -1;
    return g_api->guest_read_bytes(g_api, a, dst, len);
}

static inline int WR_BYTES(u32 a, const void *src, int len) {
    if (!hk_sane_any(a) || !g_api || len <= 0) return -1;
    return g_api->guest_write_bytes(g_api, a, src, len);
}

static inline u32 hk_gcall(u32 fn, const u32 *args, int nargs) {
    u32 out = 0;
    if (!g_api || !g_api->guest_call || !fn) return 0;
    g_api->guest_call(g_api, fn, args, nargs, &out);
    return out;
}

#define GCALL0(fn) hk_gcall((fn), NULL, 0)
#define GCALL1(fn, a0) hk_gcall((fn), (const u32[]){(u32)(a0)}, 1)
#define GCALL2(fn, a0, a1) hk_gcall((fn), (const u32[]){(u32)(a0), (u32)(a1)}, 2)
#define GCALL3(fn, a0, a1, a2) hk_gcall((fn), (const u32[]){(u32)(a0), (u32)(a1), (u32)(a2)}, 3)
#define GCALL4(fn, a0, a1, a2, a3) \
    hk_gcall((fn), (const u32[]){(u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3)}, 4)
#define GCALL5(fn, a0, a1, a2, a3, a4) \
    hk_gcall((fn), (const u32[]){(u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3), (u32)(a4)}, 5)
#define GCALL6(fn, a0, a1, a2, a3, a4, a5) \
    hk_gcall((fn), (const u32[]){(u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3), (u32)(a4), (u32)(a5)}, 6)

static inline u32 hk_call_arg(RmCallHandle *call, int idx) {
    u32 v = 0;
    if (g_api && g_api->call_arg) g_api->call_arg(g_api, call, idx, &v);
    return v;
}

static inline u32 hk_call_result(RmCallHandle *call) {
    u32 v = 0;
    if (g_api && g_api->call_result) g_api->call_result(g_api, call, &v);
    return v;
}

static inline void hk_call_next(RmCallHandle *call) {
    if (g_api && g_api->call_next) g_api->call_next(g_api, call);
}

static inline void hk_call_skip(RmCallHandle *call, u32 val) {
    if (g_api && g_api->call_skip) g_api->call_skip(g_api, call, val);
}

static bool hk_resolve_mod_dir(void) {
    g_mod_dir[0] = 0;
    HMODULE hm = NULL;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCWSTR)(const void *)&hk_resolve_mod_dir, &hm)) {
        return false;
    }
    DWORD n = GetModuleFileNameW(hm, g_mod_dir, 1024);
    if (!n || n >= 1000) return false;
    wchar_t *slash = wcsrchr(g_mod_dir, L'\\');
    if (!slash) return false;
    *slash = 0;
    return true;
}

static bool hk_wide_to_utf8(const wchar_t *ws, char *out, int outsz) {
    if (!ws || !out || outsz <= 0) return false;
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, out, outsz, NULL, NULL);
    if (n <= 0) {
        out[0] = 0;
        return false;
    }
    out[outsz - 1] = 0;
    return true;
}

static bool hk_dir_exists(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static int hk_bridge_init(const RmHostApi *api) {
    if (!api || api->version < 17 || !RM_HOST_HAS_FIELD(api, last_error)) {
        hk_set_err("Housekeeper Skins requires Relink Native ABI v17+");
        return -1;
    }
    g_api = api;
    g_base = api->game_base ? api->game_base(api) : 0;
    if (!g_base) {
        hk_set_err("game_base() returned 0");
        return -1;
    }
    if (!hk_resolve_mod_dir()) {
        hk_set_err("failed to resolve mod directory");
        return -1;
    }
    g_arena = api->guest_alloc ? api->guest_alloc(api, HK_ARENA_SIZE) : 0;
    if (!g_arena) {
        hk_set_err("guest_alloc(%u) failed", HK_ARENA_SIZE);
        return -1;
    }
    return 0;
}

static void hk_bridge_shutdown(void) {
    if (g_api && g_api->guest_free && g_arena) {
        g_api->guest_free(g_api, g_arena);
    }
    g_arena = 0;
    g_ready = false;
    g_api = NULL;
}

// ---- Guest CPU / HLE / fnhook exports (matching counter-support-rmod) ----
typedef struct {
    u32 r[16];
    u32 cpsr;
} HkGuestCpu;

typedef void (*HkGuestFn)(HkGuestCpu *c);
typedef u32 (*HkHleRegisterFn)(const char *name, HkGuestFn fn);
typedef void (*HkGuestCallFn)(HkGuestCpu *c, u32 addr);
typedef u32 (*HkFnHookGetFn)(u32 addr);
typedef bool (*HkFnHookSetFn)(u32 addr, u32 detour);
typedef void (*HkFnHookCallOrigFn)(HkGuestCpu *c, u32 addr);

#endif
