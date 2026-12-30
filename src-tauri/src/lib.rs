// Lumos: a tray app that paints a small Wi-Fi cube's screen. At rest it shows your time at the
// PC today and the weather; the whole screen turns red when you're on air (a microphone in use, or
// live in a Discord voice channel); muted, deafened and Discord messages get their own panels.
//
// cube.rs     the cube's link (it connects to us) and pictures
// paint.rs    the screens
// senses.rs   keyboard and mouse idle time, microphones in use, something playing
// weather.rs  Open-Meteo
// discord.rs  the Discord app's local link

mod cube;
mod discord;
pub mod paint;
mod senses;
mod weather;

use paint::Rgb;
use serde::{Deserialize, Serialize};
use std::path::PathBuf;
use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tauri::menu::{CheckMenuItem, Menu, MenuItem, PredefinedMenuItem};
use tauri::tray::TrayIconBuilder;
use tauri::{AppHandle, Manager, RunEvent, WebviewUrl, WebviewWindowBuilder};
use tauri_plugin_autostart::ManagerExt;

pub fn now_s() -> u64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0)
}

// ---------- settings ----------

/// Saved choices (settings.json in the app's config folder).
#[derive(Clone, Serialize, Deserialize, PartialEq)]
#[serde(default)]
pub struct Settings {
    /// the frame's two colours: it runs from one to the other round the screen
    pub frame: [Rgb; 2],
    /// backlight, percent
    pub brightness: u8,
    /// the cube's own clock (when this PC is off): 21:45, or 9:45
    pub h24: bool,
    pub fahrenheit: bool,
    pub show_feels: bool,
    /// where the weather is for; none until chosen
    pub place: Option<weather::Place>,
    /// a program recording from a microphone puts you on air
    pub on_air_mic: bool,
    /// ... except these (by program name)
    pub ignore: Vec<String>,
    /// no keyboard or mouse for this long and nothing playing: you're away
    pub away_minutes: u32,
    pub discord: discord::Keys,
    pub discord_on: bool,
    pub discord_messages: bool,
    pub discord_call_info: bool,
    /// the port the cube connects to
    pub port: u16,
    /// set once the first run has turned on starting with Windows
    pub started_before: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            frame: [[255, 20, 40], [255, 60, 160]],
            brightness: 80,
            h24: true,
            fahrenheit: false,
            show_feels: true,
            place: None,
            on_air_mic: true,
            ignore: vec!["MedalEncoder".into(), "NVIDIA Share".into(), "nvcontainer".into()],
            away_minutes: 5,
            discord: discord::Keys::default(),
            discord_on: true,
            discord_messages: true,
            discord_call_info: true,
            port: 8766,
            started_before: false,
        }
    }
}

fn config_dir(app: &AppHandle) -> PathBuf {
    app.path().app_config_dir().unwrap_or_else(|_| PathBuf::from("."))
}

fn load_settings(app: &AppHandle) -> Settings {
    std::fs::read_to_string(config_dir(app).join("settings.json"))
        .ok()
        .and_then(|s| serde_json::from_str(s.trim_start_matches('\u{feff}')).ok())
        .unwrap_or_default()
}

fn save_settings(app: &AppHandle, s: &Settings) {
    let dir = config_dir(app);
    let _ = std::fs::create_dir_all(&dir);
    let _ = std::fs::write(dir.join("settings.json"), serde_json::to_string_pretty(s).unwrap());
}

// ---------- time at the PC ----------

#[derive(Clone, Default, Serialize, Deserialize)]
struct Today {
    day: String,
    seconds: f64,
    /// the day minute by minute from 4 am: 0 nothing known (Lumos wasn't running), 1 away, 2 here, 3 on air
    #[serde(default)]
    minutes: Vec<u8>,
}

/// A finished day, kept for good: its time at the PC, and the day minute by minute as a string of
/// digits (see Today.minutes), 1,440 long.
#[derive(Clone, Default, Serialize, Deserialize)]
struct Day {
    seconds: f64,
    minutes: String,
}

fn day_of(t: &Today) -> Day {
    let mut m: Vec<u8> = t.minutes.clone();
    m.resize(1440, 0);
    Day { seconds: t.seconds, minutes: m.iter().map(|v| (b'0' + v.min(&3)) as char).collect() }
}

fn load_history(data: &std::path::Path) -> std::collections::BTreeMap<String, Day> {
    std::fs::read_to_string(data.join("history.json")).ok().and_then(|s| serde_json::from_str(&s).ok()).unwrap_or_default()
}

/// Files a finished day into the history (once; a day already there is kept as it is unless this
/// one has more in it).
fn archive(data: &std::path::Path, t: &Today) {
    if t.day.is_empty() || (t.seconds <= 0.0 && t.minutes.iter().all(|v| *v == 0)) {
        return;
    }
    let mut h = load_history(data);
    let new = day_of(t);
    if h.get(&t.day).is_some_and(|old| old.seconds >= new.seconds) {
        return;
    }
    h.insert(t.day.clone(), new);
    let _ = std::fs::create_dir_all(data);
    let tmp = data.join("history.json.new");
    if std::fs::write(&tmp, serde_json::to_string(&h).unwrap()).is_ok() {
        let _ = std::fs::rename(&tmp, data.join("history.json"));
    }
}

/// Minutes since the day started (4 am), 0..1440.
fn minute_now() -> usize {
    ((now_s() as i64 + local_offset_s() - 4 * 3600).rem_euclid(86400) / 60) as usize
}

/// The day the count belongs to: it starts again at 4 in the morning.
fn day_now() -> String {
    // local time without a time zone library: the offset Windows uses now
    let local = now_s() as i64 + local_offset_s() - 4 * 3600;
    let days = local.div_euclid(86400);
    // days since 1970-01-01 to a date (Howard Hinnant's algorithm)
    let z = days + 719468;
    let era = z.div_euclid(146097);
    let doe = z - era * 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + if m <= 2 { 1 } else { 0 };
    format!("{y:04}-{m:02}-{d:02}")
}

#[cfg(windows)]
fn local_offset_s() -> i64 {
    use windows::Win32::System::Time::{GetTimeZoneInformation, TIME_ZONE_INFORMATION};
    let mut tz = TIME_ZONE_INFORMATION::default();
    let r = unsafe { GetTimeZoneInformation(&mut tz) };
    let bias = tz.Bias + if r == 2 { tz.DaylightBias } else { tz.StandardBias };
    -(bias as i64) * 60
}
#[cfg(not(windows))]
fn local_offset_s() -> i64 {
    0
}

// ---------- what the cube shows ----------

#[derive(Clone, PartialEq, Debug)]
enum Screen {
    Rest { minutes: u32, temp: Option<i32>, condition: String, feels: Option<i32> },
    OnAir(String, String),
    Muted(String, String),
    Deafened(String, String),
    Message(String, String),
}

fn paint(s: &Screen, set: &Settings) -> paint::Canvas {
    match s {
        Screen::Rest { minutes, temp, condition, feels } => paint::rest(set.frame[0], set.frame[1], *minutes, &paint::Weather { temp: *temp, condition, feels: *feels }),
        Screen::OnAir(a, b) => paint::on_air(a, b),
        Screen::Muted(a, b) => paint::quiet(paint::Quiet::Muted, a, b),
        Screen::Deafened(a, b) => paint::quiet(paint::Quiet::Deafened, a, b),
        Screen::Message(a, b) => paint::message(a, b),
    }
}

/// Everything Lumos knows, shared between the threads and the window.
pub struct Lumos {
    settings: Mutex<Settings>,
    weather: Mutex<Option<weather::Now>>,
    weather_note: Mutex<String>,
    microphone: Mutex<Vec<String>>,
    idle: Mutex<u64>,
    present: Mutex<bool>,
    today: Mutex<Today>,
    /// a screen tried out from the window, until then
    trying: Mutex<Option<(Screen, Instant)>>,
    shown: Mutex<Option<Screen>>,
    cube: cube::Cube,
    discord: discord::Discord,
    wake: Mutex<Sender<()>>,
    weather_wake: Mutex<Sender<()>>,
    data: PathBuf,
}

fn pretty(name: &str) -> String {
    match name {
        "chrome" => "Chrome".into(),
        "msedge" => "Edge".into(),
        "firefox" => "Firefox".into(),
        "VoiceRecorder" => "Recorder".into(),
        "ms-teams" => "Teams".into(),
        "obs64" => "OBS".into(),
        n => {
            let mut c = n.chars();
            c.next().map(|f| f.to_uppercase().chain(c).collect::<String>()).unwrap_or_default().chars().take(16).collect()
        }
    }
}

fn clean(s: &str) -> String {
    s.chars().filter(|c| (*c as u32) >= 32 && (*c as u32) < 0x250).collect::<String>().split_whitespace().collect::<Vec<_>>().join(" ")
}

impl Lumos {
    fn want(&self) -> Screen {
        if let Some((s, until)) = self.trying.lock().unwrap().clone() {
            if Instant::now() < until {
                return s;
            }
        }
        let set = self.settings.lock().unwrap().clone();
        let voice = self.discord.voice.lock().unwrap().clone();
        let discord_live = set.discord_on && voice.linked;
        // someone wrote: their name for 7 seconds
        if discord_live && set.discord_messages {
            if let Some((title, at)) = self.discord.message.lock().unwrap().clone() {
                if now_s() < at + 7 {
                    // Discord titles a message "Name" for a direct one, or "Name (#channel, Server)"
                    let t = clean(&title);
                    let (who, place) = match (t.find(" ("), t.ends_with(')')) {
                        (Some(i), true) => (t[..i].to_string(), t[i + 2..t.len() - 1].to_string()),
                        _ => (t.clone(), String::new()),
                    };
                    return Screen::Message(who, place);
                }
            }
        }
        let mut talking: Vec<String> = if set.on_air_mic {
            self.microphone.lock().unwrap().iter().filter(|n| !set.ignore.iter().any(|i| i.eq_ignore_ascii_case(n))).cloned().collect()
        } else {
            Vec::new()
        };
        // when Discord itself says what you're doing, believe it over "Discord has the microphone open"
        if discord_live {
            talking.retain(|n| !n.to_lowercase().contains("discord"));
        }
        if let Some(first) = talking.first() {
            return Screen::OnAir(format!("mic · {}", pretty(first)), String::new());
        }
        if discord_live && voice.in_voice {
            let channel = clean(&voice.channel);
            let info = if set.discord_call_info {
                let mins = if voice.since > 0 { (now_s().saturating_sub(voice.since)) / 60 } else { 0 };
                let long = if mins >= 60 { format!("{}h {:02}m", mins / 60, mins % 60) } else { format!("{mins}m") };
                format!("{} {} · {long}", voice.people, if voice.people == 1 { "person" } else { "people" })
            } else {
                String::new()
            };
            let place = if channel.is_empty() { "voice".to_string() } else { channel.clone() };
            if voice.deaf {
                return Screen::Deafened(place, info);
            }
            if voice.mute {
                return Screen::Muted(place, info);
            }
            return Screen::OnAir(if channel.is_empty() { "Discord".into() } else { format!("Discord · {channel}") }, info);
        }
        let minutes = (self.today.lock().unwrap().seconds / 60.0) as u32;
        let w = self.weather.lock().unwrap().clone();
        let deg = |c: f64| if set.fahrenheit { (c * 9.0 / 5.0 + 32.0).round() as i32 } else { c.round() as i32 };
        match (w, &set.place) {
            (Some(w), Some(_)) => Screen::Rest {
                minutes,
                temp: Some(deg(w.temp_c)),
                condition: weather::caption(w.code, w.is_day).to_string(),
                feels: set.show_feels.then(|| deg(w.feels_c)),
            },
            (_, None) => Screen::Rest { minutes, temp: None, condition: "set a place".into(), feels: None },
            (None, Some(_)) => Screen::Rest { minutes, temp: None, condition: String::new(), feels: None },
        }
    }

    fn poke(&self) {
        let _ = self.wake.lock().unwrap().send(());
    }

    /// The cube's own settings: backlight, and how its clock looks when this PC is off.
    fn tell_cube(&self) {
        let set = self.settings.lock().unwrap().clone();
        self.cube.backlight(set.brightness);
        let offset = self.weather.lock().unwrap().as_ref().map(|w| w.utc_offset).unwrap_or_else(local_offset_s);
        self.cube.standby(set.frame[0], set.frame[1], set.h24, set.brightness, &weather::posix_tz(offset));
    }

    fn save_today(&self) {
        let t = self.today.lock().unwrap().clone();
        let _ = std::fs::create_dir_all(&self.data);
        let _ = std::fs::write(self.data.join("time.json"), serde_json::to_string(&t).unwrap());
    }
}

/// Paints and sends whenever what the cube should show changes; senses the PC every 2 s.
fn engine(l: Arc<Lumos>, wake: Receiver<()>, hello: Receiver<()>) {
    let mut last_sense = Instant::now() - Duration::from_secs(60);
    let mut playing = false; // only known, and only asked, once you've been idle past the limit
    let mut last_play: Option<Instant> = None;
    let mut last_tick = Instant::now();
    let mut since_touch = 0.0f64; // seconds counted since the keyboard or mouse was last touched
    let mut last_save = Instant::now();
    loop {
        match wake.recv_timeout(Duration::from_millis(500)) {
            Ok(()) | Err(RecvTimeoutError::Timeout) => {}
            Err(RecvTimeoutError::Disconnected) => return,
        }
        if hello.try_recv().is_ok() {
            while hello.try_recv().is_ok() {}
            *l.shown.lock().unwrap() = None;
            l.tell_cube();
        }
        if last_sense.elapsed() >= Duration::from_secs(2) {
            last_sense = Instant::now();
            let mic = senses::recording();
            *l.microphone.lock().unwrap() = mic;
            // time at the PC
            let dt = last_tick.elapsed().as_secs_f64().min(5.0);
            last_tick = Instant::now();
            let idle = senses::idle_seconds();
            *l.idle.lock().unwrap() = idle;
            let set = l.settings.lock().unwrap().clone();
            let away = set.away_minutes.max(1) as u64 * 60;
            if idle < away {
                playing = false;
                last_play = None;
            } else if last_play.is_none_or(|t| t.elapsed() >= Duration::from_secs(60)) {
                playing = senses::playing();
                last_play = Some(Instant::now());
            }
            let limit = away * if playing { 6 } else { 1 };
            let here = idle < limit;
            // (not a screen tried out from the window; and before taking today: want() reads it)
            let trying = l.trying.lock().unwrap().as_ref().is_some_and(|(_, until)| Instant::now() < *until);
            let on_air = !trying && matches!(l.want(), Screen::OnAir(..));
            let mut t = l.today.lock().unwrap();
            let day = day_now();
            if t.day != day {
                archive(&l.data, &t); // yesterday, kept for good
                *t = Today { day, seconds: 0.0, minutes: Vec::new() };
                since_touch = 0.0;
            }
            if idle < 4 {
                since_touch = 0.0;
            }
            let mut present = l.present.lock().unwrap();
            if here {
                t.seconds += dt;
                since_touch += dt;
            } else if *present {
                t.seconds = (t.seconds - since_touch).max(0.0); // you left when you last touched it
                since_touch = 0.0;
            }
            *present = here;
            // the timeline: on air wins over here, here over away, within a minute
            let state = if on_air { 3 } else if here { 2 } else { 1 };
            t.minutes.resize(1440, 0);
            let m = minute_now();
            if state > t.minutes[m] {
                t.minutes[m] = state;
            }
        }
        if last_save.elapsed() >= Duration::from_secs(60) {
            last_save = Instant::now();
            l.save_today();
        }
        if !l.cube.state().connected {
            continue;
        }
        let want = l.want();
        if l.shown.lock().unwrap().as_ref() == Some(&want) {
            continue;
        }
        let set = l.settings.lock().unwrap().clone();
        let frame = paint(&want, &set).to_565();
        match l.cube.show(&frame) {
            Ok(()) => *l.shown.lock().unwrap() = Some(want),
            Err(e) => {
                eprintln!("cube: {e}");
                *l.shown.lock().unwrap() = None;
            }
        }
    }
}

/// The weather every 10 minutes, or straight away when the place changes.
fn weather_loop(l: Arc<Lumos>, wake: Receiver<()>) {
    loop {
        let place = l.settings.lock().unwrap().place.clone();
        if let Some(p) = place {
            match weather::fetch(&p) {
                Ok(now) => {
                    let offset_changed = l.weather.lock().unwrap().as_ref().map(|w| w.utc_offset) != Some(now.utc_offset);
                    *l.weather.lock().unwrap() = Some(now);
                    *l.weather_note.lock().unwrap() = String::new();
                    if offset_changed {
                        l.tell_cube();
                    }
                }
                Err(e) => {
                    *l.weather_note.lock().unwrap() = e;
                    let stale = l.weather.lock().unwrap().as_ref().is_some_and(|w| now_s() > w.at + 2 * 3600);
                    if stale {
                        *l.weather.lock().unwrap() = None; // better no number than a stale one
                    }
                }
            }
        } else {
            *l.weather.lock().unwrap() = None;
        }
        l.poke();
        let _ = wake.recv_timeout(Duration::from_secs(600));
        while wake.try_recv().is_ok() {}
    }
}

// ---------- the window ----------

#[derive(Serialize)]
struct AppState {
    settings: Settings,
    cube: cube::CubeState,
    discord: discord::Voice,
    weather: Option<weather::Now>,
    weather_note: String,
    minutes_today: u32,
    present: bool,
    /// today from 4 am, a byte a minute (see Today), and the minute it is now
    timeline: Vec<u8>,
    minute_now: usize,
    microphone: Vec<String>,
    autostart: bool,
    version: String,
    addresses: Vec<String>,
}

#[tauri::command]
fn state(app: AppHandle, l: tauri::State<Arc<Lumos>>) -> AppState {
    let mut settings = l.settings.lock().unwrap().clone();
    // the window gets to know a secret is there, not what it is
    if !settings.discord.client_secret.is_empty() {
        settings.discord.client_secret = "\u{2022}".repeat(12);
    }
    // (one look at today: two locks in one expression would wait on each other)
    let today = l.today.lock().unwrap().clone();
    AppState {
        settings,
        cube: l.cube.state(),
        discord: l.discord.voice.lock().unwrap().clone(),
        weather: l.weather.lock().unwrap().clone(),
        weather_note: l.weather_note.lock().unwrap().clone(),
        minutes_today: (today.seconds / 60.0) as u32,
        timeline: today.minutes,
        minute_now: minute_now(),
        present: *l.present.lock().unwrap(),
        microphone: l.microphone.lock().unwrap().clone(),
        autostart: app.autolaunch().is_enabled().unwrap_or(false),
        version: app.package_info().version.to_string(),
        addresses: cube::local_addresses(),
    }
}

#[tauri::command]
fn set_settings(app: AppHandle, l: tauri::State<Arc<Lumos>>, mut settings: Settings) -> Result<(), String> {
    let old = l.settings.lock().unwrap().clone();
    // the window never has the secret: keep the saved one unless a new one was typed
    if settings.discord.client_secret.chars().all(|c| c == '\u{2022}') {
        settings.discord.client_secret = old.discord.client_secret.clone();
    }
    settings.brightness = settings.brightness.clamp(5, 100);
    settings.away_minutes = settings.away_minutes.clamp(1, 120);
    settings.started_before = old.started_before;
    *l.settings.lock().unwrap() = settings.clone();
    save_settings(&app, &settings);
    l.discord.set_keys(settings.discord.clone());
    if settings.place != old.place {
        *l.weather.lock().unwrap() = None;
        let _ = l.weather_wake.lock().unwrap().send(());
    }
    if (settings.frame, settings.h24, settings.brightness) != (old.frame, old.h24, old.brightness) {
        l.tell_cube();
    }
    if settings.frame != old.frame {
        // the screens don't name their colours: paint again even though what they say is the same
        *l.shown.lock().unwrap() = None;
    }
    l.poke();
    std::fs::metadata(config_dir(&app).join("settings.json")).map(|_| ()).map_err(|e| format!("couldn't save the settings: {e}"))
}

#[tauri::command]
async fn search_places(name: String) -> Result<Vec<weather::Place>, String> {
    tauri::async_runtime::spawn_blocking(move || weather::search(&name)).await.map_err(|e| e.to_string())?
}

fn sample(which: &str, l: &Lumos) -> Option<Screen> {
    Some(match which {
        "rest" => match l.want() {
            s @ Screen::Rest { .. } => s,
            _ => Screen::Rest { minutes: 400, temp: Some(24), condition: "Clear".into(), feels: Some(23) },
        },
        "air" => Screen::OnAir("Discord · General".into(), "4 people · 1h 12m".into()),
        "muted" => Screen::Muted("General".into(), "4 people · 1h 12m".into()),
        "deaf" => Screen::Deafened("General".into(), "4 people · 1h 12m".into()),
        "message" => Screen::Message("A friend".into(), "#general, Your Server".into()),
        _ => return None,
    })
}

/// A screen as RGBA (240 x 240), for the window's previews: "now" (what the cube should show),
/// "rest", "air", "muted", "deaf", "message" or "standby".
#[tauri::command]
fn preview(l: tauri::State<Arc<Lumos>>, which: String) -> tauri::ipc::Response {
    let set = l.settings.lock().unwrap().clone();
    let c = match which.as_str() {
        "standby" => paint::standby(set.frame[0], set.frame[1], set.h24),
        "now" => paint(&l.want(), &set),
        w => paint(&sample(w, &l).unwrap_or_else(|| l.want()), &set),
    };
    tauri::ipc::Response::new(c.to_rgba())
}

/// Shows a screen on the cube for 6 seconds.
#[tauri::command]
fn try_on_cube(l: tauri::State<Arc<Lumos>>, which: String) {
    if let Some(s) = sample(&which, &l) {
        *l.trying.lock().unwrap() = Some((s, Instant::now() + Duration::from_secs(6)));
        l.poke();
        let l2 = l.inner().clone();
        std::thread::spawn(move || {
            std::thread::sleep(Duration::from_millis(6100));
            l2.poke();
        });
    }
}

#[derive(Serialize)]
struct HistoryDay {
    day: String,
    seconds: f64,
    minutes: String,
}

/// Every kept day, oldest first, today last.
#[tauri::command]
fn history(l: tauri::State<Arc<Lumos>>) -> Vec<HistoryDay> {
    let mut out: Vec<HistoryDay> = load_history(&l.data).into_iter().map(|(day, d)| HistoryDay { day, seconds: d.seconds, minutes: d.minutes }).collect();
    let t = l.today.lock().unwrap().clone();
    out.retain(|d| d.day != t.day);
    let d = day_of(&t);
    out.push(HistoryDay { day: t.day, seconds: d.seconds, minutes: d.minutes });
    out
}

/// Forgets the Discord application and its token.
#[tauri::command]
fn discord_unlink(app: AppHandle, l: tauri::State<Arc<Lumos>>) {
    let mut s = l.settings.lock().unwrap();
    s.discord = discord::Keys::default();
    save_settings(&app, &s);
    l.discord.set_keys(discord::Keys::default());
    drop(s);
    l.poke();
}

#[tauri::command]
fn set_autostart(app: AppHandle, on: bool) -> Result<(), String> {
    let a = app.autolaunch();
    if on { a.enable() } else { a.disable() }.map_err(|e| e.to_string())
}

/// The window is made when it's opened and destroyed when it's closed (a hidden webview still
/// costs memory).
fn show_window(app: &AppHandle) {
    if let Some(w) = app.get_webview_window("main") {
        let _ = w.unminimize();
        let _ = w.show();
        let _ = w.set_focus();
        return;
    }
    let _ = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
        .title("Lumos")
        .inner_size(1180.0, 760.0)
        .min_inner_size(880.0, 640.0)
        .background_color(tauri::window::Color(10, 10, 14, 255))
        .build();
}

fn build_tray(app: &AppHandle, l: Arc<Lumos>) -> tauri::Result<()> {
    let status = MenuItem::with_id(app, "status", "waiting for the cube…", false, None::<&str>)?;
    let autostart = CheckMenuItem::with_id(app, "autostart", "Start with Windows", true, app.autolaunch().is_enabled().unwrap_or(false), None::<&str>)?;
    let menu = Menu::with_items(
        app,
        &[
            &status,
            &PredefinedMenuItem::separator(app)?,
            &MenuItem::with_id(app, "open", "Open Lumos…", true, None::<&str>)?,
            &autostart,
            &PredefinedMenuItem::separator(app)?,
            &MenuItem::with_id(app, "quit", "Quit", true, None::<&str>)?,
        ],
    )?;
    let autostart_item = autostart.clone();
    let tray = TrayIconBuilder::with_id("main")
        .icon(app.default_window_icon().unwrap().clone())
        .tooltip("Lumos")
        .menu(&menu)
        .show_menu_on_left_click(false)
        .on_menu_event(move |app, e| match e.id.as_ref() {
            "open" => show_window(app),
            "quit" => app.exit(0),
            "autostart" => {
                let a = app.autolaunch();
                let on = !a.is_enabled().unwrap_or(false);
                let _ = if on { a.enable() } else { a.disable() };
                let _ = autostart_item.set_checked(on);
            }
            _ => {}
        })
        .on_tray_icon_event(|tray, e| {
            if let tauri::tray::TrayIconEvent::Click { button: tauri::tray::MouseButton::Left, button_state: tauri::tray::MouseButtonState::Up, .. } = e {
                show_window(tray.app_handle());
            }
        })
        .build(app)?;
    std::thread::spawn(move || loop {
        let c = l.cube.state();
        let line = if c.connected {
            match l.shown.lock().unwrap().clone() {
                Some(Screen::OnAir(..)) => "Cube connected · on air".to_string(),
                Some(Screen::Muted(..)) => "Cube connected · muted".to_string(),
                Some(Screen::Deafened(..)) => "Cube connected · deafened".to_string(),
                _ => "Cube connected".to_string(),
            }
        } else if let Some(p) = c.problem {
            p
        } else {
            "Waiting for the cube…".to_string()
        };
        let _ = status.set_text(&line);
        let _ = tray.set_tooltip(Some(format!("Lumos: {line}")));
        std::thread::sleep(Duration::from_secs(2));
    });
    Ok(())
}

pub fn run() {
    let app = tauri::Builder::default()
        .plugin(tauri_plugin_single_instance::init(|app, _args, _cwd| show_window(app)))
        .plugin(tauri_plugin_autostart::init(tauri_plugin_autostart::MacosLauncher::LaunchAgent, None))
        .invoke_handler(tauri::generate_handler![state, set_settings, search_places, preview, try_on_cube, set_autostart, discord_unlink, history])
        .setup(|app| {
            let handle = app.handle().clone();
            #[allow(unused_mut)] // (changed only in release builds)
            let mut settings = load_settings(&handle);
            // the first run turns on starting with Windows (the tray menu turns it off)
            // (not development builds: they'd start a debug copy at every login)
            #[cfg(not(debug_assertions))]
            if !settings.started_before {
                let _ = handle.autolaunch().enable();
                settings.started_before = true;
                save_settings(&handle, &settings);
            }
            let data = handle.path().app_data_dir().unwrap_or_else(|_| PathBuf::from("."));
            let today: Today = std::fs::read_to_string(data.join("time.json")).ok().and_then(|s| serde_json::from_str(&s).ok()).unwrap_or_default();
            let today = if today.day == day_now() {
                today
            } else {
                archive(&data, &today); // the last day Lumos ran, kept before starting a new one
                Today { day: day_now(), seconds: 0.0, minutes: Vec::new() }
            };

            let (wake_tx, wake_rx) = channel();
            let (weather_tx, weather_rx) = channel();
            let (hello_tx, hello_rx) = channel();
            // LUMOS_PORT: another port, to try a build next to a running Lumos
            let port = std::env::var("LUMOS_PORT").ok().and_then(|p| p.parse().ok()).unwrap_or(settings.port);
            let cube = cube::Cube::start(port);
            *cube.hello.lock().unwrap() = Some(hello_tx);
            let poke = Mutex::new(wake_tx.clone());
            let discord = discord::Discord::start(settings.discord.clone(), data.join("discord-token.json"), move || {
                let _ = poke.lock().unwrap().send(());
            });
            let l = Arc::new(Lumos {
                settings: Mutex::new(settings),
                weather: Mutex::new(None),
                weather_note: Mutex::new(String::new()),
                microphone: Mutex::new(Vec::new()),
                idle: Mutex::new(0),
                present: Mutex::new(false),
                today: Mutex::new(today),
                trying: Mutex::new(None),
                shown: Mutex::new(None),
                cube,
                discord,
                wake: Mutex::new(wake_tx),
                weather_wake: Mutex::new(weather_tx),
                data,
            });
            app.manage(l.clone());
            let l2 = l.clone();
            std::thread::spawn(move || engine(l2, wake_rx, hello_rx));
            let l2 = l.clone();
            std::thread::spawn(move || weather_loop(l2, weather_rx));
            build_tray(&handle, l)?;
            // development builds open the window straight away
            #[cfg(debug_assertions)]
            show_window(&handle);
            Ok(())
        })
        .build(tauri::generate_context!())
        .expect("error while building Lumos");

    app.run(|app, event| match event {
        // closing the window doesn't quit; only Quit does
        RunEvent::ExitRequested { code: None, api, .. } => api.prevent_exit(),
        RunEvent::Exit => app.state::<Arc<Lumos>>().save_today(),
        _ => {}
    });
}
