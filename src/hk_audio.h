#ifndef HK_AUDIO_H
#define HK_AUDIO_H

#include "hk_bridge.h"

#ifndef SND_ASYNC
#define SND_ASYNC     0x0001u
#define SND_NODEFAULT 0x0002u
#define SND_MEMORY    0x0004u
#endif

typedef BOOL(WINAPI *HkPlaySoundWFn)(LPCWSTR pszSound, HMODULE hmod, DWORD fdwSound);

enum { HK_VOICE_ENTER = 1, HK_VOICE_EXIT = 2 };

static HMODULE g_winmm = NULL;
static HkPlaySoundWFn g_play_sound_w = NULL;
static u8 *g_wav_enter = NULL;
static u32 g_wav_enter_len = 0;
static u8 *g_wav_exit = NULL;
static u32 g_wav_exit_len = 0;

static u8 *hk_load_file_bytes(const wchar_t *path, u32 *out_len) {
    FILE *fp = _wfopen(path, L"rb");
    if (!fp) return NULL;
    _fseeki64(fp, 0, SEEK_END);
    long long sz = _ftelli64(fp);
    if (sz <= 44 || sz > 32 * 1024 * 1024) {
        fclose(fp);
        return NULL;
    }
    _fseeki64(fp, 0, SEEK_SET);
    u8 *buf = (u8 *)malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz || memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        free(buf);
        return NULL;
    }
    if (out_len) *out_len = (u32)sz;
    return buf;
}

static void hk_audio_init(void) {
    if (!g_winmm) {
        g_winmm = LoadLibraryW(L"winmm.dll");
        if (g_winmm) {
            g_play_sound_w = (HkPlaySoundWFn)(void *)GetProcAddress(g_winmm, "PlaySoundW");
        }
    }
    wchar_t p_enter[1200];
    wchar_t p_exit[1200];
    if (_snwprintf(p_enter, 1200, L"%ls\\assets\\voice_enter.wav", g_mod_dir) >= 0) {
        g_wav_enter = hk_load_file_bytes(p_enter, &g_wav_enter_len);
    }
    if (_snwprintf(p_exit, 1200, L"%ls\\assets\\voice_exit.wav", g_mod_dir) >= 0) {
        g_wav_exit = hk_load_file_bytes(p_exit, &g_wav_exit_len);
    }
    hk_log(HK_LOG_INFO,
           "[housekeeper-skins] audio clips loaded: enter=%uB exit=%uB play_sound=%u",
           g_wav_enter_len, g_wav_exit_len, g_play_sound_w ? 1u : 0u);
}

static void hk_audio_play(int kind) {
    if (!g_play_sound_w) return;
    u8 *buf = (kind == HK_VOICE_ENTER) ? g_wav_enter : g_wav_exit;
    if (!buf) return;
    hk_log(HK_LOG_INFO, "[housekeeper-skins] queuing voice=%s",
           kind == HK_VOICE_ENTER ? "enter" : "exit");
    g_play_sound_w((LPCWSTR)(const void *)buf, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

static void hk_audio_shutdown(void) {
    if (g_play_sound_w) {
        g_play_sound_w(NULL, NULL, 0);
        g_play_sound_w = NULL;
    }
    if (g_wav_enter) { free(g_wav_enter); g_wav_enter = NULL; }
    if (g_wav_exit) { free(g_wav_exit); g_wav_exit = NULL; }
    g_wav_enter_len = g_wav_exit_len = 0;
    if (g_winmm) { FreeLibrary(g_winmm); g_winmm = NULL; }
}

#endif
