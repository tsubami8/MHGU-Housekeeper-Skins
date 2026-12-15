use alloc::alloc::{Layout, alloc_zeroed};
use alloc::boxed::Box;
use core::ffi::c_void;
use core::sync::atomic::{AtomicBool, AtomicU32, Ordering};

use crate::sync::SpinLock;

const ENTER_WAV_PATH: &str = "app:/nativeNX/housekeeper_skins/voice_enter.wav";
const EXIT_WAV_PATH: &str = "app:/nativeNX/housekeeper_skins/voice_exit.wav";

const CHUNK_BYTES: usize = 16384; // 4 * 4096 = ~85.3ms at 48kHz stereo PCM16
const NUM_BUFFERS: usize = 4;

#[repr(C, align(16))]
struct AudioOut {
    raw: [u64; 16],
}

#[repr(C)]
struct AudioOutParameter {
    sample_rate: u32,
    channel_count: u16,
    reserved: u16,
}

#[repr(C, align(8))]
struct AudioOutBuffer {
    raw: [u64; 6],
}

unsafe extern "C" {
    #[link_name = "_ZN2nn5audio27InitializeAudioOutParameterEPNS0_17AudioOutParameterE"]
    fn nn_audio_init_param(param: *mut AudioOutParameter);

    #[link_name = "_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE"]
    fn nn_audio_open_default(out: *mut AudioOut, param: *const AudioOutParameter) -> u32;

    #[link_name = "_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE"]
    fn nn_audio_start(out: *mut AudioOut) -> u32;

    #[link_name = "_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE"]
    fn nn_audio_stop(out: *mut AudioOut) -> u32;

    #[link_name = "_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE"]
    fn nn_audio_close(out: *mut AudioOut);

    #[link_name = "_ZN2nn5audio21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvjj"]
    fn nn_audio_set_buffer_info(
        buf: *mut AudioOutBuffer,
        data: *mut c_void,
        buffer_size: usize,
        data_size: usize,
    );

    #[link_name = "_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE"]
    fn nn_audio_append_buffer(out: *mut AudioOut, buf: *mut AudioOutBuffer) -> bool;

    #[link_name = "_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE"]
    fn nn_audio_get_released_buffer(out: *mut AudioOut) -> *mut AudioOutBuffer;

    #[link_name = "_ZN2nn5audio21GetAudioOutSampleRateEPKNS0_8AudioOutE"]
    fn nn_audio_get_sample_rate(out: *const AudioOut) -> u32;

    #[link_name = "_ZN2nn5audio23GetAudioOutChannelCountEPKNS0_8AudioOutE"]
    fn nn_audio_get_channel_count(out: *const AudioOut) -> u32;

    #[link_name = "_ZN2nn2os11SleepThreadENS_8TimeSpanE"]
    fn nn_os_sleep_thread(ns: i64);
}

struct PcmClip {
    // 48kHz stereo interleaved i16 bytes (LE)
    data: Box<[u8]>,
}

struct AudioAssets {
    enter: Option<PcmClip>,
    exit: Option<PcmClip>,
}

static ASSETS: SpinLock<Option<AudioAssets>> = SpinLock::new(None);
static WORKER_STARTED: AtomicBool = AtomicBool::new(false);
static AUDIO_FAILED: AtomicBool = AtomicBool::new(false);
static EXIT_VOICE_DISABLED: AtomicBool = AtomicBool::new(false);
static PENDING_CMD: AtomicU32 = AtomicU32::new(0); // 1 = enter, 2 = exit
static CMD_GEN: AtomicU32 = AtomicU32::new(0);

#[derive(Copy, Clone, Eq, PartialEq)]
pub enum VoiceKind {
    Enter = 1,
    Exit = 2,
}

pub fn disable_exit_voice(reason: &str) {
    EXIT_VOICE_DISABLED.store(true, Ordering::Release);
    log::warn!("[housekeeper-skins] exit voice disabled: {}", reason);
}

pub fn init() {
    if WORKER_STARTED.swap(true, Ordering::AcqRel) {
        return;
    }

    let enter = load_wav_clip(ENTER_WAV_PATH);
    let exit = load_wav_clip(EXIT_WAV_PATH);

    log::info!(
        "[housekeeper-skins] audio clips loaded: enter={}B exit={}B",
        enter.as_ref().map(|c| c.data.len()).unwrap_or(0),
        exit.as_ref().map(|c| c.data.len()).unwrap_or(0),
    );

    if exit.is_none() {
        disable_exit_voice("voice_exit.wav missing or invalid");
    }
    if enter.is_none() && exit.is_none() {
        log::warn!("[housekeeper-skins] no voice WAVs found, audio thread not started");
        return;
    }

    *ASSETS.lock() = Some(AudioAssets { enter, exit });

    let thread = forge::os::thread::Builder::new()
        .name("hs_audio")
        .priority(18)
        .stack_size(0x8000)
        .spawn(audio_worker);
    Box::leak(Box::new(thread));
}

pub fn play_voice(kind: VoiceKind) {
    if AUDIO_FAILED.load(Ordering::Acquire) {
        return;
    }
    if kind == VoiceKind::Exit && EXIT_VOICE_DISABLED.load(Ordering::Acquire) {
        return;
    }
    if !WORKER_STARTED.load(Ordering::Acquire) {
        init();
    }
    log::info!(
        "[housekeeper-skins] queuing voice={}",
        if kind == VoiceKind::Enter { "enter" } else { "exit" }
    );
    PENDING_CMD.store(kind as u32, Ordering::Release);
    CMD_GEN.fetch_add(1, Ordering::AcqRel);
}

fn audio_worker() {
    let mut audio_out = Box::new(AudioOut { raw: [0; 16] });
    let mut param = AudioOutParameter {
        sample_rate: 0,
        channel_count: 0,
        reserved: 0,
    };

    unsafe {
        nn_audio_init_param(&mut param);
        param.sample_rate = 48000;
        param.channel_count = 2;
    }

    let rc = unsafe { nn_audio_open_default(&mut *audio_out, &param) };
    if rc != 0 {
        log::warn!(
            "[housekeeper-skins] OpenDefaultAudioOut failed: 0x{:08x} (disabling voice playback)",
            rc
        );
        AUDIO_FAILED.store(true, Ordering::Release);
        return;
    }

    let sr = unsafe { nn_audio_get_sample_rate(&*audio_out) };
    let ch = unsafe { nn_audio_get_channel_count(&*audio_out) };
    log::info!(
        "[housekeeper-skins] AudioOut opened: rate={} channels={}",
        sr,
        ch
    );

    let rc = unsafe { nn_audio_start(&mut *audio_out) };
    if rc != 0 {
        log::warn!(
            "[housekeeper-skins] StartAudioOut failed: 0x{:08x} (disabling voice playback)",
            rc
        );
        unsafe { nn_audio_close(&mut *audio_out) };
        AUDIO_FAILED.store(true, Ordering::Release);
        return;
    }

    // Allocate 4KB-aligned chunk buffers + AudioOutBuffer structs
    let layout = Layout::from_size_align(CHUNK_BYTES, 4096).expect("valid chunk layout");
    let mut bufs: [Box<AudioOutBuffer>; NUM_BUFFERS] = core::array::from_fn(|_| {
        Box::new(AudioOutBuffer { raw: [0; 6] })
    });
    let mut mems: [*mut u8; NUM_BUFFERS] = [core::ptr::null_mut(); NUM_BUFFERS];
    let mut free_mask: u32 = (1 << NUM_BUFFERS) - 1;
    for i in 0..NUM_BUFFERS {
        let p = unsafe { alloc_zeroed(layout) };
        if p.is_null() {
            log::warn!("[housekeeper-skins] failed to allocate audio buffer");
            let _ = unsafe { nn_audio_stop(&mut *audio_out) };
            unsafe { nn_audio_close(&mut *audio_out) };
            AUDIO_FAILED.store(true, Ordering::Release);
            return;
        }
        mems[i] = p;
    }

    let mut seen_gen = CMD_GEN.load(Ordering::Acquire);
    let mut active_kind: Option<VoiceKind> = None;
    let mut cursor: usize = 0;

    loop {
        // Reclaim any released buffers first
        loop {
            let rel = unsafe { nn_audio_get_released_buffer(&mut *audio_out) };
            if rel.is_null() {
                break;
            }
            for i in 0..NUM_BUFFERS {
                if core::ptr::eq(rel, &*bufs[i]) {
                    free_mask |= 1 << i;
                    break;
                }
            }
        }

        // Check if a new voice request arrived
        let cur_gen = CMD_GEN.load(Ordering::Acquire);
        if cur_gen != seen_gen {
            seen_gen = cur_gen;
            let cmd = PENDING_CMD.load(Ordering::Acquire);
            active_kind = match cmd {
                1 => Some(VoiceKind::Enter),
                2 => Some(VoiceKind::Exit),
                _ => None,
            };
            cursor = 0;
        }

        // Feed available buffers if a clip is actively playing
        if let Some(kind) = active_kind {
            while free_mask != 0 {
                let slot = free_mask.trailing_zeros() as usize;
                let copied = copy_clip_chunk(kind, cursor, mems[slot], CHUNK_BYTES);
                if copied == 0 {
                    active_kind = None;
                    break;
                }
                cursor += copied;
                unsafe {
                    nn_audio_set_buffer_info(
                        &mut *bufs[slot],
                        mems[slot].cast(),
                        CHUNK_BYTES,
                        CHUNK_BYTES,
                    );
                    if nn_audio_append_buffer(&mut *audio_out, &mut *bufs[slot]) {
                        free_mask &= !(1 << slot);
                    } else {
                        break;
                    }
                }
            }
        }

        unsafe {
            nn_os_sleep_thread(10_000_000); // 10 ms
        }
    }
}

fn copy_clip_chunk(kind: VoiceKind, offset: usize, dst: *mut u8, cap: usize) -> usize {
    let guard = ASSETS.lock();
    let Some(assets) = guard.as_ref() else {
        return 0;
    };
    let clip = match kind {
        VoiceKind::Enter => assets.enter.as_ref(),
        VoiceKind::Exit => assets.exit.as_ref(),
    };
    let Some(clip) = clip else {
        return 0;
    };
    if offset >= clip.data.len() {
        return 0;
    }
    let rem = clip.data.len() - offset;
    let take = rem.min(cap);
    unsafe {
        core::ptr::copy_nonoverlapping(clip.data.as_ptr().add(offset), dst, take);
        if take < cap {
            core::ptr::write_bytes(dst.add(take), 0, cap - take);
        }
    }
    take
}

fn load_wav_clip(path: &str) -> Option<PcmClip> {
    let raw = forge::fs::read(path)?;
    parse_wav(&raw)
}

fn parse_wav(raw: &[u8]) -> Option<PcmClip> {
    if raw.len() < 44 || &raw[0..4] != b"RIFF" || &raw[8..12] != b"WAVE" {
        return None;
    }

    let mut pos = 12usize;
    let mut channels = 0u16;
    let mut sample_rate = 0u32;
    let mut bits_per_sample = 0u16;
    let mut audio_format = 0u16;
    let mut pcm_range: Option<(usize, usize)> = None;

    while pos + 8 <= raw.len() {
        let id = &raw[pos..pos + 4];
        let size = u32::from_le_bytes([raw[pos + 4], raw[pos + 5], raw[pos + 6], raw[pos + 7]]) as usize;
        let body_start = pos + 8;
        let body_end = body_start.saturating_add(size).min(raw.len());

        if id == b"fmt " && body_end >= body_start + 16 {
            audio_format = u16::from_le_bytes([raw[body_start], raw[body_start + 1]]);
            channels = u16::from_le_bytes([raw[body_start + 2], raw[body_start + 3]]);
            sample_rate = u32::from_le_bytes([
                raw[body_start + 4],
                raw[body_start + 5],
                raw[body_start + 6],
                raw[body_start + 7],
            ]);
            bits_per_sample = u16::from_le_bytes([raw[body_start + 14], raw[body_start + 15]]);
        } else if id == b"data" {
            pcm_range = Some((body_start, body_end));
        }

        // RIFF chunks are word-aligned
        pos = body_start.saturating_add(size + (size & 1));
    }

    if audio_format != 1 || bits_per_sample != 16 || (channels != 1 && channels != 2) || sample_rate == 0 {
        log::warn!(
            "[housekeeper-skins] unsupported WAV fmt={} ch={} rate={} bits={}",
            audio_format,
            channels,
            sample_rate,
            bits_per_sample
        );
        return None;
    }

    let (start, end) = pcm_range?;
    let src = &raw[start..end];

    if sample_rate == 48000 && channels == 2 {
        return Some(PcmClip {
            data: src.to_vec().into_boxed_slice(),
        });
    }

    // Simple linear resampler to 48kHz stereo PCM16 if user swaps in another WAV later
    let src_frame_bytes = (channels as usize) * 2;
    let src_frames = src.len() / src_frame_bytes;
    if src_frames == 0 {
        return None;
    }
    let dst_frames = ((src_frames as u64) * 48000 / (sample_rate as u64)) as usize;
    let mut out = alloc::vec![0u8; dst_frames * 4];

    for i in 0..dst_frames {
        let src_pos = (i as u64) * (sample_rate as u64);
        let idx = ((src_pos / 48000) as usize).min(src_frames - 1);
        let base = idx * src_frame_bytes;
        let (l, r) = if channels == 1 {
            let s = &src[base..base + 2];
            (s, s)
        } else {
            (&src[base..base + 2], &src[base + 2..base + 4])
        };
        out[i * 4] = l[0];
        out[i * 4 + 1] = l[1];
        out[i * 4 + 2] = r[0];
        out[i * 4 + 3] = r[1];
    }

    Some(PcmClip {
        data: out.into_boxed_slice(),
    })
}
