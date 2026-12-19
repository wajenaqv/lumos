// Paints the cube's screens (240x240). The cube takes finished pictures, so every screen is drawn
// here: a glowing square frame (the same glow the cube's own standby screen draws), lettering in
// JetBrains Mono, and the red On Air panel.

use fontdue::{Font, FontSettings};
use std::sync::OnceLock;

pub const W: usize = 240;
pub type Rgb = [u8; 3];

pub const GREY: Rgb = [150, 156, 170];
pub const DIM: Rgb = [96, 100, 112];
pub const WHITE: Rgb = [245, 246, 250];
const LINE: Rgb = [52, 56, 68];

/// A picture being painted, in linear 0..255 floats so layers mix without rounding.
pub struct Canvas {
    px: Vec<[f32; 3]>,
}

#[derive(Clone, Copy)]
pub enum Weight {
    Medium,
    SemiBold,
    Bold,
    ExtraBold,
}

fn font(w: Weight) -> &'static Font {
    static FONTS: OnceLock<[Font; 4]> = OnceLock::new();
    let all = FONTS.get_or_init(|| {
        let load = |b: &[u8]| Font::from_bytes(b, FontSettings::default()).expect("a bundled font");
        [
            load(include_bytes!("../fonts/JetBrainsMono-Medium.ttf")),
            load(include_bytes!("../fonts/JetBrainsMono-SemiBold.ttf")),
            load(include_bytes!("../fonts/JetBrainsMono-Bold.ttf")),
            load(include_bytes!("../fonts/JetBrainsMono-ExtraBold.ttf")),
        ]
    });
    &all[w as usize]
}

/// Where a piece of text is anchored, as in drawing programs: left / middle / right, and
/// middle (between the font's ascender and descender) or baseline.
#[derive(Clone, Copy, PartialEq)]
pub enum Anchor {
    LeftMiddle,
    Middle,
    RightMiddle,
    LeftBaseline,
}

impl Canvas {
    pub fn new() -> Self {
        Canvas { px: vec![[0.0; 3]; W * W] }
    }

    fn blend(&mut self, x: i32, y: i32, c: Rgb, a: f32) {
        if x < 0 || y < 0 || x >= W as i32 || y >= W as i32 || a <= 0.0 {
            return;
        }
        let p = &mut self.px[y as usize * W + x as usize];
        for i in 0..3 {
            p[i] += (c[i] as f32 - p[i]) * a.min(1.0);
        }
    }

    pub fn hline(&mut self, x0: i32, x1: i32, y: i32, c: Rgb) {
        for x in x0..=x1 {
            self.blend(x, y, c, 1.0);
        }
    }

    pub fn text_width(s: &str, size: f32, w: Weight) -> f32 {
        let f = font(w);
        s.chars().map(|ch| f.metrics(ch, size).advance_width).sum()
    }

    /// Draws text; returns its width.
    pub fn text(&mut self, x: f32, y: f32, s: &str, size: f32, w: Weight, c: Rgb, anchor: Anchor) -> f32 {
        let f = font(w);
        let width = Self::text_width(s, size, w);
        let lm = f.horizontal_line_metrics(size).expect("horizontal metrics");
        let baseline = match anchor {
            Anchor::LeftBaseline => y,
            _ => y + (lm.ascent + lm.descent) / 2.0,
        };
        let mut pen = match anchor {
            Anchor::LeftMiddle | Anchor::LeftBaseline => x,
            Anchor::Middle => x - width / 2.0,
            Anchor::RightMiddle => x - width,
        };
        for ch in s.chars() {
            let (m, bitmap) = f.rasterize(ch, size);
            // fontdue lays each glyph on whole pixels: round the pen, keep the fraction for the next
            let gx = (pen + m.xmin as f32).round() as i32;
            let gy = (baseline - m.height as f32 - m.ymin as f32).round() as i32;
            for row in 0..m.height {
                for col in 0..m.width {
                    let a = bitmap[row * m.width + col] as f32 / 255.0;
                    self.blend(gx + col as i32, gy + row as i32, c, a);
                }
            }
            pen += m.advance_width;
        }
        width
    }

    /// The text cut short with "…" until it fits in `max` pixels.
    pub fn clip(s: &str, size: f32, w: Weight, max: f32) -> String {
        let mut t: String = s.to_string();
        while Self::text_width(&t, size, w) > max && t.chars().count() > 4 {
            let mut v: Vec<char> = t.trim_end_matches('…').chars().collect();
            v.pop();
            t = v.into_iter().collect::<String>().trim_end().to_string() + "…";
        }
        t
    }

    /// RGB565, high byte first (what the cube takes), with a fine ordered dither so glows have no bands.
    pub fn to_565(&self) -> Vec<u8> {
        const BAYER: [u32; 16] = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5];
        let mut out = Vec::with_capacity(W * W * 2);
        for y in 0..W {
            for x in 0..W {
                let p = self.px[y * W + x];
                let t = BAYER[(y & 3) * 4 + (x & 3)];
                let ch = |v: f32, add: u32| ((v.round().clamp(0.0, 255.0) as u32 + add).min(255)) as u16;
                let r = ch(p[0], t >> 1) >> 3;
                let g = ch(p[1], t >> 2) >> 2;
                let b = ch(p[2], t >> 1) >> 3;
                let v = (r << 11) | (g << 5) | b;
                out.push((v >> 8) as u8);
                out.push(v as u8);
            }
        }
        out
    }

    /// RGBA for the settings window's preview.
    pub fn to_rgba(&self) -> Vec<u8> {
        let mut out = Vec::with_capacity(W * W * 4);
        for p in &self.px {
            out.extend(p.iter().map(|v| v.round().clamp(0.0, 255.0) as u8));
            out.push(255);
        }
        out
    }
}

// ---------- the light ----------

/// erf, to within 1.5e-7 (Abramowitz and Stegun 7.1.26)
fn erf(x: f32) -> f32 {
    let s = x.signum();
    let x = x.abs() as f64;
    let t = 1.0 / (1.0 + 0.3275911 * x);
    let y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t * (-x * x).exp();
    s * y as f32
}

/// How lit a pixel is at distance `d` from the frame's line (a line `half` pixels either side of
/// its middle): the line itself, three soft halos (the brightest wins: summed they go white on the
/// cube's screen), a touch of white in the line, and the faint tail cut to true black (the cube's
/// screen shows its darkest shades as visible bands). The same as the cube's standby screen.
fn glow(d: f32, half: f32) -> (f32, f32) {
    let line = (half + 0.5 - d).clamp(0.0, 1.0);
    let halo = |r: f32| 0.5 * (erf((d + half) / (r * std::f32::consts::SQRT_2)) - erf((d - half) / (r * std::f32::consts::SQRT_2)));
    let v = line.max((0.55 * 1.6 * halo(2.0)).min(1.0)).max((0.4 * 1.6 * halo(6.0)).min(1.0)).max((0.25 * 1.6 * halo(12.0)).min(1.0));
    let lit = ((v * 255.0 - 26.0) * 255.0 / 229.0).max(0.0);
    (lit, 0.18 * line * 255.0)
}

/// 0..1 round the screen's centre, so a colour goes c1 -> c2 -> c1, a little turned.
fn around(x: f32, y: f32) -> f32 {
    let t = (y - 119.5).atan2(x - 119.5) / std::f32::consts::TAU + 0.12;
    0.5 - 0.5 * (std::f32::consts::TAU * t).cos()
}

fn mix(a: Rgb, b: Rgb, k: f32) -> [f32; 3] {
    [0, 1, 2].map(|i| a[i] as f32 + (b[i] as f32 - a[i] as f32) * k)
}

/// The glowing square frame, 7 pixels in from the screen's edge.
pub fn frame(c: &mut Canvas, c1: Rgb, c2: Rgb, width: f32) {
    for y in 0..W {
        for x in 0..W {
            let (cx, cy) = (x as f32 + 0.5 - 120.0, y as f32 + 0.5 - 120.0);
            let d = (cx.abs().max(cy.abs()) - 113.0).abs();
            if d > 48.0 {
                continue;
            }
            let (lit, core) = glow(d, width / 2.0);
            if lit <= 0.0 && core <= 0.0 {
                continue;
            }
            let col = mix(c1, c2, around(x as f32 + 0.5, y as f32 + 0.5));
            let p = &mut c.px[y * W + x];
            for i in 0..3 {
                p[i] = (p[i] + col[i] * lit / 255.0 + core).min(255.0);
            }
        }
    }
}

/// The whole screen lit, c1 to c2 round its centre.
pub fn fill(c: &mut Canvas, c1: Rgb, c2: Rgb) {
    for y in 0..W {
        for x in 0..W {
            c.px[y * W + x] = mix(c1, c2, around(x as f32 + 0.5, y as f32 + 0.5));
        }
    }
}

// ---------- the screens ----------

pub struct Weather<'a> {
    pub temp: Option<i32>,
    pub condition: &'a str,
    pub feels: Option<i32>,
}

/// At rest: time at the PC today, and the weather.
pub fn rest(c1: Rgb, c2: Rgb, minutes: u32, w: &Weather) -> Canvas {
    let mut c = Canvas::new();
    frame(&mut c, c1, c2, 3.2);
    c.text(34.0, 45.0, "AT PC", 17.0, Weight::SemiBold, GREY, Anchor::LeftMiddle);
    c.text(206.0, 45.0, "today", 17.0, Weight::Medium, DIM, Anchor::RightMiddle);
    duration(&mut c, 120.0, 128.0, minutes);
    c.hline(34, 206, 152, LINE);
    match w.temp {
        None => {
            c.text(34.0, 184.0, "--°", 34.0, Weight::Medium, DIM, Anchor::LeftMiddle);
            if !w.condition.is_empty() {
                c.text(206.0, 184.0, &Canvas::clip(w.condition, 15.0, Weight::Medium, 110.0), 15.0, Weight::Medium, DIM, Anchor::RightMiddle);
            }
        }
        Some(t) => {
            let temp = format!("{t}°");
            let used = c.text(34.0, 184.0, &temp, 34.0, Weight::Medium, WHITE, Anchor::LeftMiddle);
            let room = 172.0 - used - 10.0;
            let mut size = 19.0;
            while size > 12.0 && Canvas::text_width(w.condition, size, Weight::Medium) > room {
                size -= 1.0;
            }
            match w.feels {
                None => {
                    c.text(206.0, 184.0, w.condition, size, Weight::Medium, GREY, Anchor::RightMiddle);
                }
                Some(f) => {
                    c.text(206.0, 173.0, w.condition, size, Weight::Medium, GREY, Anchor::RightMiddle);
                    c.text(206.0, 196.0, &format!("feels {f}°"), 15.0, Weight::Medium, DIM, Anchor::RightMiddle);
                }
            }
        }
    }
    c
}

/// "6h 40m": big digits, small grey units on the same baseline, the group centred on cx.
fn duration(c: &mut Canvas, cx: f32, base: f32, minutes: u32) {
    let (h, m) = (minutes / 60, minutes % 60);
    let mut parts: Vec<(String, bool)> = Vec::new();
    if h > 0 {
        parts.push((h.to_string(), true));
        parts.push(("h".into(), false));
        parts.push((format!("{m:02}"), true));
    } else {
        parts.push((m.to_string(), true));
    }
    parts.push(("m".into(), false));
    let digits: usize = parts.iter().filter(|p| p.1).map(|p| p.0.len()).sum();
    let (big, small) = if digits <= 3 { (66.0, 30.0) } else { (54.0, 26.0) };
    let (gap, wide) = (5.0, 8.0);
    let width = |t: &str, b: bool| Canvas::text_width(t, if b { big } else { small }, if b { Weight::SemiBold } else { Weight::Medium });
    let total: f32 = parts.iter().map(|(t, b)| width(t, *b)).sum::<f32>() + gap * (parts.len() - 1) as f32 + if h > 0 { wide } else { 0.0 };
    let mut x = cx - total / 2.0;
    for (i, (t, b)) in parts.iter().enumerate() {
        let w = if *b {
            c.text(x, base, t, big, Weight::SemiBold, WHITE, Anchor::LeftBaseline)
        } else {
            c.text(x, base, t, small, Weight::Medium, GREY, Anchor::LeftBaseline)
        };
        x += w + gap + if h > 0 && i == 1 { wide } else { 0.0 };
    }
}

/// On air: the whole screen red, dark letters.
pub fn on_air(line1: &str, line2: &str) -> Canvas {
    let mut c = Canvas::new();
    fill(&mut c, [255, 40, 30], [255, 95, 55]);
    let ink = [30, 4, 4];
    c.text(120.0, 86.0, "ON", 74.0, Weight::ExtraBold, ink, Anchor::Middle);
    c.text(120.0, 152.0, "AIR", 74.0, Weight::ExtraBold, ink, Anchor::Middle);
    if !line2.is_empty() {
        c.text(120.0, 199.0, &Canvas::clip(line1, 14.0, Weight::SemiBold, 200.0), 14.0, Weight::SemiBold, [90, 12, 10], Anchor::Middle);
        c.text(120.0, 218.0, &Canvas::clip(line2, 13.0, Weight::SemiBold, 200.0), 13.0, Weight::SemiBold, [120, 20, 14], Anchor::Middle);
    } else if !line1.is_empty() {
        c.text(120.0, 206.0, &Canvas::clip(line1, 13.0, Weight::SemiBold, 190.0), 13.0, Weight::SemiBold, [90, 12, 10], Anchor::Middle);
    }
    c
}

#[derive(Clone, Copy)]
pub enum Quiet {
    Muted,
    Deafened,
}

/// In a Discord voice channel but not heard: a quiet panel, the frame in the state's colour.
pub fn quiet(kind: Quiet, line1: &str, line2: &str) -> Canvas {
    let (word, size, c1, c2): (&str, f32, Rgb, Rgb) = match kind {
        Quiet::Muted => ("MUTED", 56.0, [255, 176, 60], [255, 226, 150]),
        Quiet::Deafened => ("DEAFENED", 36.0, [150, 120, 255], [120, 170, 255]),
    };
    let mut c = Canvas::new();
    frame(&mut c, c1, c2, 3.0);
    c.text(34.0, 45.0, "DISCORD", 17.0, Weight::SemiBold, GREY, Anchor::LeftMiddle);
    let light = c1.map(|v| (v as f32 + (255.0 - v as f32) * 0.25).round() as u8);
    c.text(120.0, 118.0, word, size, Weight::Bold, light, Anchor::Middle);
    if !line1.is_empty() {
        let y = if line2.is_empty() { 186.0 } else { 176.0 };
        c.text(120.0, y, &Canvas::clip(line1, 16.0, Weight::Medium, 172.0), 16.0, Weight::Medium, GREY, Anchor::Middle);
    }
    if !line2.is_empty() {
        c.text(120.0, 199.0, &Canvas::clip(line2, 14.0, Weight::Medium, 172.0), 14.0, Weight::Medium, DIM, Anchor::Middle);
    }
    c
}

/// Someone wrote to you on Discord: their name, for a few seconds.
pub fn message(who: &str, place: &str) -> Canvas {
    let mut c = Canvas::new();
    frame(&mut c, [88, 101, 242], [150, 170, 255], 3.0);
    c.text(34.0, 45.0, "DISCORD", 17.0, Weight::SemiBold, GREY, Anchor::LeftMiddle);
    c.text(34.0, 96.0, "message from", 15.0, Weight::Medium, DIM, Anchor::LeftMiddle);
    // up to two lines, broken between words
    let mut lines: Vec<String> = vec![String::new()];
    for word in if who.trim().is_empty() { "someone" } else { who }.split_whitespace() {
        let last = lines.last_mut().unwrap();
        let t = if last.is_empty() { word.to_string() } else { format!("{last} {word}") };
        if last.is_empty() || Canvas::text_width(&t, 26.0, Weight::SemiBold) <= 172.0 {
            *last = t;
        } else {
            lines.push(word.to_string());
        }
    }
    for (i, l) in lines.iter().take(2).enumerate() {
        c.text(34.0, 132.0 + i as f32 * 32.0, &Canvas::clip(l, 26.0, Weight::SemiBold, 172.0), 26.0, Weight::SemiBold, WHITE, Anchor::LeftMiddle);
    }
    if !place.is_empty() {
        c.text(34.0, 204.0, &Canvas::clip(place, 14.0, Weight::Medium, 172.0), 14.0, Weight::Medium, GREY, Anchor::LeftMiddle);
    }
    c
}

/// What the cube shows by itself when this PC is off (it draws it, this is only for the preview).
pub fn standby(c1: Rgb, c2: Rgb, h24: bool) -> Canvas {
    let mut c = Canvas::new();
    frame(&mut c, c1, c2, 3.2);
    let (h, m) = (21, 45);
    let t = if h24 { format!("{h:02}:{m:02}") } else { format!("{}:{m:02}", if h % 12 == 0 { 12 } else { h % 12 }) };
    c.text(120.0, 104.0, &t, 64.0, Weight::SemiBold, WHITE, Anchor::Middle);
    c.text(120.0, 154.0, "Fri 19 Dec", 19.0, Weight::Medium, GREY, Anchor::Middle);
    c
}
