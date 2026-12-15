#![no_std]

extern crate alloc;

mod audio;
mod config;
mod housekeeper;
mod menu;
mod skins;
mod sync;

use forge::Plugin;

const EXPECTED_PROLOGUES: &[(usize, &[u32], &str)] = &[
    (0x15339c, &[0xe92d41f0], "buildResourcePath"),
    (0x539da4, &[0xe92d4830], "uModel::draw"),
    (0x4f03a8, &[0xe92d4bf0], "sSound::playUnitSe"),
    (0x78a23c, &[0xe92d4070], "uUIRoomService::onStart"),
    (0x78a784, &[0xe92d4800], "uUIRoomService::onEnd"),
    (0x78b474, &[0xe92d4bf0], "uUIRoomService::openChangeMenu"),
    (0x78b904, &[0xe92d41f0], "uUIRoomService::updateChangeMenu"),
    (0x62616c, &[0xe92d4ff0], "cUIORoomServiceChange::updateRows"),
    (0x6c1908, &[0xe92d4800], "uLobbyNpc::getTargetArrowOffset"),
    (0x288d10, &[0xe92d4ff0, 0xe51ff004], "uPlayer::attachArmorPart"),
];

fn verify_prologues(base: u32) -> bool {
    let mut ok = true;
    for &(off, expected, name) in EXPECTED_PROLOGUES {
        let actual = unsafe { *((base as usize + off) as *const u32) };
        if !expected.contains(&actual) {
            log::error!(
                "[housekeeper-skins] prologue mismatch at {} (+0x{:x}): expected {:08x?}, got 0x{:08x}",
                name,
                off,
                expected,
                actual
            );
            ok = false;
        }
    }
    ok
}

struct HousekeeperSkinsPlugin;

#[forge::plugin]
impl Plugin for HousekeeperSkinsPlugin {
    const NAME: &'static str = "Housekeeper Skins";

    fn new() -> Self {
        let base = forge::mem::text_addr();
        if !verify_prologues(base) {
            log::error!("[housekeeper-skins] aborting hook installation due to binary mismatch");
            return Self;
        }

        housekeeper::install_hooks(base);
        menu::install_hooks(base);
        log::info!("[housekeeper-skins] installed all 10 hooks at base 0x{:08x}", base);

        skins::scan_skins(false);
        config::load_config();
        housekeeper::init_from_config();
        audio::init();

        Self
    }

    fn on_update(&mut self, _dt: f32) {
        housekeeper::tick();
    }
}
