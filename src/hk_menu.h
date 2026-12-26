#ifndef HK_MENU_H
#define HK_MENU_H

#include "hk_housekeeper.h"

#define HK_PAGE_SIZE       7u
#define HK_MAX_TOTAL_ITEMS 266u

static const u32 HK_ROW_IDS[HK_PAGE_SIZE] = {3, 4, 5, 6, 9, 10, 11};
static const u32 HK_GMD_IDS[7] = {0x9, 0x1b, 0x61, 0x63, 0x68, 0x1f, 0x4d};

#define HK_OFF_SPAD_PTR            0x188c670u
#define HK_SPAD_BTNS_OFF           0x6bfcu
#define HK_SPAD_BTNS_REP_OFF       0x6c34u
#define HK_BTN_RIGHT               0x20u
#define HK_BTN_LEFT                0x80u
#define HK_BTN_CONFIRM             0x2000u

#define HK_OFF_STAGE_ROOM_TYPE     0x470u
#define HK_OFF_SFADE_PTR           0x188ca48u
#define HK_OFF_FADE_SPEED_RO       0x15a06f0u

#define HK_OFF_CLIST_INIT          0x54edecu
#define HK_OFF_FADE_IN             0x3f8534u
#define HK_OFF_IS_FADING           0x3f85fcu
#define HK_OFF_PLAY_SE             0x54f260u
#define HK_OFF_GET_PANEL           0x65cbe8u
#define HK_PANEL_SLOT_CHANGE       5u

#define HK_OFF_GUI_SET_TEXT        0x547564u
#define HK_OFF_GUI_SHOW_ELEM       0x545630u
#define HK_OFF_PANEL_SET_GMD       0x56fc58u
#define HK_OFF_PANEL_SET_VISIBLE   0x56e530u
#define HK_OFF_PANEL_SET_COLOR     0x56e6fcu
#define HK_OFF_PANEL_SET_BOX_COUNT 0x5c5500u
#define HK_OFF_CALC_COLOR          0x550354u

#define HK_OFF_RES_LOAD_ID         0x152960u
#define HK_OFF_UIOPAGE_VTABLE      0x1773efcu
#define HK_OFF_UIOPAGE_DTI_PTR     0x183f23cu
#define HK_OFF_UIOPAGE_PARAM_CTOR  0x60097cu
#define HK_OFF_UIOPAGE_UPDATE      0x600ec8u
#define HK_OFF_PANEL_CREATE_CHILD  0x56dd44u
#define HK_OFF_PARAM_DTOR          0x570710u
#define HK_OFF_GUI_OBJ_BIND        0xa38828u
#define HK_OFF_GUI_OBJ_INIT        0xa3896cu
#define HK_OFF_GUI_SET_X           0x545a40u
#define HK_OFF_GUI_SET_Y           0x545ac0u

// Right-aligned coordinates matching Native-Transmog.nro
static const float HK_PAGE_XS[3] = {212.0f, 164.0f, 260.0f};
static const float HK_PAGE_Y = 22.0f;

#define HK_UI_UNLOCKED_ARRAY       0x4eu
#define HK_UI_WAIT_TIMER           0x55u
#define HK_UI_DIALOG_RESULT        0x57u
#define HK_UI_CHANGE_STATE         0x58u
#define HK_UI_LIST_CTRL            0xacu
#define HK_UI_LIST_CURSOR          0xb9u
#define HK_PANEL_GUI_PTR           0x24u
#define HK_PANEL_ITEM_COUNT        0xa0u

typedef struct {
    u8 is_skin;
    u32 id;
} HkMenuItem;

static bool g_menu_active = false;
static HkMenuItem g_menu_items[HK_MAX_TOTAL_ITEMS];
static u32 g_menu_total = 0;
static u32 g_menu_vanilla_count = 0;
static u32 g_menu_page = 0;
static u32 g_menu_page_count = 1;
static u32 g_menu_cursor = 0;
static bool g_menu_has_pending = false;
static HkMenuItem g_menu_pending;
static u32 g_menu_flash_dir = 0;
static u32 g_menu_flash_frames = 0;
static u32 g_menu_last_cursor = 0;
static u32 g_menu_last_list_ctrl = 0;
static u32 g_menu_de57_res = 0;

static u8 hk_current_vanilla_type(void) {
    u32 stage = RD32(g_base + HK_OFF_STAGE_BASE_PTR);
    if (!hk_sane(stage)) return 0;
    return RD8(stage + HK_OFF_STAGE_ROOM_TYPE);
}

static void hk_read_pad_mask(u32 *out_trig, u32 *out_dir) {
    u32 spad = RD32(g_base + HK_OFF_SPAD_PTR);
    if (!hk_sane(spad)) {
        *out_trig = 0;
        *out_dir = 0;
        return;
    }
    u32 trig = RD32(spad + HK_SPAD_BTNS_OFF);
    u32 rep = RD32(spad + HK_SPAD_BTNS_REP_OFF);
    *out_trig = trig;
    *out_dir = trig | rep;
}

static void hk_play_se(u32 cat, u32 se_id) {
    GCALL2(g_base + HK_OFF_PLAY_SE, cat, se_id);
}

static u32 hk_get_panel(u32 ui, u32 slot) {
    return GCALL2(g_base + HK_OFF_GET_PANEL, ui, slot);
}

static void hk_call_fade_in(u32 s_fade) {
    if (!g_api || !g_api->guest_call_fp || !s_fade) return;
    u32 ints[4] = {s_fade, 1u, 1u, 0u};
    float floats[1] = {RDF(g_base + HK_OFF_FADE_SPEED_RO)};
    g_api->guest_call_fp(g_api, g_base + HK_OFF_FADE_IN, ints, 4, floats, 1, NULL, 0, NULL, NULL, NULL);
}

static void hk_call_gui_set_f32(u32 fn_off, u32 gui, u32 elem_id, float val) {
    if (!g_api || !g_api->guest_call_fp || !gui) return;
    u32 ints[2] = {gui, elem_id};
    float floats[1] = {val};
    g_api->guest_call_fp(g_api, g_base + fn_off, ints, 2, floats, 1, NULL, 0, NULL, NULL, NULL);
}

static int hk_current_equipped_index(void) {
    if (g_hk_active_skin >= 0) {
        for (u32 i = 0; i < g_menu_total; i++) {
            if (g_menu_items[i].is_skin && g_menu_items[i].id == (u32)g_hk_active_skin) return (int)i;
        }
        return -1;
    }
    u8 cur_v = hk_current_vanilla_type();
    for (u32 i = 0; i < g_menu_total; i++) {
        if (!g_menu_items[i].is_skin && g_menu_items[i].id == (u32)cur_v) return (int)i;
    }
    return -1;
}

static bool hk_is_already_equipped(HkMenuItem item) {
    if (item.is_skin) {
        return g_hk_active_skin >= 0 && (u32)g_hk_active_skin == item.id;
    }
    return g_hk_active_skin < 0 && hk_current_vanilla_type() == (u8)item.id;
}

static u32 hk_page_len_for(u32 total, u32 page) {
    u32 start = page * HK_PAGE_SIZE;
    if (start >= total) return 1u;
    u32 rem = total - start;
    if (rem > HK_PAGE_SIZE) rem = HK_PAGE_SIZE;
    return rem ? rem : 1u;
}

static void hk_apply_page(u32 ui, u32 page, u32 cursor_in_page) {
    if (!g_menu_total) return;
    u32 pc = g_menu_page_count ? g_menu_page_count : 1u;
    u32 p = page % pc;
    u32 plen = hk_page_len_for(g_menu_total, p);
    u32 c = cursor_in_page < plen ? cursor_in_page : (plen - 1u);
    g_menu_page = p;
    g_menu_cursor = c;
    g_menu_last_cursor = c;

    GCALL4(g_base + HK_OFF_CLIST_INIT, ui + HK_UI_LIST_CTRL, plen, 1u, 0u);
    WR8(ui + HK_UI_LIST_CURSOR, (u8)c);

    u32 panel = hk_get_panel(ui, HK_PANEL_SLOT_CHANGE);
    if (hk_sane(panel)) {
        WR32(panel + HK_PANEL_ITEM_COUNT, plen);
        GCALL2(g_base + HK_OFF_PANEL_SET_BOX_COUNT, panel, plen);
    }
}

static void hk_ui_on_start_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    hk_call_next(call);
}

static void hk_ui_on_end_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    g_menu_last_list_ctrl = 0;
    g_menu_active = false;
    g_menu_has_pending = false;
    g_menu_flash_dir = 0;
    g_menu_flash_frames = 0;
    hk_call_next(call);
}

static void hk_ui_open_change_menu_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    u32 ui = hk_call_arg(call, 0);
    hk_call_next(call);
    hk_skins_ensure_scanned();

    g_menu_total = 0;
    for (u32 id = 0; id < 7u; id++) {
        if (RD8(ui + HK_UI_UNLOCKED_ARRAY + id) != 0) {
            g_menu_items[g_menu_total++] = (HkMenuItem){.is_skin = 0, .id = id};
        }
    }
    g_menu_vanilla_count = g_menu_total;

    for (u32 s = 0; s < g_hk_skin_count && g_menu_total < HK_MAX_TOTAL_ITEMS; s++) {
        g_menu_items[g_menu_total++] = (HkMenuItem){.is_skin = 1, .id = s};
    }
    if (!g_menu_total) return;

    int eq = hk_current_equipped_index();
    u32 eq_idx = eq >= 0 ? (u32)eq : 0u;
    u32 initial_page = eq_idx / HK_PAGE_SIZE;
    u32 initial_cur = eq_idx % HK_PAGE_SIZE;
    g_menu_page_count = (g_menu_total + HK_PAGE_SIZE - 1u) / HK_PAGE_SIZE;
    g_menu_last_list_ctrl = ui + HK_UI_LIST_CTRL;
    g_menu_active = true;
    g_menu_page = initial_page;
    g_menu_cursor = initial_cur;
    g_menu_has_pending = false;
    g_menu_flash_dir = 0;
    g_menu_flash_frames = 0;

    hk_apply_page(ui, initial_page, initial_cur);
    hk_log(HK_LOG_INFO,
           "[housekeeper-skins] opened change menu: vanilla=%u skins=%u total=%u pages=%u",
           g_menu_vanilla_count, g_menu_total - g_menu_vanilla_count, g_menu_total, g_menu_page_count);
}

static void hk_ui_update_change_menu_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    if (!g_menu_active) {
        hk_call_next(call);
        return;
    }

    u32 ui = hk_call_arg(call, 0);
    g_menu_last_list_ctrl = ui + HK_UI_LIST_CTRL;
    u32 state = RD32(ui + HK_UI_CHANGE_STATE);

    if (state == 0u) {
        u32 trig = 0, dir = 0;
        hk_read_pad_mask(&trig, &dir);
        u32 cur = RD8(ui + HK_UI_LIST_CURSOR);
        g_menu_cursor = cur;

        if (trig & HK_BTN_CONFIRM) {
            u32 gidx = g_menu_page * HK_PAGE_SIZE + cur;
            if (gidx < g_menu_total) {
                HkMenuItem choice = g_menu_items[gidx];
                if (hk_is_already_equipped(choice)) {
                    hk_play_se(0u, 3u);
                    hk_call_skip(call, 1u);
                    return;
                }
                g_menu_pending = choice;
                g_menu_has_pending = true;
                WR8(ui + HK_UI_DIALOG_RESULT, 0u);
                WR32(ui + HK_UI_CHANGE_STATE, 1u);
                hk_play_se(0u, 1u);
                hk_call_skip(call, 1u);
                return;
            }
        }

        if (g_menu_page_count > 1u) {
            if (dir & HK_BTN_LEFT) {
                u32 np = (g_menu_page + g_menu_page_count - 1u) % g_menu_page_count;
                g_menu_flash_dir = 4u;
                g_menu_flash_frames = 10u;
                hk_apply_page(ui, np, cur);
                hk_play_se(0u, 7u);
                hk_call_skip(call, 1u);
                return;
            }
            if (dir & HK_BTN_RIGHT) {
                u32 np = (g_menu_page + 1u) % g_menu_page_count;
                g_menu_flash_dir = 8u;
                g_menu_flash_frames = 10u;
                hk_apply_page(ui, np, cur);
                hk_play_se(0u, 7u);
                hk_call_skip(call, 1u);
                return;
            }
        }

        hk_call_next(call);
        u32 next_cur = RD8(ui + HK_UI_LIST_CURSOR);
        g_menu_last_cursor = next_cur;
        g_menu_cursor = next_cur;
        if (hk_call_result(call) == 0u) {
            g_menu_active = false;
            g_menu_has_pending = false;
        }
        return;
    }

    if (state == 1u) {
        hk_call_next(call);
        if (RD32(ui + HK_UI_CHANGE_STATE) == 0u) {
            g_menu_has_pending = false;
        }
        return;
    }

    if (state == 2u) {
        u32 s_fade = RD32(g_base + HK_OFF_SFADE_PTR);
        if (hk_sane(s_fade) && GCALL1(g_base + HK_OFF_IS_FADING, s_fade) != 0u) {
            hk_call_next(call);
            return;
        }
        if (g_menu_has_pending) {
            HkMenuItem choice = g_menu_pending;
            g_menu_has_pending = false;
            if (choice.is_skin) {
                hk_select_custom_skin(choice.id);
                if (hk_sane(s_fade)) hk_call_fade_in(s_fade);
                WR8(ui + HK_UI_WAIT_TIMER, 0u);
                WR32(ui + HK_UI_CHANGE_STATE, 5u);
                hk_call_skip(call, 1u);
                return;
            } else {
                hk_select_vanilla_housekeeper();
                if ((u8)choice.id == hk_current_vanilla_type()) {
                    if (hk_sane(s_fade)) hk_call_fade_in(s_fade);
                    WR8(ui + HK_UI_WAIT_TIMER, 0u);
                    WR32(ui + HK_UI_CHANGE_STATE, 5u);
                    hk_call_skip(call, 1u);
                    return;
                }
                for (u32 i = 0; i < g_menu_vanilla_count; i++) {
                    if (!g_menu_items[i].is_skin && g_menu_items[i].id == choice.id) {
                        WR8(ui + HK_UI_LIST_CURSOR, (u8)i);
                        break;
                    }
                }
            }
        }
        hk_call_next(call);
        return;
    }

    hk_call_next(call);
    if (hk_call_result(call) == 0u) {
        g_menu_active = false;
        g_menu_has_pending = false;
    }
}

static void hk_update_native_page_widget(u32 panel, u32 page, u32 page_count, u32 flash_dir) {
    if (!g_arena || !hk_sane(panel)) return;
    u32 fake_ptr = GA_FAKE_LIST_CTRL;
    u32 uiopage_vt = g_base + HK_OFF_UIOPAGE_VTABLE;

    u32 page_panel = 0;
    u32 child = RD32(panel + 0x0cu);
    for (int guard = 0; guard < 64 && hk_sane(child); guard++) {
        if (RD32(child) == uiopage_vt && RD32(child + 0x7cu) == fake_ptr) {
            page_panel = child;
            break;
        }
        child = RD32(child + 0x10u);
    }

    if (g_menu_last_list_ctrl) {
        u8 buf[0x24];
        if (RD_BYTES(g_menu_last_list_ctrl, buf, 0x24) == 0) {
            WR_BYTES(fake_ptr, buf, 0x24);
        }
    } else if (RD32(fake_ptr) == 0u) {
        return;
    }

    u32 gui = RD32(panel + HK_PANEL_GUI_PTR);
    if (!hk_sane(gui)) return;

    if (!page_panel) {
        if (page_count <= 1u) return;
        if (!g_menu_de57_res) {
            g_menu_de57_res = GCALL2(g_base + HK_OFF_RES_LOAD_ID, 0u, 0xde57u);
            if (!g_menu_de57_res) return;
        }

        u8 z[0x80];
        memset(z, 0, sizeof(z));
        WR_BYTES(GA_UIOPAGE_PARAM, z, 0x70);
        GCALL1(g_base + HK_OFF_UIOPAGE_PARAM_CTOR, GA_UIOPAGE_PARAM);
        WR32(GA_UIOPAGE_PARAM + 0x08u, gui);
        WR32(GA_UIOPAGE_PARAM + 0x64u, 6u);
        WR32(GA_UIOPAGE_PARAM + 0x68u, RD32(panel + 0x28u));

        u32 dti = RD32(g_base + HK_OFF_UIOPAGE_DTI_PTR);
        page_panel = GCALL4(g_base + HK_OFF_PANEL_CREATE_CHILD, panel, dti, GA_UIOPAGE_PARAM, 0u);
        GCALL1(g_base + HK_OFF_PARAM_DTOR, GA_UIOPAGE_PARAM);
        if (!hk_sane(page_panel)) return;

        WR32(page_panel + 0x7cu, fake_ptr);

        u32 elem_ids[3] = {
            RD32(page_panel + 0x58u),
            RD32(page_panel + 0x5cu),
            RD32(page_panel + 0x60u),
        };
        u32 limit = RD32(gui + 0x298u);
        for (u32 i = 0; i < 3u; i++) {
            u32 eid = elem_ids[i];
            u32 table = (eid < limit) ? RD32(gui + 0xf8u) : RD32(gui + 0x294u);
            u32 idx = (eid < limit) ? eid : (eid - limit);
            if (!hk_sane(table)) { WR8(page_panel + 0x18u, 0); return; }
            u32 obj = RD32(table + idx * 4u);
            if (!hk_sane(obj)) { WR8(page_panel + 0x18u, 0); return; }
            u32 saved_id = RD32(obj + 0xd4u);
            GCALL2(g_base + HK_OFF_GUI_OBJ_BIND, obj, 0xffffffffu);
            WR32(obj + 0x70u, g_menu_de57_res);
            GCALL2(g_base + HK_OFF_GUI_OBJ_BIND, obj, saved_id);
            if (!RD32(obj + 0xd8u) || !RD32(obj + 0xdcu)) {
                WR8(page_panel + 0x18u, 0);
                return;
            }
            u32 ovt = RD32(obj);
            u32 init_fn = hk_sane(ovt) ? RD32(ovt + 0x20u) : 0;
            if (init_fn) GCALL1(init_fn, obj);
            GCALL2(g_base + HK_OFF_GUI_OBJ_INIT, obj, 1u);
            hk_call_gui_set_f32(HK_OFF_GUI_SET_X, gui, eid, HK_PAGE_XS[i]);
            hk_call_gui_set_f32(HK_OFF_GUI_SET_Y, gui, eid, HK_PAGE_Y);
        }
    }

    if (hk_sane(page_panel) && RD8(page_panel + 0x18u) != 0) {
        WR32(fake_ptr + 0x04u, page_count > 1u ? 0u : 1u);
        WR32(fake_ptr + 0x08u, flash_dir);
        WR8(fake_ptr + 0x0cu, 1u);
        WR16(fake_ptr + 0x10u, (u16)page);
        WR16(fake_ptr + 0x12u, (u16)page_count);
        GCALL1(g_base + HK_OFF_UIOPAGE_UPDATE, page_panel);

        float arrow_y = (page_count > 1u) ? HK_PAGE_Y : -1024.0f;
        hk_call_gui_set_f32(HK_OFF_GUI_SET_Y, gui, RD32(page_panel + 0x5cu), arrow_y);
        hk_call_gui_set_f32(HK_OFF_GUI_SET_Y, gui, RD32(page_panel + 0x60u), arrow_y);
    }
}

static void hk_panel_update_rows_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    u32 panel = hk_call_arg(call, 0);
    hk_call_next(call);
    if (!g_menu_active || !hk_sane(panel)) return;

    u32 flash_dir = 0;
    if (g_menu_flash_frames > 0u) {
        g_menu_flash_frames--;
        flash_dir = g_menu_flash_dir;
    }
    hk_update_native_page_widget(panel, g_menu_page, g_menu_page_count, flash_dir);

    u32 page_start = g_menu_page * HK_PAGE_SIZE;
    u32 page_len = hk_page_len_for(g_menu_total, g_menu_page);
    int eq_global = hk_current_equipped_index();
    u32 cursor = g_menu_last_cursor < page_len ? g_menu_last_cursor : (page_len - 1u);
    u32 gui = RD32(panel + HK_PANEL_GUI_PTR);

    for (u32 row = 0; row < HK_PAGE_SIZE; row++) {
        u32 row_id = HK_ROW_IDS[row];
        u32 gidx = page_start + row;
        if (row < page_len && gidx < g_menu_total) {
            HkMenuItem item = g_menu_items[gidx];
            if (!item.is_skin) {
                u32 gmd_id = (item.id < 7u) ? HK_GMD_IDS[item.id] : 0x9u;
                GCALL6(g_base + HK_OFF_PANEL_SET_GMD, panel, row_id, 1u, 0u, 0x14u, gmd_id);
            } else if (hk_sane(gui) && item.id < g_hk_skin_count && g_arena) {
                const char *nm = g_hk_skins[item.id].display_name;
                u32 nlen = (u32)strlen(nm);
                if (nlen > 127u) nlen = 127u;
                u32 dst = GA_ROW_STR(row);
                WR_BYTES(dst, nm, (int)nlen);
                WR8(dst + nlen, 0u);
                GCALL4(g_base + HK_OFF_GUI_SET_TEXT, gui, row_id, 1u, dst);
                GCALL4(g_base + HK_OFF_GUI_SHOW_ELEM, gui, row_id, 1u, 1u);
            }
            u32 is_eq = (eq_global >= 0 && (u32)eq_global == gidx) ? 1u : 0u;
            u32 is_sel = (cursor == row) ? 1u : 0u;
            u32 color = GCALL4(g_base + HK_OFF_CALC_COLOR, is_eq ? 0u : 1u, is_sel, 0u, 0u);
            GCALL4(g_base + HK_OFF_PANEL_SET_COLOR, panel, row_id, 1u, color);
        } else {
            GCALL4(g_base + HK_OFF_PANEL_SET_VISIBLE, panel, row_id, 1u, 0u);
        }
    }
}

#endif
