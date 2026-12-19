// Release builds are a Windows app, not a console program: without this, Windows opens a terminal
// window next to Lumos. Debug builds keep the console for their output.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    lumos_lib::run()
}
