#ifndef HK_HOUSEKEEPER_H
#define HK_HOUSEKEEPER_H

#include "hk_audio.h"
#include "hk_config.h"
#include "hk_skins.h"

#define HK_PREVIEW_SLOT 11u

#define HK_MOTION_CLAP  2206u
#define HK_MOTION_BOW   2201u
#define HK_MOTION_DANCE 2208u

#define HK_OFF_STAGE_BASE_PTR     0x18979f0u
#define HK_OFF_STAGE_TARGET_ARROW 0x1a4u
#define HK_OFF_STAGE_TARGET_LIST  0x1f8u
#define HK_OFF_STAGE_TARGET_IDX   0x2c0u
#define HK_OFF_STAGE_ARROW_HIDDEN 0x2c9u
#define HK_OFF_STAGE_ROOM_SERVICE 0x36cu

#define HK_MODEL_JOINT_ARRAY      0x494u
#define HK_MODEL_JOINT_MAP        0x498u
#define HK_DEFAULT_ARROW_Y        205.0f
#define HK_HEAD_ARROW_CLEARANCE   45.0f

#define HK_OFF_SPLAYER_PTR        0x1885b58u
#define HK_OFF_SPLAYER_LOCAL      0x1cu
#define HK_OFF_SPLAYER_LOCAL_PRM  0x1b5cu
#define HK_PLAYER_PARAM_SIZE      0x560u
#define HK_PARAM_WEAPON_TYPE      0x4d4u
#define HK_PARAM_GENDER           0x4d8u

#define HK_UNIT_ATTR_OFFSET       0x4u
#define HK_UNIT_POS_XYZ           0x40u
#define HK_PLAYER_MOTION_CTRL     0x4b0u
#define HK_UNIT_AREA_BYTE         0x1054u
#define HK_UNIT_ANGLE_XYZ         0xfe8u
#define HK_PLAYER_YAW             0x14a0u
#define HK_PLAYER_MOTION_SPEED    0x14b0u
#define HK_PLAYER_PARTS_ARRAY     0x2384u

#define HK_OFF_SET_GUEST_PARAM    0x2744f4u
#define HK_OFF_CREATE_GUEST       0x2763c4u
#define HK_OFF_DESTROY_PREVIEW    0x276910u
#define HK_OFF_GET_PREVIEW        0x276960u
#define HK_OFF_EQUIP_PART         0x2899fcu
#define HK_OFF_SET_MOTION         0x281998u
#define HK_OFF_SET_MOTION_CHG     0x281b4cu
#define HK_OFF_IS_MOTION_END      0x950bccu

enum { HK_PHASE_IDLE = 0, HK_PHASE_BOWING = 1, HK_PHASE_DANCING = 2 };

static int g_hk_desired_skin = -1;
static int g_hk_active_skin = -1;
static bool g_hk_force_rebuild = false;
static bool g_hk_skin_equipped = false;
static bool g_hk_interaction_active = false;
static int g_hk_phase = HK_PHASE_IDLE;
static u32 g_hk_phase_frames = 0;

static u32 g_hk_vanilla_npc = 0;
static bool g_hk_custom_active = false;
static u8 g_hk_active_parts_mask = 0;

static inline u32 hk_get_splayer(void) {
    return RD32(g_base + HK_OFF_SPLAYER_PTR);
}

static inline u32 hk_read_room_service_npc(void) {
    u32 stage = RD32(g_base + HK_OFF_STAGE_BASE_PTR);
    if (!hk_sane(stage)) return 0;
    return RD32(stage + HK_OFF_STAGE_ROOM_SERVICE);
}

static void hk_call_set_motion(u32 player, u32 motion_id, float blend, float start_frame) {
    if (!g_api || !g_api->guest_call_fp || !player) return;
    WRF(player + HK_PLAYER_MOTION_SPEED, 1.0f);
    u32 ints[2] = {player, motion_id};
    float floats[2] = {blend, start_frame};
    g_api->guest_call_fp(g_api, g_base + HK_OFF_SET_MOTION, ints, 2, floats, 2, NULL, 0, NULL, NULL, NULL);
}

static void hk_call_set_motion_if_changed(u32 player, u32 motion_id, float blend, float start_frame) {
    if (!g_api || !g_api->guest_call_fp || !player) return;
    WRF(player + HK_PLAYER_MOTION_SPEED, 1.0f);
    u32 ints[2] = {player, motion_id};
    float floats[2] = {blend, start_frame};
    g_api->guest_call_fp(g_api, g_base + HK_OFF_SET_MOTION_CHG, ints, 2, floats, 2, NULL, 0, NULL, NULL, NULL);
}

static u32 hk_is_motion_end(u32 player) {
    if (!player) return 0;
    return GCALL1(g_base + HK_OFF_IS_MOTION_END, player + HK_PLAYER_MOTION_CTRL);
}

static u32 hk_player_vt_get_u32(u32 player, u32 vt_off) {
    u32 vt = RD32(player);
    if (!hk_sane(vt)) return 0;
    u32 fn = RD32(vt + vt_off);
    if (!fn) return 0;
    return GCALL1(fn, player);
}

static void hk_player_vt_set_u32(u32 player, u32 vt_off, u32 arg) {
    u32 vt = RD32(player);
    if (!hk_sane(vt)) return;
    u32 fn = RD32(vt + vt_off);
    if (!fn) return;
    GCALL2(fn, player, arg);
}

static void hk_sync_stage_area(u32 player) {
    u32 sp = hk_get_splayer();
    if (!hk_sane(sp)) return;
    u32 local = RD32(sp + HK_OFF_SPLAYER_LOCAL);
    if (!hk_sane(local)) return;
    u32 want_stage = hk_player_vt_get_u32(local, 0x9cu);
    u8 want_area = RD8(local + HK_UNIT_AREA_BYTE);
    if (hk_player_vt_get_u32(player, 0x9cu) != want_stage) {
        hk_player_vt_set_u32(player, 0xa0u, want_stage);
    }
    if (RD8(player + HK_UNIT_AREA_BYTE) != want_area) {
        hk_player_vt_set_u32(player, 0xa4u, (u32)want_area);
    }
}

static void hk_sync_transform(u32 player, u32 npc) {
    WR32(player + HK_UNIT_POS_XYZ + 0, RD32(npc + HK_UNIT_POS_XYZ + 0));
    WR32(player + HK_UNIT_POS_XYZ + 4, RD32(npc + HK_UNIT_POS_XYZ + 4));
    WR32(player + HK_UNIT_POS_XYZ + 8, RD32(npc + HK_UNIT_POS_XYZ + 8));
    WR32(player + HK_UNIT_ANGLE_XYZ + 0, RD32(npc + HK_UNIT_ANGLE_XYZ + 0));
    WR32(player + HK_UNIT_ANGLE_XYZ + 4, RD32(npc + HK_UNIT_ANGLE_XYZ + 4));
    WR32(player + HK_UNIT_ANGLE_XYZ + 8, RD32(npc + HK_UNIT_ANGLE_XYZ + 8));
    WR32(player + HK_PLAYER_YAW, RD32(npc + HK_UNIT_ANGLE_XYZ + 4));
}

static void hk_refresh_target_arrow_if_needed(u32 npc) {
    u32 stage = RD32(g_base + HK_OFF_STAGE_BASE_PTR);
    if (!hk_sane(stage) || RD8(stage + HK_OFF_STAGE_ARROW_HIDDEN) != 0) return;
    s16 idx = (s16)RD16(stage + HK_OFF_STAGE_TARGET_IDX);
    if (idx >= 0 && idx < 10) {
        u32 target_npc = RD32(stage + HK_OFF_STAGE_TARGET_LIST + (u32)idx * 0x14u);
        if (target_npc == npc) {
            u32 eff = RD32(stage + HK_OFF_STAGE_TARGET_ARROW);
            if (hk_sane(eff)) {
                u32 vt = RD32(eff);
                u32 kill_fn = hk_sane(vt) ? RD32(vt + 0x40u) : 0;
                if (kill_fn) GCALL1(kill_fn, eff);
                WR32(stage + HK_OFF_STAGE_TARGET_ARROW, 0);
            }
            WR16(stage + HK_OFF_STAGE_TARGET_IDX, (u16)0xffffu);
        }
    }
}

static void hk_destroy_preview_player(void) {
    u32 sp = hk_get_splayer();
    if (hk_sane(sp)) {
        GCALL2(g_base + HK_OFF_DESTROY_PREVIEW, sp, HK_PREVIEW_SLOT);
    }
    g_hk_preview_ptr = 0;
    g_hk_active_parts_mask = 0;
    hk_skins_clear_bindings();
}

static void hk_spawn_preview_player(u32 skin_idx, u32 npc) {
    if (skin_idx >= g_hk_skin_count || !g_arena) return;
    const HkSkinEntry *skin = &g_hk_skins[skin_idx];
    u32 sp = hk_get_splayer();
    if (!hk_sane(sp)) return;

    u32 existing = GCALL2(g_base + HK_OFF_GET_PREVIEW, sp, HK_PREVIEW_SLOT);
    if (existing) hk_destroy_preview_player();

    u8 param[HK_PLAYER_PARAM_SIZE];
    if (RD_BYTES(sp + HK_OFF_SPLAYER_LOCAL_PRM, param, (int)HK_PLAYER_PARAM_SIZE) != 0) return;
    param[HK_PARAM_GENDER] = skin->gender;
    if (param[HK_PARAM_WEAPON_TYPE] == 0xf) {
        param[HK_PARAM_WEAPON_TYPE] = 0;
    }
    WR_BYTES(GA_GUEST_PARAM, param, (int)HK_PLAYER_PARAM_SIZE);

    GCALL3(g_base + HK_OFF_SET_GUEST_PARAM, sp, HK_PREVIEW_SLOT, GA_GUEST_PARAM);
    u32 player = GCALL2(g_base + HK_OFF_CREATE_GUEST, sp, HK_PREVIEW_SLOT);
    if (!player) {
        hk_log(HK_LOG_WARN, "[housekeeper-skins] createGuestHunter(slot=11) returned null");
        return;
    }

    WR32(player + HK_UNIT_POS_XYZ + 12u, 0);
    hk_sync_stage_area(player);
    hk_sync_transform(player, npc);

    hk_skins_prepare_binding(skin_idx);
    g_hk_active_parts_mask = skin->parts_mask;
    g_hk_preview_ptr = player;
    g_hk_skin_equipped = false;
    g_hk_phase_frames = 0;

    hk_log(HK_LOG_INFO,
           "[housekeeper-skins] spawned guest hunter 0x%08x skin=[%u] '%s' area=%u npc_area=%u pos=(%.2f,%.2f,%.2f)",
           player, skin_idx, skin->display_name,
           RD8(player + HK_UNIT_AREA_BYTE), RD8(npc + HK_UNIT_AREA_BYTE),
           RDF(player + HK_UNIT_POS_XYZ), RDF(player + HK_UNIT_POS_XYZ + 4), RDF(player + HK_UNIT_POS_XYZ + 8));
}

static void hk_init_from_config(void) {
    hk_cfg_load();
    int idx = hk_skins_find_by_key(g_cfg_skin_key);
    g_hk_desired_skin = idx;
    g_hk_force_rebuild = (idx >= 0);
    g_hk_custom_active = (idx >= 0);
    hk_log(HK_LOG_INFO, "[housekeeper-skins] init desired_skin=%d", idx);
}

static void hk_select_custom_skin(u32 skin_idx) {
    if (skin_idx >= g_hk_skin_count) return;
    const HkSkinEntry *s = &g_hk_skins[skin_idx];
    hk_cfg_save(s->key);
    g_hk_desired_skin = (int)skin_idx;
    g_hk_force_rebuild = true;
    g_hk_custom_active = true;
    hk_log(HK_LOG_INFO, "[housekeeper-skins] switched housekeeper skin -> [%u] '%s'",
           skin_idx, s->display_name);
}

static void hk_select_vanilla_housekeeper(void) {
    hk_cfg_save(NULL);
    g_hk_desired_skin = -1;
    g_hk_force_rebuild = true;
    g_hk_custom_active = false;
    if (g_hk_vanilla_npc) hk_refresh_target_arrow_if_needed(g_hk_vanilla_npc);
    hk_log(HK_LOG_INFO, "[housekeeper-skins] switched back to vanilla housekeeper");
}

static void hk_on_interaction_start(u8 npc_state) {
    if (g_hk_interaction_active) return;
    g_hk_interaction_active = true;
    if (g_hk_desired_skin >= 0) {
        g_hk_phase = HK_PHASE_BOWING;
        g_hk_phase_frames = 0;
        if (g_hk_skin_equipped && g_hk_preview_ptr && RD8(g_hk_preview_ptr + HK_UNIT_ATTR_OFFSET) >= 1) {
            hk_call_set_motion(g_hk_preview_ptr, HK_MOTION_BOW, 6.0f, 0.0f);
        }
        hk_log(HK_LOG_INFO, "[housekeeper-skins] interaction_start (npc_state=%u)", npc_state);
        hk_audio_play(HK_VOICE_ENTER);
    }
}

static void hk_on_interaction_end(u8 npc_state) {
    if (!g_hk_interaction_active) return;
    g_hk_interaction_active = false;
    if (g_hk_desired_skin >= 0) {
        g_hk_phase = HK_PHASE_IDLE;
        g_hk_phase_frames = 0;
        if (g_hk_skin_equipped && g_hk_preview_ptr && RD8(g_hk_preview_ptr + HK_UNIT_ATTR_OFFSET) >= 1) {
            hk_call_set_motion(g_hk_preview_ptr, HK_MOTION_CLAP, 6.0f, 0.0f);
        }
        hk_log(HK_LOG_INFO, "[housekeeper-skins] interaction_end (npc_state=%u)", npc_state);
        hk_audio_play(HK_VOICE_EXIT);
    }
}

static void hk_housekeeper_tick(void) {
    u32 npc = hk_read_room_service_npc();
    g_hk_vanilla_npc = npc;
    if (!npc) {
        if (g_hk_preview_ptr || g_hk_active_skin >= 0) {
            g_hk_active_skin = -1;
            g_hk_skin_equipped = false;
            g_hk_interaction_active = false;
            g_hk_phase = HK_PHASE_IDLE;
            g_hk_phase_frames = 0;
            hk_destroy_preview_player();
        }
        return;
    }

    u8 npc_state = RD8(npc + HK_UNIT_ATTR_OFFSET);
    if ((npc_state == 2 || npc_state == 3) && !g_hk_interaction_active) {
        hk_on_interaction_start(npc_state);
    } else if ((npc_state == 1 || npc_state == 4) && g_hk_interaction_active) {
        hk_on_interaction_end(npc_state);
    }

    if (g_hk_force_rebuild || g_hk_desired_skin != g_hk_active_skin) {
        g_hk_force_rebuild = false;
        g_hk_skin_equipped = false;
        g_hk_active_skin = g_hk_desired_skin;
        if (g_hk_active_skin < 0) {
            g_hk_phase = HK_PHASE_IDLE;
            g_hk_phase_frames = 0;
        } else if (g_hk_interaction_active) {
            g_hk_phase = HK_PHASE_DANCING;
            g_hk_phase_frames = 0;
        }
        hk_destroy_preview_player();
        if (g_hk_active_skin >= 0) {
            if (!g_hk_hle_ready) {
                // Defer spawn until HLE hooks are chained
                g_hk_force_rebuild = true;
                g_hk_active_skin = -1;
                return;
            }
            hk_spawn_preview_player((u32)g_hk_active_skin, npc);
        }
        return;
    }

    if (g_hk_active_skin >= 0) {
        u32 player = g_hk_preview_ptr;
        if (!player) {
            g_hk_skin_equipped = false;
            hk_spawn_preview_player((u32)g_hk_active_skin, npc);
            return;
        }
        hk_sync_stage_area(player);
        hk_sync_transform(player, npc);

        u32 ready = (hk_player_vt_get_u32(player, 0x88u) == 1u);
        if (!g_hk_skin_equipped) {
            if (ready && g_hk_hle_ready) {
                const HkSkinEntry *skin = &g_hk_skins[g_hk_active_skin];
                u32 rc[5] = {1, 1, 1, 1, 1};
                bool all_ok = true;
                for (u32 part = 0; part < 5u; part++) {
                    if (skin->parts_mask & (1u << part)) {
                        rc[part] = GCALL3(g_base + HK_OFF_EQUIP_PART, player, part, 1u);
                        if (!rc[part]) all_ok = false;
                    }
                }
                if (all_ok) {
                    g_hk_skin_equipped = true;
                    g_hk_phase_frames = 0;
                    hk_log(HK_LOG_INFO,
                           "[housekeeper-skins] equipped custom skin [%d] parts_mask=0x%x rc=[%u,%u,%u,%u,%u]",
                           g_hk_active_skin, skin->parts_mask, rc[0], rc[1], rc[2], rc[3], rc[4]);
                    hk_refresh_target_arrow_if_needed(npc);
                }
            }
            return;
        }

        u8 mstate = RD8(player + HK_UNIT_ATTR_OFFSET);
        if (!ready || mstate < 1) return;

        g_hk_phase_frames++;
        if (g_hk_phase == HK_PHASE_IDLE) {
            if (g_hk_phase_frames == 1u) hk_call_set_motion(player, HK_MOTION_CLAP, 6.0f, 0.0f);
            else hk_call_set_motion_if_changed(player, HK_MOTION_CLAP, 6.0f, 0.0f);
        } else if (g_hk_phase == HK_PHASE_BOWING) {
            if (g_hk_phase_frames == 1u) {
                hk_call_set_motion(player, HK_MOTION_BOW, 6.0f, 0.0f);
            } else if (g_hk_phase_frames >= 8u && hk_is_motion_end(player) != 0) {
                g_hk_phase = HK_PHASE_DANCING;
                g_hk_phase_frames = 0;
                hk_log(HK_LOG_INFO, "[housekeeper-skins] motion: Bowing -> Dancing (2208)");
                hk_call_set_motion(player, HK_MOTION_DANCE, 6.0f, 0.0f);
            }
        } else {
            if (g_hk_phase_frames == 1u) hk_call_set_motion(player, HK_MOTION_DANCE, 6.0f, 0.0f);
            else hk_call_set_motion_if_changed(player, HK_MOTION_DANCE, 6.0f, 0.0f);
        }
    }
}

static float hk_compute_custom_arrow_y(u32 npc) {
    u32 player = g_hk_preview_ptr;
    if (player) {
        u32 joint_map = RD32(player + HK_MODEL_JOINT_MAP);
        u32 joint_arr = RD32(player + HK_MODEL_JOINT_ARRAY);
        if (hk_sane(joint_map) && hk_sane(joint_arr)) {
            u8 head_idx = RD8(joint_map + 4u);
            if (head_idx != 0xff) {
                float head_y = RDF(joint_arr + (u32)head_idx * 0xa0u + 0x44u);
                float npc_y = RDF(npc + HK_UNIT_POS_XYZ + 4u);
                float rel_y = head_y - npc_y;
                if (rel_y >= 60.0f && rel_y <= 260.0f) {
                    return rel_y + HK_HEAD_ARROW_CLEARANCE;
                }
            }
        }
    }
    return HK_DEFAULT_ARROW_Y;
}

static void hk_model_draw_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    if (g_hk_custom_active) {
        u32 unit = hk_call_arg(call, 0);
        if (g_hk_vanilla_npc && unit == g_hk_vanilla_npc) {
            hk_call_skip(call, 0);
            return;
        }
        if (g_hk_preview_ptr) {
            u32 pa = g_hk_preview_ptr + HK_PLAYER_PARTS_ARRAY;
            if (unit == RD32(pa + 7u * 4u) || unit == RD32(pa + 8u * 4u)) {
                hk_call_skip(call, 0);
                return;
            }
            if ((g_hk_active_parts_mask & (1u << 4)) != 0 &&
                (unit == RD32(pa + 5u * 4u) || unit == RD32(pa + 6u * 4u))) {
                hk_call_skip(call, 0);
                return;
            }
        }
    }
    hk_call_next(call);
}

static void hk_sound_unit_se_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    if (g_hk_custom_active && g_hk_vanilla_npc) {
        u32 unit = hk_call_arg(call, 3);
        if (unit == g_hk_vanilla_npc) {
            u32 stype = hk_call_arg(call, 1);
            u32 se_id = hk_call_arg(call, 2);
            hk_log(HK_LOG_INFO, "[housekeeper-skins] suppressed vanilla housekeeper sound type=%u id=0x%x",
                   stype, se_id);
            hk_call_skip(call, 0);
            return;
        }
    }
    hk_call_next(call);
}

static void hk_target_arrow_offset_hook(RmCallHandle *call, const RmHostApi *api, void *user) {
    (void)api;
    (void)user;
    u32 out_vec3 = hk_call_arg(call, 0);
    u32 npc = hk_call_arg(call, 1);
    hk_call_next(call);
    if (g_hk_custom_active && out_vec3 && npc && npc == g_hk_vanilla_npc) {
        WRF(out_vec3 + 4u, hk_compute_custom_arrow_y(npc));
    }
}

#endif
