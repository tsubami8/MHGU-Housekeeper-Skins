use alloc::string::{String, ToString};
use core::ffi::c_char;
use forge::config::ini::{Ini, Reader, Writer};

use crate::skins;
use crate::sync::SpinLock;

const CONFIG_DIR: &str = "savedata:/HousekeeperSkins";
const CONFIG_PATH: &str = "savedata:/HousekeeperSkins/config.ini";

unsafe extern "C" {
    #[link_name = "_ZN2nn2fs15CreateDirectoryEPKc"]
    fn nn_fs_create_directory(path: *const c_char) -> u32;

    #[link_name = "_ZN2nn2fs14CommitSaveDataEPKc"]
    fn nn_fs_commit_savedata(mount: *const c_char) -> u32;
}

static ACTIVE_FOLDER: SpinLock<Option<String>> = SpinLock::new(None);
static LOADED: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);

pub fn load_config() {
    let mounted = skins::try_mount_savedata();
    if let Ok(ini) = Reader::read(CONFIG_PATH) {
        let folder = ini
            .get("Housekeeper", "skin_folder")
            .map(|s| s.trim().to_string())
            .filter(|s| !s.is_empty());
        log::info!("[housekeeper-skins] loaded config skin_folder={:?}", folder);
        *ACTIVE_FOLDER.lock() = folder;
    } else {
        log::info!("[housekeeper-skins] no existing config at {}", CONFIG_PATH);
    }
    if mounted {
        forge::fs::savedata::unmount();
    }
    LOADED.store(true, core::sync::atomic::Ordering::Release);
}

pub fn ensure_loaded() {
    if !LOADED.load(core::sync::atomic::Ordering::Acquire) {
        load_config();
    }
}

pub fn active_skin_index() -> Option<usize> {
    ensure_loaded();
    let folder = ACTIVE_FOLDER.lock().clone()?;
    skins::find_by_folder(&folder)
}

pub fn set_active_skin(folder: Option<&str>) {
    let new_val = folder.filter(|s| !s.is_empty()).map(|s| s.to_string());
    *ACTIVE_FOLDER.lock() = new_val.clone();
    LOADED.store(true, core::sync::atomic::Ordering::Release);

    let mounted = skins::try_mount_savedata();
    unsafe {
        let _ = nn_fs_create_directory(c"savedata:/HousekeeperSkins".as_ptr());
    }
    let mut ini = Ini::default();
    ini.set(
        "Housekeeper",
        "skin_folder",
        new_val.unwrap_or_default(),
    );
    match Writer::write(CONFIG_PATH, &ini) {
        Ok(()) => {
            let commit_rc = unsafe { nn_fs_commit_savedata(c"savedata".as_ptr()) };
            log::info!(
                "[housekeeper-skins] saved config (commit_rc=0x{:08x})",
                commit_rc
            );
        }
        Err(e) => {
            log::warn!("[housekeeper-skins] failed to write config: {}", e);
        }
    }
    let _ = CONFIG_DIR;
    if mounted {
        forge::fs::savedata::unmount();
    }
}
