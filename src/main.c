#include "hk_menu.h"

static int g_hook_handles[16];
static int g_hook_count = 0;
static int g_ev_frame = 0;

static bool hk_add_hook(const RmHostApi *api, u32 addr, int phase, int prio, RmHookFn fn, const char *name) {
    int h = 0;
    int rc = api->hook_add_addr(api, addr, phase, prio, fn, NULL, 0, &h);
    if (rc != 0) {
        hk_log(HK_LOG_ERROR, "[housekeeper-skins] hook FAILED %s @ 0x%08x: %s",
               name, addr, api->last_error ? api->last_error(api) : "?");
        return false;
    }
    if (g_hook_count < 16) g_hook_handles[g_hook_count++] = h;
    hk_log(HK_LOG_INFO, "[housekeeper-skins] hook ok %s @ 0x%08x (h=%d)", name, addr, h);
    return true;
}

static void hk_on_frame(const RmHostApi *api, void *user, const char *name, double dt) {
    (void)api;
    (void)user;
    (void)name;
    (void)dt;
    g_frames++;
    if (g_frames == 2u) hk_skins_late_init();
    hk_skins_hook_tick();
    hk_housekeeper_tick();
}

RM_NATIVE_EXPORT uint32_t rmod_abi_min(void) { return 17; }
RM_NATIVE_EXPORT uint32_t rmod_abi_max(void) { return 17; }
RM_NATIVE_EXPORT const char *rmod_last_error(void) { return g_last_err; }

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    if (hk_bridge_init(api) != 0) return -1;

    hk_skins_scan();
    hk_init_from_config();
    hk_audio_init();

    bool ok = true;
    ok &= hk_add_hook(api, g_base + 0x539da4u, RM_HOOK_AROUND, 0, hk_model_draw_hook,          "model_draw");
    ok &= hk_add_hook(api, g_base + 0x4f03a8u, RM_HOOK_AROUND, 0, hk_sound_unit_se_hook,       "sound_unit_se");
    ok &= hk_add_hook(api, g_base + 0x6c1908u, RM_HOOK_AROUND, 0, hk_target_arrow_offset_hook, "target_arrow_offset");
    ok &= hk_add_hook(api, g_base + 0x78a23cu, RM_HOOK_AROUND, 0, hk_ui_on_start_hook,         "ui_on_start");
    ok &= hk_add_hook(api, g_base + 0x78a784u, RM_HOOK_AROUND, 0, hk_ui_on_end_hook,           "ui_on_end");
    ok &= hk_add_hook(api, g_base + 0x78b474u, RM_HOOK_AROUND, 0, hk_ui_open_change_menu_hook, "ui_open_change");
    ok &= hk_add_hook(api, g_base + 0x78b904u, RM_HOOK_AROUND, 0, hk_ui_update_change_menu_hook, "ui_update_change");
    ok &= hk_add_hook(api, g_base + 0x62616cu, RM_HOOK_AROUND, 0, hk_panel_update_rows_hook,   "panel_update_rows");

    if (api->event_add) {
        api->event_add(api, "host.frame", 0, hk_on_frame, NULL, &g_ev_frame);
    }

    g_ready = ok;
    hk_log(HK_LOG_INFO, "[housekeeper-skins] Relink v2.0.0 initialized (base=0x%08x ready=%u)",
           g_base, g_ready ? 1u : 0u);
    return ok ? 0 : -1;
}

RM_NATIVE_EXPORT void rmod_shutdown(void) {
    hk_destroy_preview_player();
    hk_skins_shutdown();
    hk_audio_shutdown();
    if (g_api && g_api->event_remove && g_ev_frame) {
        g_api->event_remove(g_api, g_ev_frame);
    }
    if (g_api && g_api->hook_remove) {
        for (int i = 0; i < g_hook_count; i++) {
            g_api->hook_remove(g_api, g_hook_handles[i]);
        }
    }
    g_hook_count = 0;
    g_ev_frame = 0;
    hk_bridge_shutdown();
}
