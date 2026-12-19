// Discord's own word on your voice: in a voice channel or not, muted, deafened, how many people
// are in it; and a nudge when someone writes to you. It talks to the Discord app on this PC
// through its local pipe, as an application you register yourself on Discord's developer site
// (a client id and secret in Lumos' settings). The first time, Discord asks you to Authorize.
// Nothing goes anywhere but to the Discord app, and to Discord once to turn its "yes" into a token.

use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::io::{Read, Write};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::Duration;

const SCOPES: [&str; 3] = ["rpc", "rpc.voice.read", "rpc.notifications.read"];
const REDIRECT: &str = "http://127.0.0.1";

#[derive(Clone, Default, Serialize, PartialEq)]
pub struct Voice {
    pub linked: bool,
    pub in_voice: bool,
    pub mute: bool,
    pub deaf: bool,
    pub channel: String,
    pub people: usize,
    /// when you joined the channel (seconds since 1970), 0 when not in one
    pub since: u64,
    /// what is going on with the link, for the settings window
    pub note: String,
}

#[derive(Clone, Default, Serialize, Deserialize, PartialEq)]
pub struct Keys {
    pub client_id: String,
    pub client_secret: String,
}

impl Keys {
    pub fn usable(&self) -> bool {
        self.client_id.len() >= 17 && self.client_id.chars().all(|c| c.is_ascii_digit()) && self.client_secret.len() >= 16
    }
}

#[derive(Serialize, Deserialize)]
struct Token {
    access: String,
    refresh: String,
    until: u64,
}

#[derive(Clone)]
pub struct Discord {
    pub voice: Arc<Mutex<Voice>>,
    keys: Arc<Mutex<Keys>>,
    /// someone wrote: (title Discord gives the notification, when)
    pub message: Arc<Mutex<Option<(String, u64)>>>,
    token_file: PathBuf,
}

impl Discord {
    pub fn start(keys: Keys, token_file: PathBuf, changed: impl Fn() + Send + 'static) -> Discord {
        let d = Discord { voice: Arc::default(), keys: Arc::new(Mutex::new(keys)), message: Arc::default(), token_file };
        let d2 = d.clone();
        std::thread::spawn(move || d2.run(changed));
        d
    }

    pub fn set_keys(&self, k: Keys) {
        let mut keys = self.keys.lock().unwrap();
        if !k.usable() {
            let _ = std::fs::remove_file(&self.token_file);
        }
        if *keys != k {
            *keys = k;
            let _ = std::fs::remove_file(&self.token_file); // a token belongs to the application that asked for it
        }
    }

    fn note(&self, s: &str, changed: &dyn Fn()) {
        let mut v = self.voice.lock().unwrap();
        if v.note != s {
            v.note = s.to_string();
            drop(v);
            changed();
        }
    }

    fn run(&self, changed: impl Fn()) {
        loop {
            let keys = self.keys.lock().unwrap().clone();
            if !keys.usable() {
                self.note("not set up", &changed);
                std::thread::sleep(Duration::from_secs(5));
                continue;
            }
            let mut any = false;
            for n in 0..10 {
                if let Ok(pipe) = std::fs::OpenOptions::new().read(true).write(true).open(format!(r"\\?\pipe\discord-ipc-{n}")) {
                    any = true;
                    let r = self.session(pipe, &keys, &changed);
                    if let Err(e) = r {
                        self.note(&e, &changed);
                    }
                    break;
                }
            }
            if !any {
                self.note("the Discord app isn't running", &changed);
            }
            {
                let mut v = self.voice.lock().unwrap();
                let note = v.note.clone();
                *v = Voice { note, ..Voice::default() };
            }
            changed();
            std::thread::sleep(Duration::from_secs(if any { 5 } else { 15 }));
        }
    }

    fn token(&self, keys: &Keys, form: &[(&str, &str)]) -> Result<Token, String> {
        let mut all: Vec<(&str, &str)> = vec![("client_id", &keys.client_id), ("client_secret", &keys.client_secret)];
        all.extend_from_slice(form);
        let r = ureq::post("https://discord.com/api/oauth2/token").timeout(Duration::from_secs(15)).send_form(&all);
        let j: Value = match r {
            Ok(r) => r.into_json().map_err(|e| e.to_string())?,
            Err(ureq::Error::Status(_, r)) => {
                let j: Value = r.into_json().unwrap_or_default();
                return Err(format!("Discord refused the key: {}", j["error_description"].as_str().or(j["error"].as_str()).unwrap_or("?")));
            }
            Err(e) => return Err(e.to_string()),
        };
        let t = Token {
            access: j["access_token"].as_str().ok_or("no token in Discord's answer")?.to_string(),
            refresh: j["refresh_token"].as_str().unwrap_or("").to_string(),
            until: crate::now_s() + j["expires_in"].as_u64().unwrap_or(3600).saturating_sub(3600),
        };
        if let Some(dir) = self.token_file.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        let _ = std::fs::write(&self.token_file, serde_json::to_string(&t).unwrap());
        Ok(t)
    }

    /// One conversation with the Discord app, until it closes.
    fn session(&self, mut pipe: std::fs::File, keys: &Keys, changed: &dyn Fn()) -> Result<(), String> {
        fn frame(pipe: &mut std::fs::File, op: u32, v: &Value) -> Result<(), String> {
            let b = v.to_string();
            let mut out = Vec::with_capacity(8 + b.len());
            out.extend(op.to_le_bytes());
            out.extend((b.len() as u32).to_le_bytes());
            out.extend(b.as_bytes());
            pipe.write_all(&out).map_err(|e| e.to_string())
        }
        let mut nonce = 0u64;
        let mut call = |pipe: &mut std::fs::File, cmd: &str, args: Value, evt: Option<&str>| -> Result<(), String> {
            nonce += 1;
            let mut m = json!({ "cmd": cmd, "args": args, "nonce": nonce.to_string() });
            if let Some(e) = evt {
                m["evt"] = json!(e);
            }
            frame(pipe, 1, &m)
        };
        frame(&mut pipe, 0, &json!({ "v": 1, "client_id": keys.client_id }))?;
        let mut channel_id = String::new();
        loop {
            let mut h = [0u8; 8];
            pipe.read_exact(&mut h).map_err(|_| "the Discord app closed the link".to_string())?;
            let op = u32::from_le_bytes([h[0], h[1], h[2], h[3]]);
            let len = u32::from_le_bytes([h[4], h[5], h[6], h[7]]) as usize;
            if len > 4 << 20 {
                return Err("a message from Discord too big to read".into());
            }
            let mut b = vec![0u8; len];
            pipe.read_exact(&mut b).map_err(|_| "the Discord app closed the link".to_string())?;
            let m: Value = serde_json::from_slice(&b).unwrap_or_default();
            match op {
                2 => return Err(format!("Discord closed the link: {}", m["message"].as_str().unwrap_or(""))),
                3 => {
                    frame(&mut pipe, 4, &m)?;
                    continue;
                }
                1 => {}
                _ => continue,
            }
            let cmd = m["cmd"].as_str().unwrap_or("");
            let evt = m["evt"].as_str().unwrap_or("");
            let data = &m["data"];
            if evt == "ERROR" {
                let msg = data["message"].as_str().unwrap_or("error").to_string();
                match cmd {
                    "AUTHENTICATE" => {
                        // the token is no good: ask again
                        let _ = std::fs::remove_file(&self.token_file);
                        self.note("waiting for you to click Authorize in Discord", changed);
                        call(&mut pipe, "AUTHORIZE", json!({ "client_id": keys.client_id, "scopes": SCOPES }), None)?;
                    }
                    "AUTHORIZE" => return Err(format!("Discord: {msg}")),
                    "SUBSCRIBE" if msg.to_lowercase().contains("notification") => {}
                    _ => eprintln!("discord {cmd}: {msg}"),
                }
                continue;
            }
            match (cmd, evt) {
                ("DISPATCH", "READY") => {
                    let saved: Option<Token> = std::fs::read_to_string(&self.token_file).ok().and_then(|s| serde_json::from_str(&s).ok());
                    let saved = match saved {
                        Some(t) if crate::now_s() > t.until => self.token(keys, &[("grant_type", "refresh_token"), ("refresh_token", &t.refresh)]).ok(),
                        t => t,
                    };
                    match saved {
                        Some(t) => call(&mut pipe, "AUTHENTICATE", json!({ "access_token": t.access }), None)?,
                        None => {
                            self.note("waiting for you to click Authorize in Discord", changed);
                            call(&mut pipe, "AUTHORIZE", json!({ "client_id": keys.client_id, "scopes": SCOPES }), None)?;
                        }
                    }
                }
                ("AUTHORIZE", _) => {
                    let code = data["code"].as_str().ok_or("no code from Discord")?.to_string();
                    let t = self.token(keys, &[("grant_type", "authorization_code"), ("code", &code), ("redirect_uri", REDIRECT)])?;
                    call(&mut pipe, "AUTHENTICATE", json!({ "access_token": t.access }), None)?;
                }
                ("AUTHENTICATE", _) => {
                    call(&mut pipe, "GET_VOICE_SETTINGS", json!({}), None)?;
                    call(&mut pipe, "GET_SELECTED_VOICE_CHANNEL", json!({}), None)?;
                    call(&mut pipe, "SUBSCRIBE", json!({}), Some("VOICE_SETTINGS_UPDATE"))?;
                    call(&mut pipe, "SUBSCRIBE", json!({}), Some("VOICE_CHANNEL_SELECT"))?;
                    call(&mut pipe, "SUBSCRIBE", json!({}), Some("NOTIFICATION_CREATE"))?;
                    {
                        let mut v = self.voice.lock().unwrap();
                        v.linked = true;
                        v.note = "linked".into();
                    }
                    changed();
                }
                ("GET_VOICE_SETTINGS", _) | ("DISPATCH", "VOICE_SETTINGS_UPDATE") => {
                    let mut v = self.voice.lock().unwrap();
                    let (mute, deaf) = (data["mute"].as_bool().unwrap_or(v.mute), data["deaf"].as_bool().unwrap_or(v.deaf));
                    if (mute, deaf) != (v.mute, v.deaf) {
                        v.mute = mute;
                        v.deaf = deaf;
                        drop(v);
                        changed();
                    }
                }
                ("DISPATCH", "VOICE_CHANNEL_SELECT") | ("DISPATCH", "VOICE_STATE_CREATE") | ("DISPATCH", "VOICE_STATE_DELETE") => {
                    call(&mut pipe, "GET_SELECTED_VOICE_CHANNEL", json!({}), None)?;
                }
                ("GET_SELECTED_VOICE_CHANNEL", _) => {
                    let id = data["id"].as_str().unwrap_or("").to_string();
                    if id != channel_id {
                        // people coming and going in the channel
                        if !channel_id.is_empty() {
                            call(&mut pipe, "UNSUBSCRIBE", json!({ "channel_id": channel_id }), Some("VOICE_STATE_CREATE"))?;
                            call(&mut pipe, "UNSUBSCRIBE", json!({ "channel_id": channel_id }), Some("VOICE_STATE_DELETE"))?;
                        }
                        if !id.is_empty() {
                            call(&mut pipe, "SUBSCRIBE", json!({ "channel_id": id }), Some("VOICE_STATE_CREATE"))?;
                            call(&mut pipe, "SUBSCRIBE", json!({ "channel_id": id }), Some("VOICE_STATE_DELETE"))?;
                        }
                    }
                    let mut v = self.voice.lock().unwrap();
                    let before = v.clone();
                    v.in_voice = !id.is_empty();
                    v.channel = data["name"].as_str().unwrap_or("").to_string();
                    v.people = data["voice_states"].as_array().map(|a| a.len()).unwrap_or(0);
                    if id.is_empty() {
                        v.since = 0;
                    } else if id != channel_id || v.since == 0 {
                        v.since = crate::now_s();
                    }
                    channel_id = id;
                    let now = v.clone();
                    drop(v);
                    if now != before {
                        changed();
                    }
                }
                ("DISPATCH", "NOTIFICATION_CREATE") => {
                    let title = data["title"].as_str().or(data["message"]["author"]["username"].as_str()).unwrap_or("").to_string();
                    *self.message.lock().unwrap() = Some((title, crate::now_s()));
                    changed();
                }
                _ => {}
            }
        }
    }
}
