use alloc::format;
use alloc::string::String;
use core::arch::asm;
use core::ffi::{c_char, c_void};
use core::sync::atomic::{AtomicBool, AtomicI32, AtomicU8, AtomicUsize, Ordering};

use crate::audio::{self, VoiceKind};
use crate::config;
use crate::skins::{self, BUILTIN_BASE_MODEL_ID, MAX_BUILTINS, PART_CSTRS, PART_NAMES};
use crate::sync::SpinLock;

const PREVIEW_SLOT: u32 = 11;

const MOTION_CLAP: u32 = 2206; // 拍手 (lco_2[206])
const MOTION_BOW: u32 = 2201; // 行礼 (lco_2[201])
const MOTION_DANCE: u32 = 2208; // 跳舞 (lco_2[208])

const OFF_STAGE_BASE_PTR: usize = 0x18979f0;
const OFF_STAGE_TARGET_ARROW: usize = 0x1a4;
const OFF_STAGE_TARGET_LIST: usize = 0x1f8;
const OFF_STAGE_TARGET_IDX: usize = 0x2c0;
const OFF_STAGE_ARROW_HIDDEN: usize = 0x2c9;
const OFF_STAGE_ROOM_SERVICE: usize = 0x36c;

const MODEL_JOINT_ARRAY: usize = 0x494;
const MODEL_JOINT_MAP: usize = 0x498;
const DEFAULT_CUSTOM_ARROW_Y: f32 = 205.0;
const HEAD_ARROW_CLEARANCE: f32 = 45.0;

const OFF_SPLAYER_LOCAL_PLAYER: usize = 0x1c;
const OFF_SPLAYER_LOCAL_PARAM: usize = 0x1b5c;
const PLAYER_PARAM_SIZE: usize = 0x560;
const PARAM_WEAPON_TYPE: usize = 0x4d4;
const PARAM_GENDER: usize = 0x4d8;

const UNIT_ATTR_OFFSET: usize = 0x4;
const UNIT_POS_XYZ: usize = 0x40; // 3x f32 world position on cUnit
const PLAYER_MOTION_CTRL: usize = 0x4b0;
const UNIT_AREA_BYTE: usize = 0x1054;
const UNIT_ANGLE_XYZ: usize = 0xfe8; // 3x f32 Euler angles
const PLAYER_YAW: usize = 0x14a0; // f32
const PLAYER_MOTION_SPEED: usize = 0x14b0; // f32
const PLAYER_PARTS_ARRAY: usize = 0x2384; // [*mut u8; 9]

const OFF_MT_STRING_FORMAT: usize = 0x7c8ce0;
const OFF_SET_GUEST_PARAM: usize = 0x2744f4;
const OFF_CREATE_GUEST_HUNTER: usize = 0x2763c4;
const OFF_DESTROY_PREVIEW: usize = 0x276910;
const OFF_GET_PREVIEW: usize = 0x276960;
const OFF_EQUIP_PART: usize = 0x2899fc;
const OFF_SET_MOTION: usize = 0x281998;
const OFF_SET_MOTION_IF_CHANGED: usize = 0x281b4c;
const OFF_IS_MOTION_END: usize = 0x950bcc;
const OFF_UNIT_SET_MODEL: usize = 0x3071f8;
const OFF_UNIT_SET_CHAIN: usize = 0x307238;
const OFF_UNIT_SET_CHAIN_COL: usize = 0x307278;
const OFF_RES_RELEASE: usize = 0x887660;

const PART_ARMOR_ID_OFFSET: usize = 0x137c;
const PART_ARMOR_ID_FALLBACK_OFFSET: usize = 0x1380;
const PLAYER_HAIR_EXTRA_RES_OFFSET: usize = 0x23a8;
const GOT_SRESOURCE: usize = 0x1839450;
const RES_CRC_MODEL: u32 = 0x58a1_5856;
const RES_CRC_CHAIN: u32 = 0x535d_969f;
const RES_CRC_CHAIN_COL: u32 = 0x0026_e7ff;
const RES_CRC_HELM_EXTRA: u32 = 0x66c8_9ed2;

#[derive(Copy, Clone, Eq, PartialEq)]
enum MotionPhase {
    Idle = 0,
    Bowing = 1,
    Dancing = 2,
}

static STATE_LOCK: SpinLock<HousekeeperState> = SpinLock::new(HousekeeperState {
    desired_skin: None,
    active_skin: None,
    force_rebuild: false,
    skin_equipped: false,
    interaction_active: false,
    phase: MotionPhase::Idle,
    phase_frames: 0,
});

struct HousekeeperState {
    desired_skin: Option<usize>,
    active_skin: Option<usize>,
    force_rebuild: bool,
    skin_equipped: bool,
    interaction_active: bool,
    phase: MotionPhase,
    phase_frames: u32,
}

static VANILLA_NPC_PTR: AtomicUsize = AtomicUsize::new(0);
static CUSTOM_ACTIVE_FLAG: AtomicBool = AtomicBool::new(false);
static PREVIEW_PLAYER_PTR: AtomicUsize = AtomicUsize::new(0);
static ACTIVE_SKIN_ID: AtomicI32 = AtomicI32::new(-1);
static ACTIVE_PARTS_MASK: AtomicU8 = AtomicU8::new(0);

#[inline]
fn text_base() -> usize {
    forge::mem::text_addr() as usize
}

pub fn active_skin_index() -> Option<usize> {
    let v = ACTIVE_SKIN_ID.load(Ordering::Acquire);
    if v >= 0 { Some(v as usize) } else { None }
}

pub fn init_from_config() {
    let cfg_idx = config::active_skin_index();
    let mut st = STATE_LOCK.lock();
    st.desired_skin = cfg_idx;
    st.force_rebuild = cfg_idx.is_some();
    ACTIVE_SKIN_ID.store(
        cfg_idx.map(|i| i as i32).unwrap_or(-1),
        Ordering::Release,
    );
    CUSTOM_ACTIVE_FLAG.store(cfg_idx.is_some(), Ordering::Release);
    log::info!("[housekeeper-skins] init desired_skin={:?}", cfg_idx);
}

pub fn select_custom_skin(skin_idx: usize) {
    if let Some(entry) = skins::get_clone(skin_idx) {
        config::set_active_skin(Some(&entry.folder_name));
        let mut st = STATE_LOCK.lock();
        st.desired_skin = Some(skin_idx);
        st.force_rebuild = true;
        ACTIVE_SKIN_ID.store(skin_idx as i32, Ordering::Release);
        CUSTOM_ACTIVE_FLAG.store(true, Ordering::Release);
        log::info!(
            "[housekeeper-skins] switched housekeeper skin -> [{}] '{}'",
            skin_idx,
            entry.display_name
        );
    }
}

pub fn select_vanilla_housekeeper() {
    config::set_active_skin(None);
    let mut st = STATE_LOCK.lock();
    st.desired_skin = None;
    st.force_rebuild = true;
    ACTIVE_SKIN_ID.store(-1, Ordering::Release);
    CUSTOM_ACTIVE_FLAG.store(false, Ordering::Release);
    drop(st);
    let npc = VANILLA_NPC_PTR.load(Ordering::Acquire) as *mut u8;
    if !npc.is_null() {
        unsafe { refresh_target_arrow_if_needed(npc) };
    }
    log::info!("[housekeeper-skins] switched back to vanilla housekeeper");
}

pub fn on_interaction_start(npc_state: u8) {
    let mut st = STATE_LOCK.lock();
    if st.interaction_active {
        return;
    }
    st.interaction_active = true;
    let custom = st.desired_skin.is_some();
    if custom {
        st.phase = MotionPhase::Bowing;
        st.phase_frames = 0;
        let equipped = st.skin_equipped;
        let player = PREVIEW_PLAYER_PTR.load(Ordering::Acquire) as *mut u8;
        if equipped && !player.is_null() && unsafe { *player.add(UNIT_ATTR_OFFSET) } >= 1 {
            unsafe {
                call_set_motion(player, MOTION_BOW, 6.0, 0.0);
            }
        }
        drop(st);
        log::info!(
            "[housekeeper-skins] interaction_start (npc_state={})",
            npc_state
        );
        audio::play_voice(VoiceKind::Enter);
    } else {
        drop(st);
    }
}

pub fn on_interaction_end(npc_state: u8) {
    let mut st = STATE_LOCK.lock();
    if !st.interaction_active {
        return;
    }
    st.interaction_active = false;
    let custom = st.desired_skin.is_some();
    if custom {
        st.phase = MotionPhase::Idle;
        st.phase_frames = 0;
        let equipped = st.skin_equipped;
        let player = PREVIEW_PLAYER_PTR.load(Ordering::Acquire) as *mut u8;
        if equipped && !player.is_null() && unsafe { *player.add(UNIT_ATTR_OFFSET) } >= 1 {
            unsafe {
                call_set_motion(player, MOTION_CLAP, 6.0, 0.0);
            }
        }
        drop(st);
        log::info!(
            "[housekeeper-skins] interaction_end (npc_state={})",
            npc_state
        );
        audio::play_voice(VoiceKind::Exit);
    } else {
        drop(st);
    }
}

pub fn tick() {
    let npc = unsafe { read_mp_room_service() };
    VANILLA_NPC_PTR.store(npc as usize, Ordering::Release);

    if npc.is_null() {
        // Left the room / stage without room service
        let mut st = STATE_LOCK.lock();
        let had_player = !PREVIEW_PLAYER_PTR.load(Ordering::Acquire).eq(&0);
        if had_player || st.active_skin.is_some() {
            st.active_skin = None;
            st.skin_equipped = false;
            st.interaction_active = false;
            st.phase = MotionPhase::Idle;
            st.phase_frames = 0;
            drop(st);
            unsafe { destroy_preview_player() };
        }
        return;
    }

    let npc_state = unsafe { *npc.add(UNIT_ATTR_OFFSET) };
    {
        let st = STATE_LOCK.lock();
        let active_talk = st.interaction_active;
        drop(st);
        if (npc_state == 2 || npc_state == 3) && !active_talk {
            on_interaction_start(npc_state);
        } else if (npc_state == 1 || npc_state == 4) && active_talk {
            on_interaction_end(npc_state);
        }
    }

    let mut st = STATE_LOCK.lock();
    if st.force_rebuild || st.desired_skin != st.active_skin {
        st.force_rebuild = false;
        st.skin_equipped = false;
        let desired = st.desired_skin;
        st.active_skin = desired;
        if desired.is_none() {
            st.phase = MotionPhase::Idle;
            st.phase_frames = 0;
        } else if st.interaction_active {
            // Switching skins mid-interaction starts in Dancing state once loaded
            st.phase = MotionPhase::Dancing;
            st.phase_frames = 0;
        }
        drop(st);
        unsafe { destroy_preview_player() };
        if let Some(idx) = desired {
            unsafe { spawn_preview_player(idx, npc) };
        }
        return;
    }

    if let Some(idx) = st.active_skin {
        let player = PREVIEW_PLAYER_PTR.load(Ordering::Acquire) as *mut u8;
        if player.is_null() {
            st.skin_equipped = false;
            drop(st);
            unsafe { spawn_preview_player(idx, npc) };
            return;
        }
        // Keep stage/area and transform synced with local player and vanilla NPC
        unsafe {
            sync_stage_area(player);
            sync_transform(player, npc);
        }

        let ready = unsafe { call_player_vtable_get_u32(player, 0x88) } == 1;
        if !st.skin_equipped {
            if ready {
                if let Some(skin) = skins::get_clone(idx) {
                    let equip_fn: extern "C" fn(*mut u8, u32, u32) -> u32 =
                        unsafe { core::mem::transmute(text_base() + OFF_EQUIP_PART) };
                    let armor_id = skin.model_id;
                    let mut rc = [0u32; 5];
                    let mut all_ok = true;
                    for part in 0..5u32 {
                        if (skin.parts_mask & (1 << part)) != 0 {
                            let r = equip_fn(player, part, armor_id);
                            rc[part as usize] = r;
                            if r == 0 {
                                all_ok = false;
                            }
                        } else {
                            rc[part as usize] = 1;
                        }
                    }
                    if all_ok {
                        st.skin_equipped = true;
                        st.phase_frames = 0;
                        log::info!(
                            "[housekeeper-skins] equipped custom skin [{}] parts_mask=0x{:x} rc={:?}",
                            idx,
                            skin.parts_mask,
                            rc
                        );
                        unsafe { refresh_target_arrow_if_needed(npc) };
                    }
                }
            }
            return;
        }

        let mstate = unsafe { *player.add(UNIT_ATTR_OFFSET) };
        if !ready || mstate < 1 {
            return;
        }

        st.phase_frames = st.phase_frames.saturating_add(1);
        match st.phase {
            MotionPhase::Idle => {
                if st.phase_frames == 1 {
                    unsafe {
                        call_set_motion(player, MOTION_CLAP, 6.0, 0.0);
                    }
                } else {
                    unsafe {
                        call_set_motion_if_changed(player, MOTION_CLAP, 6.0, 0.0);
                    }
                }
            }
            MotionPhase::Bowing => {
                if st.phase_frames == 1 {
                    unsafe {
                        call_set_motion(player, MOTION_BOW, 6.0, 0.0);
                    }
                } else if st.phase_frames >= 8 {
                    let ended = unsafe { is_motion_end(player) };
                    if ended != 0 {
                        st.phase = MotionPhase::Dancing;
                        st.phase_frames = 0;
                        log::info!("[housekeeper-skins] motion: Bowing -> Dancing (2208)");
                        unsafe {
                            call_set_motion(player, MOTION_DANCE, 6.0, 0.0);
                        }
                    }
                }
            }
            MotionPhase::Dancing => {
                if st.phase_frames == 1 {
                    unsafe {
                        call_set_motion(player, MOTION_DANCE, 6.0, 0.0);
                    }
                } else {
                    unsafe {
                        call_set_motion_if_changed(player, MOTION_DANCE, 6.0, 0.0);
                    }
                }
            }
        }
    }
}

unsafe fn read_mp_room_service() -> *mut u8 {
    let stage_ptr_ptr = (text_base() + OFF_STAGE_BASE_PTR) as *const *const u8;
    let stage = unsafe { *stage_ptr_ptr };
    if stage.is_null() {
        return core::ptr::null_mut();
    }
    let npc = unsafe { *(stage.add(OFF_STAGE_ROOM_SERVICE) as *const *mut u8) };
    npc
}

fn get_splayer() -> *mut u8 {
    forge::singleton::SingletonManager::get_by_name("sPlayer")
        .map(|s| s as *const _ as *mut u8)
        .unwrap_or(core::ptr::null_mut())
}

unsafe fn destroy_preview_player() {
    let splayer = get_splayer();
    if !splayer.is_null() {
        let f: extern "C" fn(*mut u8, u32) =
            unsafe { core::mem::transmute(text_base() + OFF_DESTROY_PREVIEW) };
        f(splayer, PREVIEW_SLOT);
    }
    PREVIEW_PLAYER_PTR.store(0, Ordering::Release);
    ACTIVE_PARTS_MASK.store(0, Ordering::Release);
}

unsafe fn spawn_preview_player(skin_idx: usize, npc: *mut u8) {
    let Some(skin) = skins::get_clone(skin_idx) else {
        return;
    };
    let splayer = get_splayer();
    if splayer.is_null() {
        return;
    }

    // Ensure slot is clean first
    let get_fn: extern "C" fn(*mut u8, u32) -> *mut u8 =
        unsafe { core::mem::transmute(text_base() + OFF_GET_PREVIEW) };
    let existing = get_fn(splayer, PREVIEW_SLOT);
    if !existing.is_null() {
        unsafe { destroy_preview_player() };
    }

    // Copy local player param block, set gender and force a human weapon type (non-Prowler)
    let mut param = [0u8; PLAYER_PARAM_SIZE];
    unsafe {
        let local_param = splayer.add(OFF_SPLAYER_LOCAL_PARAM);
        core::ptr::copy_nonoverlapping(local_param, param.as_mut_ptr(), PLAYER_PARAM_SIZE);
    }
    param[PARAM_GENDER] = skin.gender;
    if param[PARAM_WEAPON_TYPE] == 0xf {
        param[PARAM_WEAPON_TYPE] = 0;
    }

    let set_guest_param: extern "C" fn(*mut u8, u32, *const u8) =
        unsafe { core::mem::transmute(text_base() + OFF_SET_GUEST_PARAM) };
    set_guest_param(splayer, PREVIEW_SLOT, param.as_ptr());

    let create_guest: extern "C" fn(*mut u8, u32) -> *mut u8 =
        unsafe { core::mem::transmute(text_base() + OFF_CREATE_GUEST_HUNTER) };
    let player = create_guest(splayer, PREVIEW_SLOT);
    if player.is_null() {
        log::warn!("[housekeeper-skins] createGuestHunter(slot=11) returned null");
        return;
    }

    unsafe {
        *(player.add(UNIT_POS_XYZ + 12) as *mut u32) = 0;
        sync_stage_area(player);
        sync_transform(player, npc);
    }

    ACTIVE_PARTS_MASK.store(skin.parts_mask, Ordering::Release);
    PREVIEW_PLAYER_PTR.store(player as usize, Ordering::Release);
    {
        let mut st = STATE_LOCK.lock();
        st.skin_equipped = false;
        st.phase_frames = 0;
    }

    unsafe {
        let area_byte = *player.add(UNIT_AREA_BYTE);
        let npc_area = *npc.add(UNIT_AREA_BYTE);
        let px = *(player.add(UNIT_POS_XYZ) as *const f32);
        let py = *(player.add(UNIT_POS_XYZ + 4) as *const f32);
        let pz = *(player.add(UNIT_POS_XYZ + 8) as *const f32);
        let ax = *(player.add(UNIT_ANGLE_XYZ) as *const f32);
        let ay = *(player.add(UNIT_ANGLE_XYZ + 4) as *const f32);
        let az = *(player.add(UNIT_ANGLE_XYZ + 8) as *const f32);
        let yaw = *(player.add(PLAYER_YAW) as *const f32);
        log::info!(
            "[housekeeper-skins] spawned guest hunter 0x{:08x} skin=[{}] '{}' area={} npc_area={} pos=({:.2},{:.2},{:.2}) angle=({:.3},{:.3},{:.3}) yaw={:.3}",
            player as usize,
            skin_idx,
            skin.display_name,
            area_byte,
            npc_area,
            px,
            py,
            pz,
            ax,
            ay,
            az,
            yaw
        );
    }
}

unsafe fn call_player_vtable_u32(player: *mut u8, vt_byte_offset: usize, arg: u32) {
    unsafe {
        let vt = *(player as *const *const usize);
        let func: extern "C" fn(*mut u8, u32) =
            core::mem::transmute(*vt.add(vt_byte_offset / 4));
        func(player, arg);
    }
}

unsafe fn call_player_vtable_get_u32(player: *mut u8, vt_byte_offset: usize) -> u32 {
    unsafe {
        let vt = *(player as *const *const usize);
        let func: extern "C" fn(*mut u8) -> u32 =
            core::mem::transmute(*vt.add(vt_byte_offset / 4));
        func(player)
    }
}

unsafe fn sync_stage_area(player: *mut u8) {
    unsafe {
        let splayer = get_splayer();
        if splayer.is_null() {
            return;
        }
        let local_player = *(splayer.add(OFF_SPLAYER_LOCAL_PLAYER) as *const *mut u8);
        if local_player.is_null() {
            return;
        }
        let want_stage = call_player_vtable_get_u32(local_player, 0x9c);
        let want_area = *local_player.add(UNIT_AREA_BYTE);
        if call_player_vtable_get_u32(player, 0x9c) != want_stage {
            call_player_vtable_u32(player, 0xa0, want_stage);
        }
        if *player.add(UNIT_AREA_BYTE) != want_area {
            call_player_vtable_u32(player, 0xa4, want_area as u32);
        }
    }
}

unsafe fn sync_transform(player: *mut u8, npc: *mut u8) {
    unsafe {
        let src_pos = npc.add(UNIT_POS_XYZ) as *const u32;
        let dst_pos = player.add(UNIT_POS_XYZ) as *mut u32;
        *dst_pos.add(0) = *src_pos.add(0);
        *dst_pos.add(1) = *src_pos.add(1);
        *dst_pos.add(2) = *src_pos.add(2);

        let src_ang = npc.add(UNIT_ANGLE_XYZ) as *const u32;
        let dst_ang = player.add(UNIT_ANGLE_XYZ) as *mut u32;
        *dst_ang.add(0) = *src_ang.add(0);
        *dst_ang.add(1) = *src_ang.add(1);
        *dst_ang.add(2) = *src_ang.add(2);

        // Copy NPC facing yaw (matches uLobbyNpcGuestHunter @ main+0x6d0318)
        let yaw = *(npc.add(UNIT_ANGLE_XYZ + 4) as *const u32);
        *(player.add(PLAYER_YAW) as *mut u32) = yaw;
    }
}

unsafe fn is_motion_end(player: *mut u8) -> u32 {
    let f: extern "C" fn(*mut u8) -> u32 =
        unsafe { core::mem::transmute(text_base() + OFF_IS_MOTION_END) };
    unsafe { f(player.add(PLAYER_MOTION_CTRL)) }
}

/// Calls VFP-ABI `setMotion(player, motion_id, s0=blend, s1=start_frame)`.
unsafe fn call_set_motion(player: *mut u8, motion_id: u32, blend: f32, start_frame: f32) {
    unsafe {
        *(player.add(PLAYER_MOTION_SPEED) as *mut f32) = 1.0;
    }
    let target = text_base() + OFF_SET_MOTION;
    let blend_bits = blend.to_bits();
    let start_bits = start_frame.to_bits();
    unsafe {
        asm!(
            ".inst 0xee002a10", // vmov s0, r2
            ".inst 0xee003a90", // vmov s1, r3
            "blx r12",
            inout("r0") player => _,
            inout("r1") motion_id => _,
            inout("r2") blend_bits => _,
            inout("r3") start_bits => _,
            inout("r12") target => _,
            clobber_abi("C"),
        );
    }
}

/// Calls VFP-ABI `setMotionIfChanged(player, motion_id, s0=blend, s1=start_frame)`.
unsafe fn call_set_motion_if_changed(
    player: *mut u8,
    motion_id: u32,
    blend: f32,
    start_frame: f32,
) {
    unsafe {
        *(player.add(PLAYER_MOTION_SPEED) as *mut f32) = 1.0;
    }
    let target = text_base() + OFF_SET_MOTION_IF_CHANGED;
    let blend_bits = blend.to_bits();
    let start_bits = start_frame.to_bits();
    unsafe {
        asm!(
            ".inst 0xee002a10", // vmov s0, r2
            ".inst 0xee003a90", // vmov s1, r3
            "blx r12",
            inout("r0") player => _,
            inout("r1") motion_id => _,
            inout("r2") blend_bits => _,
            inout("r3") start_bits => _,
            inout("r12") target => _,
            clobber_abi("C"),
        );
    }
}

#[forge::hook(offset = 0x15339c)]
unsafe extern "C" fn build_resource_path_hook(
    this: *mut c_void,
    out_str: *mut c_void,
    res_type: u32,
    sub_idx: u32,
    model_id: u32,
) -> u32 {
    if (res_type == 0x2a || res_type == 0x2c) && (sub_idx as usize) < PART_CSTRS.len() {
        let handled = skins::with_arc_dir_by_model_id(model_id, |arc_dir_cstr| {
            let fmt_fn: unsafe extern "C" fn(
                *mut c_void,
                *const c_char,
                *const c_char,
                *const c_char,
            ) = unsafe { core::mem::transmute(text_base() + OFF_MT_STRING_FORMAT) };
            let part = PART_CSTRS[sub_idx as usize].as_ptr();
            unsafe {
                fmt_fn(out_str, c"%s\\%s".as_ptr(), arc_dir_cstr, part);
            }
        });
        if handled.is_some() {
            return 1;
        }
    }

    unsafe { original!(this, out_str, res_type, sub_idx, model_id) }
}

unsafe fn get_sresource() -> *mut u8 {
    unsafe {
        let slot = *((text_base() + GOT_SRESOURCE) as *const *const *mut u8);
        if !slot.is_null() && !(*slot).is_null() {
            return *slot;
        }
    }
    forge::singleton::SingletonManager::get_by_name("sResource")
        .map(|s| s as *const _ as *mut u8)
        .unwrap_or(core::ptr::null_mut())
}

fn jamcrc32(bytes: &[u8]) -> u32 {
    let mut crc: u32 = 0xFFFF_FFFF;
    for &b in bytes {
        crc ^= b as u32;
        for _ in 0..8 {
            if (crc & 1) != 0 {
                crc = (crc >> 1) ^ 0xEDB8_8320;
            } else {
                crc >>= 1;
            }
        }
    }
    crc
}

unsafe fn query_sresource(s_res: *mut u8, path_crc: u32, type_crc: u32) -> *mut u8 {
    unsafe {
        let vt = *(s_res as *const *const usize);
        let load_fn: extern "C" fn(*mut u8, u32, u32, u32) -> *mut u8 =
            core::mem::transmute(*vt.add(0x38 / 4));
        load_fn(s_res, 0, path_crc, type_crc)
    }
}

#[forge::hook(offset = 0x288d10)]
unsafe extern "C" fn attach_armor_part_hook(
    player: *mut u8,
    part: u32,
    part_unit: *mut u8,
) -> u32 {
    let valid_part = part < 5 && !part_unit.is_null();
    let is_preview = PREVIEW_PLAYER_PTR.load(Ordering::Acquire) == player as usize;
    let armor_id = if valid_part {
        unsafe {
            let id = *(part_unit.add(PART_ARMOR_ID_OFFSET) as *const u32);
            if id == u32::MAX {
                *(part_unit.add(PART_ARMOR_ID_FALLBACK_OFFSET) as *const u32)
            } else {
                id
            }
        }
    } else {
        0
    };

    let ret = unsafe { original!(player, part, part_unit) };

    if !valid_part || !is_preview {
        return ret;
    }
    if !(BUILTIN_BASE_MODEL_ID..BUILTIN_BASE_MODEL_ID + MAX_BUILTINS as u32).contains(&armor_id) {
        return ret;
    }

    let part_name = core::str::from_utf8(PART_NAMES[part as usize]).unwrap_or("body");
    let path_opt: Option<String> = skins::with_skin_id_by_model_id(armor_id, |skin_id| {
        format!("skins\\{}\\{}", skin_id, part_name)
    });
    let Some(path) = path_opt else {
        log::warn!(
            "[housekeeper-skins] builtin attach: missing skin_id for armor_id=0x{:x} part={}",
            armor_id,
            part
        );
        return ret;
    };
    let path_crc = jamcrc32(path.as_bytes());

    let s_res = unsafe { get_sresource() };
    if s_res.is_null() {
        log::warn!("[housekeeper-skins] builtin attach: sResource is null");
        return ret;
    }

    let release_res: extern "C" fn(*mut u8) =
        unsafe { core::mem::transmute(text_base() + OFF_RES_RELEASE) };
    let set_model: extern "C" fn(*mut u8, *mut u8) =
        unsafe { core::mem::transmute(text_base() + OFF_UNIT_SET_MODEL) };
    let set_chain: extern "C" fn(*mut u8, *mut u8) =
        unsafe { core::mem::transmute(text_base() + OFF_UNIT_SET_CHAIN) };
    let set_chain_col: extern "C" fn(*mut u8, *mut u8) =
        unsafe { core::mem::transmute(text_base() + OFF_UNIT_SET_CHAIN_COL) };

    let res_model = unsafe { query_sresource(s_res, path_crc, RES_CRC_MODEL) };
    if res_model.is_null() {
        log::warn!(
            "[housekeeper-skins] builtin attach missing rModel path='{}' path_crc=0x{:08x} s_res=0x{:x}",
            path,
            path_crc,
            s_res as usize
        );
        return ret;
    }
    log::info!(
        "[housekeeper-skins] attached builtin part={} model_id=0x{:x} path='{}' path_crc=0x{:08x}",
        part,
        armor_id,
        path,
        path_crc
    );
    set_model(part_unit, res_model);
    release_res(res_model);

    if part != 3 {
        let res_chain = unsafe { query_sresource(s_res, path_crc, RES_CRC_CHAIN) };
        set_chain(part_unit, res_chain);
        if !res_chain.is_null() {
            release_res(res_chain);
        }
    }

    let res_col = unsafe { query_sresource(s_res, path_crc, RES_CRC_CHAIN_COL) };
    set_chain_col(part_unit, res_col);
    if !res_col.is_null() {
        release_res(res_col);
    }

    if part == 4 {
        let res_extra = unsafe { query_sresource(s_res, path_crc, RES_CRC_HELM_EXTRA) };
        if !res_extra.is_null() {
            let slot = unsafe { player.add(PLAYER_HAIR_EXTRA_RES_OFFSET) as *mut *mut u8 };
            let old = unsafe { *slot };
            if !old.is_null() {
                release_res(old);
            }
            unsafe { *slot = res_extra };
        }
    }

    ret
}

#[forge::hook(offset = 0x539da4)]
unsafe extern "C" fn model_draw_hook(this: *mut u8, render_arg: *mut c_void) -> u32 {
    if CUSTOM_ACTIVE_FLAG.load(Ordering::Acquire) {
        let unit = this as usize;
        let npc = VANILLA_NPC_PTR.load(Ordering::Acquire);
        if npc != 0 && unit == npc {
            return 0;
        }
        let preview = PREVIEW_PLAYER_PTR.load(Ordering::Acquire);
        if preview != 0 {
            let parts = unsafe { (preview as *const u8).add(PLAYER_PARTS_ARRAY) as *const usize };
            unsafe {
                if unit == *parts.add(7) || unit == *parts.add(8) {
                    return 0;
                }
                if (ACTIVE_PARTS_MASK.load(Ordering::Acquire) & (1 << 4)) != 0
                    && (unit == *parts.add(5) || unit == *parts.add(6))
                {
                    return 0;
                }
            }
        }
    }
    unsafe { original!(this, render_arg) }
}

#[forge::hook(offset = 0x4f03a8)]
unsafe extern "C" fn sound_play_unit_se_hook(
    s_sound: *mut c_void,
    sound_type: u32,
    se_id: u32,
    unit: *mut u8,
    a4: usize,
    a5: usize,
    a6: usize,
) {
    if CUSTOM_ACTIVE_FLAG.load(Ordering::Acquire) {
        let vanilla = VANILLA_NPC_PTR.load(Ordering::Acquire);
        if vanilla != 0 && (unit as usize) == vanilla {
            log::info!(
                "[housekeeper-skins] suppressed vanilla housekeeper sound type={} id=0x{:x}",
                sound_type,
                se_id
            );
            return;
        }
    }
    unsafe { original!(s_sound, sound_type, se_id, unit, a4, a5, a6) };
}

unsafe fn compute_custom_arrow_y(npc: *mut u8) -> f32 {
    let player = PREVIEW_PLAYER_PTR.load(Ordering::Acquire) as *const u8;
    if !player.is_null() {
        let joint_map = unsafe { *(player.add(MODEL_JOINT_MAP) as *const *const u8) };
        let joint_arr = unsafe { *(player.add(MODEL_JOINT_ARRAY) as *const *const u8) };
        if !joint_map.is_null() && !joint_arr.is_null() {
            let head_idx = unsafe { *joint_map.add(4) };
            if head_idx != 0xff {
                let head_y = unsafe {
                    *(joint_arr.add((head_idx as usize) * 0xa0 + 0x44) as *const f32)
                };
                let npc_y = unsafe { *(npc.add(UNIT_POS_XYZ + 4) as *const f32) };
                let rel_y = head_y - npc_y;
                if (60.0..=260.0).contains(&rel_y) {
                    return rel_y + HEAD_ARROW_CLEARANCE;
                }
            }
        }
    }
    DEFAULT_CUSTOM_ARROW_Y
}

unsafe fn refresh_target_arrow_if_needed(npc: *mut u8) {
    let stage = unsafe { *((text_base() + OFF_STAGE_BASE_PTR) as *const *mut u8) };
    if stage.is_null() || unsafe { *stage.add(OFF_STAGE_ARROW_HIDDEN) } != 0 {
        return;
    }
    let idx = unsafe { *(stage.add(OFF_STAGE_TARGET_IDX) as *const i16) };
    if (0..10).contains(&idx) {
        let target_npc = unsafe {
            *(stage.add(OFF_STAGE_TARGET_LIST + (idx as usize) * 0x14) as *const *mut u8)
        };
        if target_npc == npc {
            let eff = unsafe { *(stage.add(OFF_STAGE_TARGET_ARROW) as *const *mut u8) };
            if !eff.is_null() {
                unsafe {
                    let vt = *(eff as *const *const usize);
                    let kill_fn: extern "C" fn(*mut u8) = core::mem::transmute(*vt.add(0x40 / 4));
                    kill_fn(eff);
                    *(stage.add(OFF_STAGE_TARGET_ARROW) as *mut usize) = 0;
                }
            }
            unsafe {
                *(stage.add(OFF_STAGE_TARGET_IDX) as *mut i16) = -1;
            }
        }
    }
}

#[forge::hook(offset = 0x6c1908)]
unsafe extern "C" fn npc_target_arrow_offset_hook(
    out_vec3: *mut f32,
    npc: *mut u8,
    mode: u32,
) {
    unsafe { original!(out_vec3, npc, mode) };
    if CUSTOM_ACTIVE_FLAG.load(Ordering::Acquire) && !out_vec3.is_null() && !npc.is_null() {
        let vanilla = VANILLA_NPC_PTR.load(Ordering::Acquire);
        let matches_room = (vanilla != 0 && (npc as usize) == vanilla)
            || (vanilla == 0 && npc == unsafe { read_mp_room_service() });
        if matches_room {
            let y = unsafe { compute_custom_arrow_y(npc) };
            unsafe { *out_vec3.add(1) = y };
        }
    }
}

pub fn install_hooks(base: u32) {
    forge::install_hook!(base, build_resource_path_hook);
    forge::install_hook!(base, attach_armor_part_hook);
    forge::install_hook!(base, model_draw_hook);
    forge::install_hook!(base, sound_play_unit_se_hook);
    forge::install_hook!(base, npc_target_arrow_offset_hook);
}
