// The weather where you are, from Open-Meteo (free, no key, no account). Only the place you chose
// (its map position) is sent, every 10 minutes.

use serde::{Deserialize, Serialize};
use std::time::Duration;

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq)]
pub struct Place {
    pub name: String,
    pub latitude: f64,
    pub longitude: f64,
}

#[derive(Clone, Debug, Serialize)]
pub struct Now {
    pub temp_c: f64,
    pub feels_c: f64,
    pub code: i64,
    pub is_day: bool,
    /// the place's offset from UTC now, in seconds (for the cube's own clock)
    pub utc_offset: i64,
    pub at: u64,
}

fn agent() -> ureq::Agent {
    ureq::AgentBuilder::new().timeout(Duration::from_secs(15)).user_agent("lumos").build()
}

pub fn fetch(p: &Place) -> Result<Now, String> {
    let url = format!(
        "https://api.open-meteo.com/v1/forecast?latitude={:.4}&longitude={:.4}&current=temperature_2m,apparent_temperature,weather_code,is_day&timezone=auto",
        p.latitude, p.longitude
    );
    let j: serde_json::Value = agent().get(&url).call().map_err(|e| e.to_string())?.into_json().map_err(|e| e.to_string())?;
    let c = &j["current"];
    let temp_c = c["temperature_2m"].as_f64().ok_or("no temperature in the answer")?;
    Ok(Now {
        temp_c,
        feels_c: c["apparent_temperature"].as_f64().unwrap_or(temp_c),
        code: c["weather_code"].as_i64().unwrap_or(0),
        is_day: c["is_day"].as_i64().unwrap_or(1) == 1,
        utc_offset: j["utc_offset_seconds"].as_i64().unwrap_or(0),
        at: crate::now_s(),
    })
}

/// Places matching a name, for the settings window.
pub fn search(name: &str) -> Result<Vec<Place>, String> {
    let url = format!("https://geocoding-api.open-meteo.com/v1/search?count=8&language=en&format=json&name={}", encode(name));
    let j: serde_json::Value = agent().get(&url).call().map_err(|e| e.to_string())?.into_json().map_err(|e| e.to_string())?;
    let mut out = Vec::new();
    for r in j["results"].as_array().cloned().unwrap_or_default() {
        let (Some(lat), Some(lon)) = (r["latitude"].as_f64(), r["longitude"].as_f64()) else { continue };
        let parts: Vec<&str> = [r["name"].as_str(), r["admin1"].as_str(), r["country"].as_str()].into_iter().flatten().collect();
        let mut name: Vec<&str> = Vec::new();
        for p in parts {
            if !name.contains(&p) {
                name.push(p);
            }
        }
        let name = name.join(", ");
        if out.iter().any(|p: &Place| p.name == name) {
            continue; // the same place listed twice
        }
        out.push(Place { name, latitude: lat, longitude: lon });
    }
    Ok(out)
}

fn encode(s: &str) -> String {
    s.bytes()
        .map(|b| match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => (b as char).to_string(),
            _ => format!("%{b:02X}"),
        })
        .collect()
}

/// What the sky is doing, in a word or two.
pub fn caption(code: i64, is_day: bool) -> &'static str {
    match code {
        0 => if is_day { "Sunny" } else { "Clear" },
        1 | 2 => if is_day { "Mostly sunny" } else { "Mostly clear" },
        3 => "Cloudy",
        4..=48 => "Fog",
        49..=57 => "Drizzle",
        58..=67 => "Rain",
        68..=77 => "Snow",
        78..=82 => "Showers",
        _ => "Storm",
    }
}

/// A fixed-offset POSIX time zone for the cube's own clock, e.g. "<+04>-4" (POSIX counts the other way).
pub fn posix_tz(offset_s: i64) -> String {
    let sign = if offset_s >= 0 { '+' } else { '-' };
    let a = offset_s.abs();
    let (h, m) = (a / 3600, (a % 3600) / 60);
    let name = if m > 0 { format!("{sign}{h:02}{m:02}") } else { format!("{sign}{h:02}") };
    let posix_sign = if offset_s >= 0 { "-" } else { "" };
    if m > 0 { format!("<{name}>{posix_sign}{h}:{m:02}") } else { format!("<{name}>{posix_sign}{h}") }
}

#[cfg(test)]
mod tests {
    #[test]
    fn zones() {
        assert_eq!(super::posix_tz(4 * 3600), "<+04>-4");
        assert_eq!(super::posix_tz(5 * 3600 + 1800), "<+0530>-5:30");
        assert_eq!(super::posix_tz(-5 * 3600), "<-05>5");
        assert_eq!(super::posix_tz(0), "<+00>-0");
    }
}
