use alloc::boxed::Box;
use alloc::ffi::CString;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use core::ffi::{c_char, c_void};

use crate::sync::SpinLock;

pub const BASE_MODEL_ID: u32 = 0x5000;
pub const BUILTIN_BASE_MODEL_ID: u32 = 0x5200;
pub const MAX_SKINS: usize = 256;
pub const MAX_BUILTINS: usize = 16;
pub const PART_NAMES: [&[u8]; 5] = [b"body", b"arm", b"wst", b"leg", b"helm"];
pub const PART_CSTRS: [&core::ffi::CStr; 5] = [c"body", c"arm", c"wst", c"leg", c"helm"];

struct BuiltinDef {
    dir: &'static [u8],
    display_name: &'static str,
    folder_key: &'static str,
    fallback_skin_id: &'static [u8],
    gender: u8,
}

const BUILTINS: &[BuiltinDef] = &[
    BuiltinDef {
        dir: b"manuka",
        display_name: "Manuka",
        folder_key: "builtin:Manuka",
        fallback_skin_id: b"manukaapr-3f22fb",
        gender: 1,
    },
    BuiltinDef {
        dir: b"shinano",
        display_name: "Shinano",
        folder_key: "builtin:Shinano",
        fallback_skin_id: b"shinanoma-63a97b",
        gender: 1,
    },
];

#[repr(C)]
#[derive(Copy, Clone)]
struct DirectoryHandle {
    handle: usize,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct FileHandle {
    handle: usize,
}

#[repr(C)]
struct DirectoryEntry {
    name: [u8; 769],
    _pad0: [u8; 3],
    entry_type: i8, // 0 = Directory, 1 = File
    _pad1: [u8; 3],
    file_size: i64,
}

unsafe extern "C" {
    #[link_name = "_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci"]
    fn nn_fs_open_directory(
        out_handle: *mut DirectoryHandle,
        path: *const c_char,
        mode: i32,
    ) -> u32;

    #[link_name = "_ZN2nn2fs13ReadDirectoryEPxPNS0_14DirectoryEntryENS0_15DirectoryHandleEx"]
    fn nn_fs_read_directory(
        out_count: *mut i64,
        entries: *mut DirectoryEntry,
        handle: DirectoryHandle,
        max_entries: i64,
    ) -> u32;

    #[link_name = "_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE"]
    fn nn_fs_close_directory(handle: DirectoryHandle);

    #[link_name = "_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc"]
    fn nn_fs_get_entry_type(out_type: *mut i32, path: *const c_char) -> u32;

    #[link_name = "_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci"]
    fn nn_fs_open_file(out_handle: *mut FileHandle, path: *const c_char, mode: i32) -> u32;

    #[link_name = "_ZN2nn2fs11GetFileSizeEPxNS0_10FileHandleE"]
    fn nn_fs_get_file_size(out_size: *mut i64, handle: FileHandle) -> u32;

    #[link_name = "_ZN2nn2fs8ReadFileENS0_10FileHandleExPvj"]
    fn nn_fs_read_file(handle: FileHandle, offset: i64, buf: *mut c_void, size: usize) -> u32;

    #[link_name = "_ZN2nn2fs9CloseFileENS0_10FileHandleE"]
    fn nn_fs_close_file(handle: FileHandle);
}

#[derive(Clone)]
pub struct SkinEntry {
    pub folder_name: String,   // "builtin:Manuka" for built-ins, or ASCII hex key for skin-loader
    pub display_name: String,  // Display name in menu ("Manuka" / "Shinano" / skin.json "name")
    pub gender: u8,            // 0 = male, 1 = female
    pub parts_mask: u8,        // bit i set if part i .arc exists
    pub from_savedata: bool,
    pub is_builtin: bool,
    pub model_id: u32,         // BUILTIN_BASE_MODEL_ID+i for built-ins, BASE_MODEL_ID+j for skin-loader
    pub arc_dir_cstr: CString, // e.g. "arc\\housekeeper_skins\\manuka" or "arc\\skins\\<skin_id>"
    pub skin_id_cstr: CString, // Inner ARC skin ID (e.g. "shinanoma-63a97b")
    pub display_cstr: CString, // UTF-8 display name for UI
}

static SKINS: SpinLock<Vec<SkinEntry>> = SpinLock::new(Vec::new());
static SCANNED: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);

pub fn try_mount_savedata() -> bool {
    forge::fs::savedata::mount()
}

pub fn scan_skins(force: bool) {
    if !force && SCANNED.load(core::sync::atomic::Ordering::Acquire) {
        return;
    }

    let mut builtins: Vec<SkinEntry> = Vec::new();
    scan_builtins(&mut builtins);

    let mut sl_skins: Vec<SkinEntry> = Vec::new();
    scan_root(b"app:/nativeNX/arc/skins", false, &mut sl_skins);

    let mounted = try_mount_savedata();
    scan_root(b"savedata:/SkinLoader/skins", true, &mut sl_skins);
    if mounted {
        forge::fs::savedata::unmount();
    }

    // Keep skin-loader ordering alphabetical & completely independent from built-in models (no dedup)
    sl_skins.sort_by(|a, b| a.display_name.cmp(&b.display_name));
    for (idx, s) in sl_skins.iter_mut().enumerate() {
        s.model_id = BASE_MODEL_ID + idx as u32;
    }

    let builtin_count = builtins.len();
    let sl_count = sl_skins.len();
    let mut collected = builtins;
    collected.extend(sl_skins);
    if collected.len() > MAX_SKINS {
        collected.truncate(MAX_SKINS);
    }

    log::info!(
        "[housekeeper-skins] scanned {} builtin + {} skin-loader skin(s) (total={})",
        builtin_count,
        sl_count,
        collected.len()
    );
    for (idx, s) in collected.iter().enumerate() {
        log::info!(
            "  skin[{}]: name='{}' builtin={} model_id=0x{:x} skin_id='{}' gender={} parts=0x{:02x} savedata={}",
            idx,
            s.display_name,
            s.is_builtin,
            s.model_id,
            s.skin_id_cstr.to_string_lossy(),
            s.gender,
            s.parts_mask,
            s.from_savedata
        );
    }

    *SKINS.lock() = collected;
    SCANNED.store(true, core::sync::atomic::Ordering::Release);
}

fn scan_builtins(out: &mut Vec<SkinEntry>) {
    for (i, def) in BUILTINS.iter().enumerate() {
        if i >= MAX_BUILTINS {
            break;
        }
        let mut parts_mask: u8 = 0;
        let mut extracted_id: Option<CString> = None;
        for (p_idx, part) in PART_NAMES.iter().enumerate() {
            let mut file_name = Vec::with_capacity(part.len() + 4);
            file_name.extend_from_slice(part);
            file_name.extend_from_slice(b".arc");
            if let Some(cpath) = join_cpath(b"app:/nativeNX/arc/housekeeper_skins", def.dir, &file_name) {
                if cpath_file_exists(&cpath) {
                    parts_mask |= 1 << p_idx;
                    if extracted_id.is_none() {
                        extracted_id = extract_skin_id_from_arc(&cpath);
                    }
                }
            }
        }
        if parts_mask == 0 {
            continue;
        }
        let skin_id_cstr = extracted_id.unwrap_or_else(|| {
            CString::new(def.fallback_skin_id).unwrap_or_else(|_| CString::default())
        });
        let dir_str = core::str::from_utf8(def.dir).unwrap_or("manuka");
        let arc_dir = format!("arc\\housekeeper_skins\\{}", dir_str);
        let arc_dir_cstr = CString::new(arc_dir).unwrap_or_else(|_| CString::default());
        let display_cstr = CString::new(def.display_name).unwrap_or_else(|_| CString::default());

        out.push(SkinEntry {
            folder_name: def.folder_key.to_string(),
            display_name: def.display_name.to_string(),
            gender: def.gender,
            parts_mask,
            from_savedata: false,
            is_builtin: true,
            model_id: BUILTIN_BASE_MODEL_ID + i as u32,
            arc_dir_cstr,
            skin_id_cstr,
            display_cstr,
        });
    }
}

pub fn ensure_scanned() {
    if !SCANNED.load(core::sync::atomic::Ordering::Acquire) {
        scan_skins(false);
    }
}

pub fn count() -> usize {
    ensure_scanned();
    SKINS.lock().len()
}

pub fn get_clone(idx: usize) -> Option<SkinEntry> {
    ensure_scanned();
    SKINS.lock().get(idx).cloned()
}

pub fn find_by_folder(folder_key: &str) -> Option<usize> {
    ensure_scanned();
    let guard = SKINS.lock();
    guard
        .iter()
        .position(|s| s.folder_name == folder_key)
        .or_else(|| guard.iter().position(|s| s.display_name == folder_key))
}

pub fn with_arc_dir_by_model_id<F: FnOnce(*const c_char) -> R, R>(model_id: u32, f: F) -> Option<R> {
    let guard = SKINS.lock();
    guard
        .iter()
        .find(|s| s.model_id == model_id)
        .map(|s| f(s.arc_dir_cstr.as_ptr()))
}

pub fn with_skin_id_by_model_id<F: FnOnce(&str) -> R, R>(model_id: u32, f: F) -> Option<R> {
    let guard = SKINS.lock();
    guard
        .iter()
        .find(|s| s.model_id == model_id)
        .and_then(|s| s.skin_id_cstr.to_str().ok().map(f))
}

pub fn with_display_cstr<F: FnOnce(*const c_char)>(idx: usize, f: F) {
    let guard = SKINS.lock();
    if let Some(s) = guard.get(idx) {
        f(s.display_cstr.as_ptr());
    }
}

fn extract_skin_id_from_arc(cpath: &CString) -> Option<CString> {
    let mut fh = FileHandle { handle: 0 };
    if unsafe { nn_fs_open_file(&mut fh, cpath.as_ptr(), 1) } != 0 {
        return None;
    }
    let mut size: i64 = 0;
    if unsafe { nn_fs_get_file_size(&mut size, fh) } != 0 || size < 12 {
        unsafe { nn_fs_close_file(fh) };
        return None;
    }
    let read_len = (size as usize).min(4096);
    let mut buf = alloc::vec![0u8; read_len];
    let rrc = unsafe { nn_fs_read_file(fh, 0, buf.as_mut_ptr().cast(), read_len) };
    unsafe { nn_fs_close_file(fh) };
    if rrc != 0 || buf.len() < 12 || &buf[0..4] != b"ARC\0" {
        return None;
    }

    let ver = u16::from_le_bytes([buf[4], buf[5]]);
    let count = u16::from_le_bytes([buf[6], buf[7]]) as usize;
    let hdr = if ver >= 17 { 12usize } else { 8usize };

    for i in 0..count.min(48) {
        let off = hdr + i * 80;
        if off + 64 > buf.len() {
            break;
        }
        let name_field = &buf[off..off + 64];
        let nul = name_field.iter().position(|&b| b == 0).unwrap_or(64);
        let entry = &name_field[..nul];
        let rest = entry
            .strip_prefix(b"skins\\")
            .or_else(|| entry.strip_prefix(b"skins/"));
        if let Some(after) = rest {
            let sep = after
                .iter()
                .position(|&b| b == b'\\' || b == b'/')
                .unwrap_or(after.len());
            let seg = &after[..sep];
            if !seg.is_empty() {
                if let Ok(cs) = CString::new(seg) {
                    return Some(cs);
                }
            }
        }
    }
    None
}

fn join_cpath(root: &[u8], folder: &[u8], file: &[u8]) -> Option<CString> {
    let mut v = Vec::with_capacity(root.len() + 1 + folder.len() + 1 + file.len());
    v.extend_from_slice(root);
    v.push(b'/');
    v.extend_from_slice(folder);
    v.push(b'/');
    v.extend_from_slice(file);
    CString::new(v).ok()
}

fn cpath_file_exists(cpath: &CString) -> bool {
    let mut entry_type: i32 = -1;
    let rc = unsafe { nn_fs_get_entry_type(&mut entry_type, cpath.as_ptr()) };
    if rc == 0 {
        return entry_type == 1;
    }
    let mut fh = FileHandle { handle: 0 };
    if unsafe { nn_fs_open_file(&mut fh, cpath.as_ptr(), 1) } == 0 {
        unsafe { nn_fs_close_file(fh) };
        return true;
    }
    false
}

fn read_cpath_file(cpath: &CString) -> Option<Vec<u8>> {
    let mut fh = FileHandle { handle: 0 };
    if unsafe { nn_fs_open_file(&mut fh, cpath.as_ptr(), 1) } != 0 {
        return None;
    }
    let mut size: i64 = 0;
    if unsafe { nn_fs_get_file_size(&mut size, fh) } != 0 || size <= 0 || size > 1024 * 1024 {
        unsafe { nn_fs_close_file(fh) };
        return None;
    }
    let len = size as usize;
    let mut buf = alloc::vec![0u8; len];
    let rrc = unsafe { nn_fs_read_file(fh, 0, buf.as_mut_ptr().cast(), len) };
    unsafe { nn_fs_close_file(fh) };
    if rrc == 0 { Some(buf) } else { None }
}

fn bytes_to_hex(bytes: &[u8]) -> String {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let mut s = String::with_capacity(bytes.len() * 2);
    for &b in bytes {
        s.push(HEX[(b >> 4) as usize] as char);
        s.push(HEX[(b & 0xf) as usize] as char);
    }
    s
}

fn scan_root(root: &[u8], from_savedata: bool, out: &mut Vec<SkinEntry>) {
    let Ok(root_c) = CString::new(root) else {
        return;
    };

    let mut handle = DirectoryHandle { handle: 0 };
    let rc = unsafe { nn_fs_open_directory(&mut handle, root_c.as_ptr(), 1) };
    if rc != 0 {
        return;
    }

    let mut entry: Box<DirectoryEntry> = unsafe { Box::new_zeroed().assume_init() };
    loop {
        let mut read_count: i64 = 0;
        let rrc = unsafe { nn_fs_read_directory(&mut read_count, &mut *entry, handle, 1) };
        if rrc != 0 || read_count <= 0 {
            break;
        }
        let nul = entry
            .name
            .iter()
            .position(|&b| b == 0)
            .unwrap_or(entry.name.len());
        let folder_bytes = &entry.name[..nul];
        if folder_bytes.is_empty() || folder_bytes == b"." || folder_bytes == b".." {
            continue;
        }
        if out.len() >= MAX_SKINS {
            break;
        }

        let folder_key = bytes_to_hex(folder_bytes);
        if out.iter().any(|s| s.folder_name == folder_key) {
            continue;
        }

        let folder_fallback = match CString::new(folder_bytes) {
            Ok(cs) => cs,
            Err(_) => continue,
        };

        let mut parts_mask: u8 = 0;
        let mut extracted_id: Option<CString> = None;
        for (i, part) in PART_NAMES.iter().enumerate() {
            let mut file_name = Vec::with_capacity(part.len() + 4);
            file_name.extend_from_slice(part);
            file_name.extend_from_slice(b".arc");
            if let Some(cpath) = join_cpath(root, folder_bytes, &file_name) {
                if cpath_file_exists(&cpath) {
                    parts_mask |= 1 << i;
                    if extracted_id.is_none() {
                        extracted_id = extract_skin_id_from_arc(&cpath);
                    }
                }
            }
        }
        if parts_mask == 0 {
            continue;
        }
        let skin_id_cstr = extracted_id.unwrap_or_else(|| folder_fallback.clone());

        let mut display_name = match core::str::from_utf8(folder_bytes) {
            Ok(s) => s.to_string(),
            Err(_) => format!("Skin_{}", out.len() + 1),
        };
        let mut gender = 1u8;

        if let Some(json_cpath) = join_cpath(root, folder_bytes, b"skin.json") {
            if let Some(bytes) = read_cpath_file(&json_cpath) {
                if let Ok(text) = core::str::from_utf8(&bytes) {
                    if let Some(n) = extract_json_string(text, "name") {
                        if !n.is_empty() {
                            display_name = n;
                        }
                    }
                    if let Some(g) = extract_json_string(text, "gender") {
                        if g.eq_ignore_ascii_case("male") || g == "m" || g == "0" {
                            gender = 0;
                        } else if g.eq_ignore_ascii_case("female") || g == "f" || g == "1" {
                            gender = 1;
                        }
                    }
                }
            }
        }

        let display_cstr = CString::new(display_name.as_str())
            .unwrap_or_else(|_| folder_fallback.clone());
        let arc_dir_cstr = match skin_id_cstr.to_str() {
            Ok(id_str) => CString::new(format!("arc\\skins\\{}", id_str))
                .unwrap_or_else(|_| CString::default()),
            Err(_) => CString::default(),
        };

        out.push(SkinEntry {
            folder_name: folder_key,
            display_name,
            gender,
            parts_mask,
            from_savedata,
            is_builtin: false,
            model_id: BASE_MODEL_ID,
            arc_dir_cstr,
            skin_id_cstr,
            display_cstr,
        });
    }

    unsafe {
        nn_fs_close_directory(handle);
    }
}

/// Minimal UTF-8 JSON string extractor for flat keys like `"name": "..."`.
fn extract_json_string(json: &str, key: &str) -> Option<String> {
    let pattern = format!("\"{}\"", key);
    let mut search_from = 0usize;
    while let Some(rel) = json[search_from..].find(&pattern) {
        let after_key = search_from + rel + pattern.len();
        let rest = json[after_key..].trim_start();
        if let Some(after_colon) = rest.strip_prefix(':') {
            let after_ws = after_colon.trim_start();
            if let Some(in_quote) = after_ws.strip_prefix('"') {
                return Some(parse_json_quoted(in_quote));
            }
        }
        search_from = after_key;
    }
    None
}

fn parse_json_quoted(s: &str) -> String {
    let mut out = String::new();
    let mut chars = s.chars();
    while let Some(c) = chars.next() {
        match c {
            '"' => break,
            '\\' => match chars.next() {
                Some('"') => out.push('"'),
                Some('\\') => out.push('\\'),
                Some('/') => out.push('/'),
                Some('n') => out.push(' '),
                Some('r') | Some('t') => out.push(' '),
                Some('u') => {
                    let mut hex = 0u32;
                    let mut ok = true;
                    for _ in 0..4 {
                        match chars.next().and_then(|d| d.to_digit(16)) {
                            Some(v) => hex = (hex << 4) | v,
                            None => {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if ok {
                        if let Some(ch) = char::from_u32(hex) {
                            out.push(ch);
                        }
                    }
                }
                Some(other) => out.push(other),
                None => break,
            },
            other => out.push(other),
        }
    }
    out
}
