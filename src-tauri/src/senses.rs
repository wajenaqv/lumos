// What this PC can tell about you, asked of Windows directly:
//  - how long since the keyboard or mouse was touched (for time at the PC)
//  - which programs are recording from a microphone right now (for On Air)
//  - whether something is playing (a film needs no hands: you're still at the PC)
// Nothing here leaves this computer.

#[cfg(windows)]
pub use win::{idle_seconds, playing, recording};

#[cfg(not(windows))]
pub fn idle_seconds() -> u64 {
    0
}
#[cfg(not(windows))]
pub fn recording() -> Vec<String> {
    Vec::new()
}
#[cfg(not(windows))]
pub fn playing() -> bool {
    false
}

#[cfg(windows)]
mod win {
    use std::cell::RefCell;
    use windows::core::Interface;
    use windows::Media::Control::{GlobalSystemMediaTransportControlsSessionManager as Manager, GlobalSystemMediaTransportControlsSessionPlaybackStatus as Status};
    use windows::Win32::Foundation::CloseHandle;
    use windows::Win32::Media::Audio::{eCapture, AudioSessionStateActive, IAudioSessionControl2, IAudioSessionManager2, IMMDeviceEnumerator, MMDeviceEnumerator, DEVICE_STATE_ACTIVE};
    use windows::Win32::System::Com::{CoCreateInstance, CoInitializeEx, CLSCTX_ALL, COINIT_MULTITHREADED};
    use windows::Win32::System::SystemInformation::GetTickCount;
    use windows::Win32::System::Threading::{OpenProcess, QueryFullProcessImageNameW, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION};
    use windows::Win32::UI::Input::KeyboardAndMouse::{GetLastInputInfo, LASTINPUTINFO};

    pub fn idle_seconds() -> u64 {
        let mut i = LASTINPUTINFO { cbSize: std::mem::size_of::<LASTINPUTINFO>() as u32, dwTime: 0 };
        unsafe {
            if !GetLastInputInfo(&mut i).as_bool() {
                return 0;
            }
            (GetTickCount().wrapping_sub(i.dwTime) / 1000) as u64
        }
    }

    fn process_name(pid: u32) -> String {
        unsafe {
            let Ok(h) = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, pid) else { return format!("pid {pid}") };
            let mut buf = [0u16; 512];
            let mut len = buf.len() as u32;
            let ok = QueryFullProcessImageNameW(h, PROCESS_NAME_WIN32, windows::core::PWSTR(buf.as_mut_ptr()), &mut len).is_ok();
            let _ = CloseHandle(h);
            if !ok {
                return format!("pid {pid}");
            }
            let path = String::from_utf16_lossy(&buf[..len as usize]);
            let file = path.rsplit('\\').next().unwrap_or(&path);
            file.strip_suffix(".exe").or_else(|| file.strip_suffix(".EXE")).unwrap_or(file).to_string()
        }
    }

    /// The programs with a live recording session on any microphone, by name (e.g. "Discord").
    pub fn recording() -> Vec<String> {
        let mut names: Vec<String> = Vec::new();
        unsafe {
            let _ = CoInitializeEx(None, COINIT_MULTITHREADED);
            let Ok(en) = CoCreateInstance::<_, IMMDeviceEnumerator>(&MMDeviceEnumerator, None, CLSCTX_ALL) else { return names };
            let Ok(devices) = en.EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE) else { return names };
            let n = devices.GetCount().unwrap_or(0);
            for i in 0..n {
                let Ok(device) = devices.Item(i) else { continue };
                let Ok(manager) = device.Activate::<IAudioSessionManager2>(CLSCTX_ALL, None) else { continue };
                let Ok(sessions) = manager.GetSessionEnumerator() else { continue };
                for k in 0..sessions.GetCount().unwrap_or(0) {
                    let Ok(s) = sessions.GetSession(k) else { continue };
                    if s.GetState().ok() != Some(AudioSessionStateActive) {
                        continue;
                    }
                    let Ok(s2) = s.cast::<IAudioSessionControl2>() else { continue };
                    let Ok(pid) = s2.GetProcessId() else { continue };
                    let name = process_name(pid);
                    if !names.contains(&name) {
                        names.push(name);
                    }
                }
            }
        }
        names.sort();
        names
    }

    thread_local! {
        /// Windows' list of players, kept: asking for a new one each time leaks threads,
        /// here and in Windows' own media service.
        static PLAYERS: RefCell<Option<Manager>> = const { RefCell::new(None) };
    }

    /// Something is playing (in any player that tells Windows: Spotify, browsers, ...).
    pub fn playing() -> bool {
        PLAYERS.with_borrow_mut(|kept| {
            let answer = any_playing(kept);
            if answer.is_err() {
                *kept = None; // the media service may have restarted: a new list next time
            }
            answer.unwrap_or(false)
        })
    }

    fn any_playing(kept: &mut Option<Manager>) -> windows::core::Result<bool> {
        let players = match kept {
            Some(m) => m,
            None => kept.insert(Manager::RequestAsync()?.get()?),
        };
        for s in players.GetSessions()? {
            if s.GetPlaybackInfo().and_then(|i| i.PlaybackStatus()).ok() == Some(Status::Playing) {
                return Ok(true);
            }
        }
        Ok(false)
    }
}
