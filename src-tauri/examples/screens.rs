// Writes each of the cube's screens as raw RGBA (240 x 240), for the brand pictures and docs:
//   cargo run --example screens -- <folder>
use lumos_lib::paint;

fn main() {
    let dir = std::env::args().nth(1).unwrap_or_else(|| ".".into());
    std::fs::create_dir_all(&dir).unwrap();
    let neon = ([255, 20, 40], [255, 60, 160]);
    let w = paint::Weather { temp: Some(24), condition: "Clear", feels: Some(23) };
    let shots: Vec<(&str, paint::Canvas)> = vec![
        ("rest", paint::rest(neon.0, neon.1, 400, &w)),
        ("rest-short", paint::rest(neon.0, neon.1, 42, &paint::Weather { temp: Some(18), condition: "Rain", feels: Some(16) })),
        ("rest-long", paint::rest(neon.0, neon.1, 725, &paint::Weather { temp: Some(31), condition: "Sunny", feels: Some(34) })),
        ("air", paint::on_air("Discord · General", "4 people · 1h 12m")),
        ("air-mic", paint::on_air("mic · Zoom", "")),
        ("muted", paint::quiet(paint::Quiet::Muted, "General", "4 people · 1h 12m")),
        ("deaf", paint::quiet(paint::Quiet::Deafened, "General", "4 people · 1h 12m")),
        ("message", paint::message("A friend", "#general, Your Server")),
        ("standby", paint::standby(neon.0, neon.1, true)),
        ("rest-ember", paint::rest([255, 40, 30], [255, 140, 40], 400, &w)),
        ("rest-dusk", paint::rest([255, 30, 40], [140, 60, 255], 400, &w)),
        ("rest-white", paint::rest([235, 235, 240], [235, 235, 240], 400, &w)),
    ];
    for (name, c) in shots {
        std::fs::write(format!("{dir}/{name}.rgba"), c.to_rgba()).unwrap();
    }
    println!("ok");
}
