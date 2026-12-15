use alloc::vec::Vec;
use core::arch::asm;
use core::ffi::{c_char, c_void};
use core::sync::atomic::{AtomicUsize, Ordering};

use crate::housekeeper;
use crate::skins;
use crate::sync::SpinLock;

const PAGE_SIZE: usize = 7;
const MAX_TOTAL_ITEMS: usize = 266; // 7 vanilla + MAX_SKINS 256 (up to 38 pages)

const ROW_IDS: [u32; PAGE_SIZE] = [3, 4, 5, 6, 9, 10, 11];
const GMD_IDS: [u32; 7] = [0x9, 0x1b, 0x61, 0x63, 0x68, 0x1f, 0x4d];

const OFF_SPAD_PTR: usize = 0x188c670;
const SPAD_BTNS_OFFSET: usize = 0x6bfc; // triggered
const SPAD_BTNS_REP_OFFSET: usize = 0x6c34; // repeated/held
const BTN_RIGHT: u32 = 0x20;
const BTN_LEFT: u32 = 0x80;
const BTN_CONFIRM: u32 = 0x2000;

const OFF_STAGE_BASE_PTR: usize = 0x18979f0;
const OFF_STAGE_ROOM_TYPE: usize = 0x470;

const OFF_SFADE_PTR: usize = 0x188ca48;
const OFF_FADE_SPEED_RO: usize = 0x15a06f0;

const OFF_CLIST_INIT: usize = 0x54edec;
const OFF_FADE_IN: usize = 0x3f8534;
const OFF_IS_FADING: usize = 0x3f85fc;
const OFF_PLAY_SE: usize = 0x54f260;
const OFF_GET_PANEL: usize = 0x65cbe8;
const PANEL_SLOT_CHANGE: u32 = 5;

const OFF_GUI_SET_TEXT: usize = 0x547564;
const OFF_GUI_SHOW_ELEM: usize = 0x545630;
const OFF_PANEL_SET_GMD: usize = 0x56fc58;
const OFF_PANEL_SET_VISIBLE: usize = 0x56e530;
const OFF_PANEL_SET_COLOR: usize = 0x56e6fc;
const OFF_PANEL_SET_BOX_COUNT: usize = 0x5c5500;
const OFF_CALC_COLOR: usize = 0x550354;

const OFF_RES_LOAD_ID: usize = 0x152960;
const OFF_UIOPAGE_VTABLE: usize = 0x1773efc;
const OFF_UIOPAGE_DTI_PTR: usize = 0x183f23c;
const OFF_UIOPAGE_PARAM_CTOR: usize = 0x60097c;
const OFF_UIOPAGE_UPDATE: usize = 0x600ec8;
const OFF_PANEL_CREATE_CHILD: usize = 0x56dd44;
const OFF_PARAM_DTOR: usize = 0x570710;
const OFF_GUI_OBJ_BIND: usize = 0xa38828;
const OFF_GUI_OBJ_INIT: usize = 0xa3896c;
const OFF_GUI_SET_X: usize = 0x545a40;
const OFF_GUI_SET_Y: usize = 0x545ac0;

const PAGE_XS: [f32; 3] = [212.0, 164.0, 260.0];
const PAGE_Y: f32 = 22.0;

const UI_UNLOCKED_ARRAY: usize = 0x4e; // 7x u8
const UI_WAIT_TIMER: usize = 0x55; // u8
const UI_DIALOG_RESULT: usize = 0x57; // u8
const UI_CHANGE_STATE: usize = 0x58; // u32
const UI_LIST_CTRL: usize = 0xac;
const UI_LIST_CURSOR: usize = 0xb9; // u8
const PANEL_GUI_PTR: usize = 0x24;
const PANEL_ITEM_COUNT: usize = 0xa0;

#[derive(Copy, Clone, Eq, PartialEq)]
enum MenuItem {
    Vanilla(u8),
    Skin(usize),
}

struct MenuState {
    in_change_menu: bool,
    items: Vec<MenuItem>,
    vanilla_count: usize,
    page: usize,
    page_count: usize,
    cursor_in_page: usize,
    pending_choice: Option<MenuItem>,
    flash_dir: u32,
    flash_frames: u32,
}

static MENU: SpinLock<MenuState> = SpinLock::new(MenuState {
    in_change_menu: false,
    items: Vec::new(),
    vanilla_count: 0,
    page: 0,
    page_count: 1,
    cursor_in_page: 0,
    pending_choice: None,
    flash_dir: 0,
    flash_frames: 0,
});

static LAST_CURSOR: AtomicUsize = AtomicUsize::new(0);
static LAST_UI_LIST_CTRL: AtomicUsize = AtomicUsize::new(0);
static DE57_RES: AtomicUsize = AtomicUsize::new(0);

#[repr(C, align(4))]
struct FakeListCtrl([u8; 0x30]);

static mut FAKE_LIST_CTRL: FakeListCtrl = FakeListCtrl([0; 0x30]);

#[inline]
fn text_base() -> usize {
    forge::mem::text_addr() as usize
}

unsafe fn current_vanilla_type() -> u8 {
    let stage = unsafe { *((text_base() + OFF_STAGE_BASE_PTR) as *const *const u8) };
    if stage.is_null() {
        return 0;
    }
    unsafe { *stage.add(OFF_STAGE_ROOM_TYPE) }
}

unsafe fn read_pad_mask() -> (u32, u32) {
    let spad = unsafe { *((text_base() + OFF_SPAD_PTR) as *const *const u8) };
    if spad.is_null() {
        return (0, 0);
    }
    let trig = unsafe { *(spad.add(SPAD_BTNS_OFFSET) as *const u32) };
    let rep = unsafe { *(spad.add(SPAD_BTNS_REP_OFFSET) as *const u32) };
    (trig, trig | rep)
}

unsafe fn play_se(cat: u32, se_id: u32) {
    let f: extern "C" fn(u32, u32) =
        unsafe { core::mem::transmute(text_base() + OFF_PLAY_SE) };
    f(cat, se_id);
}

unsafe fn get_panel(ui: *mut u8, slot: u32) -> *mut u8 {
    let f: extern "C" fn(*mut u8, u32) -> *mut u8 =
        unsafe { core::mem::transmute(text_base() + OFF_GET_PANEL) };
    f(ui, slot)
}

/// Calls VFP fade-in (`0x3f8534(sFade, 1, 1, 0)` with `s0 = *(f32*)OFF_FADE_SPEED_RO`).
unsafe fn call_fade_in(s_fade: *mut u8) {
    let speed_bits = unsafe { *(text_base().wrapping_add(OFF_FADE_SPEED_RO) as *const u32) };
    let target = text_base() + OFF_FADE_IN;
    unsafe {
        asm!(
            ".inst 0xee004a10", // vmov s0, r4
            "blx r12",
            inout("r0") s_fade => _,
            inout("r1") 1u32 => _,
            inout("r2") 1u32 => _,
            inout("r3") 0u32 => _,
            in("r4") speed_bits,
            inout("r12") target => _,
            clobber_abi("C"),
        );
    }
}

fn current_equipped_index(items: &[MenuItem]) -> Option<usize> {
    if let Some(skin_idx) = housekeeper::active_skin_index() {
        return items.iter().position(|&it| it == MenuItem::Skin(skin_idx));
    }
    let cur_v = unsafe { current_vanilla_type() };
    items.iter().position(|&it| it == MenuItem::Vanilla(cur_v))
}

fn is_already_equipped(choice: Option<MenuItem>) -> bool {
    let Some(c) = choice else {
        return false;
    };
    match (c, housekeeper::active_skin_index()) {
        (MenuItem::Skin(s), Some(active)) => s == active,
        (MenuItem::Vanilla(v), None) => v == unsafe { current_vanilla_type() },
        _ => false,
    }
}

fn page_len_for(total: usize, page: usize) -> usize {
    let start = page.saturating_mul(PAGE_SIZE);
    total.saturating_sub(start).min(PAGE_SIZE).max(1)
}

unsafe fn apply_page(ui: *mut u8, page: usize, cursor_in_page: usize) {
    let (total, clamped_page, cur, page_len) = {
        let mut m = MENU.lock();
        let total = m.items.len();
        if total == 0 {
            return;
        }
        let pc = m.page_count.max(1);
        let p = page % pc;
        let plen = page_len_for(total, p);
        let c = cursor_in_page.min(plen - 1);
        m.page = p;
        m.cursor_in_page = c;
        (total, p, c, plen)
    };
    let _ = (total, clamped_page);

    LAST_CURSOR.store(cur, Ordering::Release);
    unsafe {
        let init_list: extern "C" fn(*mut u8, u32, u32, u32) =
            core::mem::transmute(text_base() + OFF_CLIST_INIT);
        init_list(ui.add(UI_LIST_CTRL), page_len as u32, 1, 0);
        *ui.add(UI_LIST_CURSOR) = cur as u8;

        let panel = get_panel(ui, PANEL_SLOT_CHANGE);
        if !panel.is_null() {
            *(panel.add(PANEL_ITEM_COUNT) as *mut u32) = page_len as u32;
            let set_box_count: extern "C" fn(*mut u8, u32) =
                core::mem::transmute(text_base() + OFF_PANEL_SET_BOX_COUNT);
            set_box_count(panel, page_len as u32);
        }
    }
}

#[forge::hook(offset = 0x78a23c)]
unsafe extern "C" fn ui_on_start_hook(ui: *mut u8) {
    unsafe { original!(ui) };
}

#[forge::hook(offset = 0x78a784)]
unsafe extern "C" fn ui_on_end_hook(ui: *mut u8) {
    LAST_UI_LIST_CTRL.store(0, Ordering::Release);
    {
        let mut m = MENU.lock();
        m.in_change_menu = false;
        m.pending_choice = None;
        m.flash_dir = 0;
        m.flash_frames = 0;
    }
    unsafe { original!(ui) };
}

#[forge::hook(offset = 0x78b474)]
unsafe extern "C" fn ui_open_change_menu_hook(ui: *mut u8) {
    unsafe { original!(ui) };
    skins::ensure_scanned();

    let mut items = Vec::new();
    // Vanilla unlocked options always appear first, in vanilla order
    for id in 0..7usize {
        if unsafe { *ui.add(UI_UNLOCKED_ARRAY + id) } != 0 {
            items.push(MenuItem::Vanilla(id as u8));
        }
    }
    let vanilla_count = items.len();

    // Newly added skin-loader options always follow after vanilla options, capped at MAX_TOTAL_ITEMS
    let skin_count = skins::count();
    for s in 0..skin_count {
        if items.len() >= MAX_TOTAL_ITEMS {
            break;
        }
        items.push(MenuItem::Skin(s));
    }

    let total = items.len();
    if total == 0 {
        return;
    }

    let equipped_global = current_equipped_index(&items).unwrap_or(0);
    let initial_page = equipped_global / PAGE_SIZE;
    let initial_cur = equipped_global % PAGE_SIZE;
    let page_count = (total + PAGE_SIZE - 1) / PAGE_SIZE;

    LAST_UI_LIST_CTRL.store(unsafe { ui.add(UI_LIST_CTRL) } as usize, Ordering::Release);
    {
        let mut m = MENU.lock();
        m.in_change_menu = true;
        m.items = items;
        m.vanilla_count = vanilla_count;
        m.page = initial_page;
        m.page_count = page_count;
        m.cursor_in_page = initial_cur;
        m.pending_choice = None;
        m.flash_dir = 0;
        m.flash_frames = 0;
    }

    unsafe { apply_page(ui, initial_page, initial_cur) };
    log::info!(
        "[housekeeper-skins] opened change menu: vanilla={} skins={} total={} pages={}",
        vanilla_count,
        total.saturating_sub(vanilla_count),
        total,
        page_count
    );
}

#[forge::hook(offset = 0x78b904)]
unsafe extern "C" fn ui_update_change_menu_hook(ui: *mut u8) -> u32 {
    let active = MENU.lock().in_change_menu;
    if !active {
        return unsafe { original!(ui) };
    }

    LAST_UI_LIST_CTRL.store(unsafe { ui.add(UI_LIST_CTRL) } as usize, Ordering::Release);

    let state = unsafe { *(ui.add(UI_CHANGE_STATE) as *const u32) };
    match state {
        0 => {
            let (trig, dir) = unsafe { read_pad_mask() };
            let cur = unsafe { *ui.add(UI_LIST_CURSOR) } as usize;

            let (page, page_count) = {
                let mut m = MENU.lock();
                m.cursor_in_page = cur;
                (m.page, m.page_count)
            };

            if (trig & BTN_CONFIRM) != 0 {
                let global_idx = page * PAGE_SIZE + cur;
                let choice = MENU.lock().items.get(global_idx).copied();
                if is_already_equipped(choice) {
                    unsafe { play_se(0, 3) };
                    return 1;
                }
                if choice.is_some() {
                    MENU.lock().pending_choice = choice;
                    unsafe {
                        *ui.add(UI_DIALOG_RESULT) = 0;
                        *(ui.add(UI_CHANGE_STATE) as *mut u32) = 1;
                        play_se(0, 1);
                    }
                    return 1;
                }
            }

            if page_count > 1 {
                if (dir & BTN_LEFT) != 0 {
                    let new_page = (page + page_count - 1) % page_count;
                    {
                        let mut m = MENU.lock();
                        m.flash_dir = 4;
                        m.flash_frames = 10;
                    }
                    unsafe {
                        apply_page(ui, new_page, cur);
                        play_se(0, 7);
                    }
                    return 1;
                }
                if (dir & BTN_RIGHT) != 0 {
                    let new_page = (page + 1) % page_count;
                    {
                        let mut m = MENU.lock();
                        m.flash_dir = 8;
                        m.flash_frames = 10;
                    }
                    unsafe {
                        apply_page(ui, new_page, cur);
                        play_se(0, 7);
                    }
                    return 1;
                }
            }

            let ret = unsafe { original!(ui) };
            let next_cur = unsafe { *ui.add(UI_LIST_CURSOR) } as usize;
            LAST_CURSOR.store(next_cur, Ordering::Release);
            let mut m = MENU.lock();
            m.cursor_in_page = next_cur;
            if ret == 0 {
                m.in_change_menu = false;
                m.pending_choice = None;
            }
            ret
        }
        1 => {
            let ret = unsafe { original!(ui) };
            let next_state = unsafe { *(ui.add(UI_CHANGE_STATE) as *const u32) };
            if next_state == 0 {
                MENU.lock().pending_choice = None;
            }
            ret
        }
        2 => {
            let s_fade = unsafe { *((text_base() + OFF_SFADE_PTR) as *const *mut u8) };
            let is_fading_fn: extern "C" fn(*mut u8) -> u32 =
                unsafe { core::mem::transmute(text_base() + OFF_IS_FADING) };
            if !s_fade.is_null() && is_fading_fn(s_fade) != 0 {
                return unsafe { original!(ui) };
            }

            let (choice, vanilla_items) = {
                let mut m = MENU.lock();
                let c = m.pending_choice.take();
                let v = m.items[..m.vanilla_count].to_vec();
                (c, v)
            };

            match choice {
                Some(MenuItem::Skin(skin_idx)) => {
                    housekeeper::select_custom_skin(skin_idx);
                    unsafe {
                        if !s_fade.is_null() {
                            call_fade_in(s_fade);
                        }
                        *ui.add(UI_WAIT_TIMER) = 0;
                        *(ui.add(UI_CHANGE_STATE) as *mut u32) = 5;
                    }
                    1
                }
                Some(MenuItem::Vanilla(v_id)) => {
                    housekeeper::select_vanilla_housekeeper();
                    if v_id == unsafe { current_vanilla_type() } {
                        unsafe {
                            if !s_fade.is_null() {
                                call_fade_in(s_fade);
                            }
                            *ui.add(UI_WAIT_TIMER) = 0;
                            *(ui.add(UI_CHANGE_STATE) as *mut u32) = 5;
                        }
                        1
                    } else {
                        if let Some(v_idx) =
                            vanilla_items.iter().position(|&it| it == MenuItem::Vanilla(v_id))
                        {
                            unsafe { *ui.add(UI_LIST_CURSOR) = v_idx as u8 };
                        }
                        unsafe { original!(ui) }
                    }
                }
                None => unsafe { original!(ui) },
            }
        }
        _ => {
            let ret = unsafe { original!(ui) };
            if ret == 0 || unsafe { get_panel(ui, PANEL_SLOT_CHANGE) }.is_null() {
                if ret == 0 {
                    let mut m = MENU.lock();
                    m.in_change_menu = false;
                    m.pending_choice = None;
                }
            }
            ret
        }
    }
}

unsafe fn call_gui_set_f32(func_off: usize, gui: *mut c_void, elem_id: u32, val: f32) {
    let target = text_base() + func_off;
    let val_bits = val.to_bits();
    unsafe {
        asm!(
            ".inst 0xee002a10", // vmov s0, r2
            "blx r12",
            inout("r0") gui => _,
            inout("r1") elem_id => _,
            inout("r2") val_bits => _,
            inout("r12") target => _,
            clobber_abi("C"),
        );
    }
}

unsafe fn update_native_page_widget(
    panel: *mut u8,
    page: usize,
    page_count: usize,
    flash_dir: u32,
) {
    let fake_ptr = unsafe { core::ptr::addr_of_mut!(FAKE_LIST_CTRL.0) } as *mut u8;
    let uio_page_vtable = text_base() + OFF_UIOPAGE_VTABLE;

    // Look up existing cUIOPage child attached to `panel` for our FAKE_LIST_CTRL
    let mut page_panel = core::ptr::null_mut::<u8>();
    let mut child = unsafe { *(panel.add(0x0c) as *const *mut u8) };
    while !child.is_null() {
        let vt = unsafe { *(child as *const usize) };
        if vt == uio_page_vtable
            && unsafe { *(child.add(0x7c) as *const usize) } == fake_ptr as usize
        {
            page_panel = child;
            break;
        }
        child = unsafe { *(child.add(0x10) as *const *mut u8) };
    }

    let real_ctrl = LAST_UI_LIST_CTRL.load(Ordering::Acquire) as *const u8;
    if !real_ctrl.is_null() {
        unsafe { core::ptr::copy_nonoverlapping(real_ctrl, fake_ptr, 0x24) };
    } else if unsafe { *(fake_ptr as *const usize) } == 0 {
        return;
    }

    let gui = unsafe { *(panel.add(PANEL_GUI_PTR) as *const *mut u8) };
    if gui.is_null() {
        return;
    }

    if page_panel.is_null() {
        if page_count <= 1 {
            return;
        }
        let mut res = DE57_RES.load(Ordering::Acquire);
        if res == 0 {
            let load_fn: extern "C" fn(u32, u32) -> usize =
                unsafe { core::mem::transmute(text_base() + OFF_RES_LOAD_ID) };
            res = load_fn(0, 0xde57);
            if res == 0 {
                return;
            }
            DE57_RES.store(res, Ordering::Release);
        }

        let mut param = [0u8; 0x70];
        let param_ptr = param.as_mut_ptr();
        let param_ctor: extern "C" fn(*mut u8) =
            unsafe { core::mem::transmute(text_base() + OFF_UIOPAGE_PARAM_CTOR) };
        param_ctor(param_ptr);
        unsafe {
            *(param_ptr.add(0x08) as *mut *mut u8) = gui;
            *(param_ptr.add(0x64) as *mut u32) = 6;
            *(param_ptr.add(0x68) as *mut usize) = *(panel.add(0x28) as *const usize);
        }

        let dti = unsafe { *((text_base() + OFF_UIOPAGE_DTI_PTR) as *const *const c_void) };
        let create_child: extern "C" fn(*mut u8, *const c_void, *mut u8, u32) -> *mut u8 =
            unsafe { core::mem::transmute(text_base() + OFF_PANEL_CREATE_CHILD) };
        page_panel = create_child(panel, dti, param_ptr, 0);

        let param_dtor: extern "C" fn(*mut u8) =
            unsafe { core::mem::transmute(text_base() + OFF_PARAM_DTOR) };
        param_dtor(param_ptr);

        if page_panel.is_null() {
            return;
        }

        unsafe { *(page_panel.add(0x7c) as *mut usize) = fake_ptr as usize };

        let elem_ids = unsafe {
            [
                *(page_panel.add(0x58) as *const u32),
                *(page_panel.add(0x5c) as *const u32),
                *(page_panel.add(0x60) as *const u32),
            ]
        };

        let gui_obj_bind: extern "C" fn(*mut u8, u32) =
            unsafe { core::mem::transmute(text_base() + OFF_GUI_OBJ_BIND) };
        let gui_obj_init: extern "C" fn(*mut u8, u32) =
            unsafe { core::mem::transmute(text_base() + OFF_GUI_OBJ_INIT) };

        let limit = unsafe { *(gui.add(0x298) as *const u32) };
        for (i, &elem_id) in elem_ids.iter().enumerate() {
            let (table_ptr, idx) = if elem_id < limit {
                (
                    unsafe { *(gui.add(0xf8) as *const *const *mut u8) },
                    elem_id as usize,
                )
            } else {
                (
                    unsafe { *(gui.add(0x294) as *const *const *mut u8) },
                    (elem_id - limit) as usize,
                )
            };
            if table_ptr.is_null() {
                unsafe { *page_panel.add(0x18) = 0 };
                return;
            }
            let obj = unsafe { *table_ptr.add(idx) };
            if obj.is_null() {
                unsafe { *page_panel.add(0x18) = 0 };
                return;
            }
            let saved_id = unsafe { *(obj.add(0xd4) as *const u32) };
            gui_obj_bind(obj, u32::MAX);
            unsafe { *(obj.add(0x70) as *mut usize) = res };
            gui_obj_bind(obj, saved_id);

            let has_res = unsafe {
                *(obj.add(0xd8) as *const usize) != 0 && *(obj.add(0xdc) as *const usize) != 0
            };
            if !has_res {
                unsafe { *page_panel.add(0x18) = 0 };
                return;
            }
            unsafe {
                let vt = *(obj as *const *const usize);
                let init_fn: extern "C" fn(*mut u8) = core::mem::transmute(*vt.add(0x20 / 4));
                init_fn(obj);
            }
            gui_obj_init(obj, 1);
            unsafe {
                call_gui_set_f32(OFF_GUI_SET_X, gui as *mut c_void, elem_id, PAGE_XS[i]);
                call_gui_set_f32(OFF_GUI_SET_Y, gui as *mut c_void, elem_id, PAGE_Y);
            }
        }
    }

    if !page_panel.is_null() && unsafe { *page_panel.add(0x18) } != 0 {
        unsafe {
            *(fake_ptr.add(0x04) as *mut u32) = if page_count > 1 { 0 } else { 1 };
            *(fake_ptr.add(0x08) as *mut u32) = flash_dir;
            *fake_ptr.add(0x0c) = 1; // cyclic wrap so arrows stay enabled
            *(fake_ptr.add(0x10) as *mut u16) = page as u16;
            *(fake_ptr.add(0x12) as *mut u16) = page_count as u16;
        }
        let uiopage_update: extern "C" fn(*mut u8) =
            unsafe { core::mem::transmute(text_base() + OFF_UIOPAGE_UPDATE) };
        uiopage_update(page_panel);

        let arrow_y = if page_count > 1 { PAGE_Y } else { -1024.0 };
        let left_id = unsafe { *(page_panel.add(0x5c) as *const u32) };
        let right_id = unsafe { *(page_panel.add(0x60) as *const u32) };
        unsafe {
            call_gui_set_f32(OFF_GUI_SET_Y, gui as *mut c_void, left_id, arrow_y);
            call_gui_set_f32(OFF_GUI_SET_Y, gui as *mut c_void, right_id, arrow_y);
        }
    }
}

#[forge::hook(offset = 0x62616c)]
unsafe extern "C" fn panel_update_rows_hook(panel: *mut u8) {
    unsafe { original!(panel) };

    let (items, page, page_count, cur, flash_dir) = {
        let mut m = MENU.lock();
        if !m.in_change_menu {
            return;
        }
        let fdir = if m.flash_frames > 0 {
            m.flash_frames -= 1;
            m.flash_dir
        } else {
            0
        };
        (m.items.clone(), m.page, m.page_count, m.cursor_in_page, fdir)
    };

    unsafe { update_native_page_widget(panel, page, page_count, flash_dir) };

    let total = items.len();
    let page_start = page.saturating_mul(PAGE_SIZE);
    let page_len = page_len_for(total, page);
    let equipped_global = current_equipped_index(&items);
    let cursor = LAST_CURSOR.load(Ordering::Acquire).min(page_len.saturating_sub(1));
    let _ = cur;

    let gui = unsafe { *(panel.add(PANEL_GUI_PTR) as *const *mut c_void) };
    let gui_set_text: extern "C" fn(*mut c_void, u32, u32, *const c_char) =
        unsafe { core::mem::transmute(text_base() + OFF_GUI_SET_TEXT) };
    let gui_show: extern "C" fn(*mut c_void, u32, u32, u32) =
        unsafe { core::mem::transmute(text_base() + OFF_GUI_SHOW_ELEM) };
    let panel_set_gmd: extern "C" fn(*mut u8, u32, u32, u32, u32, u32) =
        unsafe { core::mem::transmute(text_base() + OFF_PANEL_SET_GMD) };
    let panel_set_vis: extern "C" fn(*mut u8, u32, u32, u32) =
        unsafe { core::mem::transmute(text_base() + OFF_PANEL_SET_VISIBLE) };
    let calc_color: extern "C" fn(u32, u32, u32, u32) -> u32 =
        unsafe { core::mem::transmute(text_base() + OFF_CALC_COLOR) };
    let panel_set_color: extern "C" fn(*mut u8, u32, u32, u32) =
        unsafe { core::mem::transmute(text_base() + OFF_PANEL_SET_COLOR) };

    for row in 0..PAGE_SIZE {
        let row_id = ROW_IDS[row];
        let global_idx = page_start + row;
        if row < page_len && global_idx < total {
            match items[global_idx] {
                MenuItem::Vanilla(v_id) => {
                    let gmd_id = GMD_IDS.get(v_id as usize).copied().unwrap_or(0x9);
                    panel_set_gmd(panel, row_id, 1, 0, 0x14, gmd_id);
                }
                MenuItem::Skin(skin_idx) => {
                    if !gui.is_null() {
                        skins::with_display_cstr(skin_idx, |name_ptr| {
                            gui_set_text(gui, row_id, 1, name_ptr);
                            gui_show(gui, row_id, 1, 1);
                        });
                    }
                }
            }
            let is_equipped = equipped_global == Some(global_idx);
            let is_selected = cursor == row;
            let color = calc_color((!is_equipped) as u32, is_selected as u32, 0, 0);
            panel_set_color(panel, row_id, 1, color);
        } else {
            panel_set_vis(panel, row_id, 1, 0);
        }
    }
}

pub fn install_hooks(base: u32) {
    forge::install_hook!(base, ui_on_start_hook);
    forge::install_hook!(base, ui_on_end_hook);
    forge::install_hook!(base, ui_open_change_menu_hook);
    forge::install_hook!(base, ui_update_change_menu_hook);
    forge::install_hook!(base, panel_update_rows_hook);
}
