// The cube connects to this PC by itself (to the port in its settings, 8766 unless changed) and
// draws what it is sent. The wire format, little-endian:
//   cube -> PC, once: "CLK1", u8 protocol, u16 width, u16 height, u8[6] MAC, u8 n, firmware version (n bytes)
//   then both ways: u8 type, u32 length, payload
//   PC -> cube: 1 picture (u16 x, y, w, h, then RGB565 pixels, high byte first), 3 backlight (u8),
//               5 ping, 9 stats, 11 standby look (firmware 0.6+: u8[3] colour 1, u8[3] colour 2,
//               u8 24-hour, u8 backlight, POSIX time zone)
//   cube -> PC: 0x81 picture drawn, 0x85 pong, 0x89 stats, 0xEE error (text)
// The cube takes the link for dead after 20 s of silence: a ping goes every 3 s.

use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use crate::paint::W;

const PICTURE: u8 = 1;
const BACKLIGHT: u8 = 3;
const PING: u8 = 5;
const STATS: u8 = 9;
const STANDBY: u8 = 11;

#[derive(Clone, Default, serde::Serialize)]
pub struct CubeState {
    pub connected: bool,
    pub version: String,
    pub address: String,
    pub mac: String,
    pub listening: bool,
    pub problem: Option<String>,
}

struct Link {
    stream: TcpStream,
    drawn: Receiver<()>,
    shown: Option<Vec<u8>>, // the last picture the cube confirmed
    id: u64,
}

#[derive(Clone)]
pub struct Cube {
    link: Arc<Mutex<Option<Link>>>,
    state: Arc<Mutex<CubeState>>,
    /// says "a cube connected" to whoever paints
    pub hello: Arc<Mutex<Option<Sender<()>>>>,
}

fn version_at_least(v: &str, than: &str) -> bool {
    let p = |s: &str| s.split('.').map(|x| x.parse::<u32>().unwrap_or(0)).collect::<Vec<_>>();
    let (a, b) = (p(v), p(than));
    for i in 0..3 {
        let (x, y) = (a.get(i).copied().unwrap_or(0), b.get(i).copied().unwrap_or(0));
        if x != y {
            return x > y;
        }
    }
    true
}

fn packet(kind: u8, payload: &[u8]) -> Vec<u8> {
    let mut v = Vec::with_capacity(5 + payload.len());
    v.push(kind);
    v.extend((payload.len() as u32).to_le_bytes());
    v.extend(payload);
    v
}

impl Cube {
    pub fn start(port: u16) -> Cube {
        let cube = Cube { link: Arc::new(Mutex::new(None)), state: Arc::new(Mutex::new(CubeState::default())), hello: Arc::new(Mutex::new(None)) };
        let c = cube.clone();
        std::thread::spawn(move || c.listen(port));
        let c = cube.clone();
        std::thread::spawn(move || loop {
            std::thread::sleep(Duration::from_secs(3));
            c.send(PING, b"hi");
        });
        let c = cube.clone();
        std::thread::spawn(move || loop {
            std::thread::sleep(Duration::from_secs(15));
            c.send(STATS, &[]);
        });
        cube
    }

    pub fn state(&self) -> CubeState {
        self.state.lock().unwrap().clone()
    }

    fn listen(&self, port: u16) {
        let listener = loop {
            match TcpListener::bind(("0.0.0.0", port)) {
                Ok(l) => break l,
                Err(e) => {
                    self.state.lock().unwrap().problem = Some(format!("can't listen on port {port}: {e}"));
                    std::thread::sleep(Duration::from_secs(10));
                }
            }
        };
        {
            let mut s = self.state.lock().unwrap();
            s.listening = true;
            s.problem = None;
        }
        let mut next_id = 0u64;
        for stream in listener.incoming().flatten() {
            next_id += 1;
            let c = self.clone();
            let id = next_id;
            std::thread::spawn(move || c.serve(stream, id));
        }
    }

    /// One cube's connection: its hello, then its replies until it goes.
    fn serve(&self, mut stream: TcpStream, id: u64) {
        let _ = stream.set_nodelay(true);
        let _ = stream.set_read_timeout(Some(Duration::from_secs(30)));
        let mut hello = [0u8; 16];
        if stream.read_exact(&mut hello).is_err() || &hello[..4] != b"CLK1" {
            return;
        }
        let mut v = vec![0u8; hello[15] as usize];
        if stream.read_exact(&mut v).is_err() {
            return;
        }
        let version = String::from_utf8_lossy(&v).to_string();
        let Ok(writer) = stream.try_clone() else { return };
        let (drawn_tx, drawn_rx) = channel();
        *self.link.lock().unwrap() = Some(Link { stream: writer, drawn: drawn_rx, shown: None, id });
        {
            let mut s = self.state.lock().unwrap();
            s.connected = true;
            s.version = version;
            s.address = stream.peer_addr().map(|a| a.ip().to_string()).unwrap_or_default();
            s.mac = hello[9..15].iter().map(|b| format!("{b:02x}")).collect::<Vec<_>>().join(":");
        }
        if let Some(tx) = self.hello.lock().unwrap().as_ref() {
            let _ = tx.send(());
        }
        // its replies, until it goes quiet for 30 s (pongs come every 3 s) or the link breaks
        loop {
            let mut h = [0u8; 5];
            if stream.read_exact(&mut h).is_err() {
                break;
            }
            let len = u32::from_le_bytes([h[1], h[2], h[3], h[4]]) as usize;
            if len > 4096 {
                break;
            }
            let mut p = vec![0u8; len];
            if stream.read_exact(&mut p).is_err() {
                break;
            }
            match h[0] {
                0x81 => {
                    let _ = drawn_tx.send(());
                }
                0xEE => eprintln!("cube: {}", String::from_utf8_lossy(&p)),
                _ => {}
            }
        }
        let mut link = self.link.lock().unwrap();
        if link.as_ref().is_some_and(|l| l.id == id) {
            *link = None;
            self.state.lock().unwrap().connected = false;
        }
    }

    fn send(&self, kind: u8, payload: &[u8]) -> bool {
        let mut link = self.link.lock().unwrap();
        let Some(l) = link.as_mut() else { return false };
        l.stream.write_all(&packet(kind, payload)).is_ok()
    }

    pub fn version(&self) -> Option<String> {
        let s = self.state.lock().unwrap();
        s.connected.then(|| s.version.clone())
    }

    pub fn backlight(&self, percent: u8) {
        self.send(BACKLIGHT, &[(percent.min(100) as f32 * 2.55).round() as u8]);
    }

    /// How the cube's own screen looks when this PC is off (firmware 0.6 and later).
    pub fn standby(&self, c1: [u8; 3], c2: [u8; 3], h24: bool, percent: u8, tz: &str) {
        if !self.version().is_some_and(|v| version_at_least(&v, "0.6.0")) {
            return;
        }
        let mut p = Vec::new();
        p.extend(c1);
        p.extend(c2);
        p.push(h24 as u8);
        p.push((percent.min(100) as f32 * 2.55).round() as u8);
        p.extend(tz.bytes().take(39));
        self.send(STANDBY, &p);
    }

    /// Sends a picture: the smallest rectangle holding everything that changed since the cube's
    /// last confirmed picture (all of it after a connect), and waits for the cube to draw it.
    pub fn show(&self, frame: &[u8]) -> Result<(), String> {
        let mut link = self.link.lock().unwrap();
        let Some(l) = link.as_mut() else { return Err("no cube".into()) };
        let (mut x0, mut y0, mut x1, mut y1) = (W, W, 0usize, 0usize);
        let mut any = false;
        match &l.shown {
            None => {
                (x0, y0, x1, y1, any) = (0, 0, W - 1, W - 1, true);
            }
            Some(old) => {
                for y in 0..W {
                    let row = y * W * 2..(y + 1) * W * 2;
                    if frame[row.clone()] == old[row.clone()] {
                        continue;
                    }
                    any = true;
                    y0 = y0.min(y);
                    y1 = y;
                    let same = |x: usize| frame[(y * W + x) * 2..(y * W + x) * 2 + 2] == old[(y * W + x) * 2..(y * W + x) * 2 + 2];
                    let mut lft = 0;
                    while same(lft) {
                        lft += 1;
                    }
                    let mut rgt = W - 1;
                    while same(rgt) {
                        rgt -= 1;
                    }
                    x0 = x0.min(lft);
                    x1 = x1.max(rgt);
                }
            }
        }
        if !any {
            return Ok(());
        }
        let (w, h) = (x1 - x0 + 1, y1 - y0 + 1);
        let mut body = Vec::with_capacity(8 + w * h * 2);
        for v in [x0, y0, w, h] {
            body.extend((v as u16).to_le_bytes());
        }
        for y in y0..=y1 {
            body.extend(&frame[(y * W + x0) * 2..(y * W + x1 + 1) * 2]);
        }
        while l.drawn.try_recv().is_ok() {}
        l.stream.write_all(&packet(PICTURE, &body)).map_err(|e| e.to_string())?;
        match l.drawn.recv_timeout(Duration::from_secs(8)) {
            Ok(()) => {
                l.shown = Some(frame.to_vec());
                Ok(())
            }
            Err(RecvTimeoutError::Timeout) | Err(RecvTimeoutError::Disconnected) => {
                l.shown = None; // not sure what it shows: all of it next time
                Err("the cube did not confirm the picture".into())
            }
        }
    }
}

/// This PC's addresses on the local network, for typing into the cube's settings page.
pub fn local_addresses() -> Vec<String> {
    // the address a packet to the internet would leave from, plus the others the OS lists
    let mut out = Vec::new();
    if let Ok(s) = std::net::UdpSocket::bind("0.0.0.0:0") {
        if s.connect("1.1.1.1:80").is_ok() {
            if let Ok(a) = s.local_addr() {
                out.push(a.ip().to_string());
            }
        }
    }
    #[cfg(windows)]
    for a in win_addresses() {
        if !out.contains(&a) {
            out.push(a);
        }
    }
    out
}

#[cfg(windows)]
fn win_addresses() -> Vec<String> {
    use windows::Win32::NetworkManagement::IpHelper::{GetAdaptersAddresses, GAA_FLAG_SKIP_ANYCAST, GAA_FLAG_SKIP_DNS_SERVER, GAA_FLAG_SKIP_MULTICAST, IP_ADAPTER_ADDRESSES_LH};
    use windows::Win32::NetworkManagement::Ndis::IfOperStatusUp;
    use windows::Win32::Networking::WinSock::{AF_INET, SOCKADDR_IN};
    let mut out = Vec::new();
    unsafe {
        let mut size = 16 * 1024u32;
        let mut buf = vec![0u8; size as usize];
        let flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        if GetAdaptersAddresses(AF_INET.0 as u32, flags, None, Some(buf.as_mut_ptr() as *mut IP_ADAPTER_ADDRESSES_LH), &mut size) != 0 {
            buf = vec![0u8; size as usize];
            if GetAdaptersAddresses(AF_INET.0 as u32, flags, None, Some(buf.as_mut_ptr() as *mut IP_ADAPTER_ADDRESSES_LH), &mut size) != 0 {
                return out;
            }
        }
        let mut a = buf.as_ptr() as *const IP_ADAPTER_ADDRESSES_LH;
        while !a.is_null() {
            if (*a).OperStatus == IfOperStatusUp {
                let mut u = (*a).FirstUnicastAddress;
                while !u.is_null() {
                    let sa = (*u).Address.lpSockaddr;
                    if !sa.is_null() && (*sa).sa_family == AF_INET {
                        let sin = &*(sa as *const SOCKADDR_IN);
                        let ip = std::net::Ipv4Addr::from(u32::from_be(sin.sin_addr.S_un.S_addr));
                        if !ip.is_loopback() && !ip.is_link_local() {
                            out.push(ip.to_string());
                        }
                    }
                    u = (*u).Next;
                }
            }
            a = (*a).Next;
        }
    }
    out
}
