// Lumos' window: the cube's screen as it is now (and each of its screens to look at), what Lumos
// sees right now, and the settings. Everything else happens in the app itself (src-tauri), with or
// without this window.

import "@fontsource/jetbrains-mono/400.css";
import "@fontsource/jetbrains-mono/600.css";
import "./style.css";
import { invoke } from "@tauri-apps/api/core";
import runiga from "./headings.js";

const $ = (s) => document.querySelector(s);
const inApp = "__TAURI_INTERNALS__" in window;
const call = (cmd, args) => (inApp ? invoke(cmd, args) : Promise.reject(new Error("open this in the Lumos app")));

// the frame's colours, named
const PRESETS = [
  ["Neon", [255, 20, 40], [255, 60, 160]],
  ["Ember", [255, 40, 30], [255, 140, 40]],
  ["Dusk", [255, 30, 40], [140, 60, 255]],
  ["Rose", [200, 20, 30], [255, 200, 170]],
  ["Red", [255, 30, 30], [255, 30, 30]],
  ["Red, white", [255, 60, 50], [255, 255, 255]],
  ["White", [235, 235, 240], [235, 235, 240]],
  ["Blue, orange", [40, 100, 255], [255, 130, 60]],
];

let app = null; // the last state the app gave
let settings = null; // the settings being edited
let which = "now";
let placeEditing = false;

const hex = (c) => "#" + c.map((v) => v.toString(16).padStart(2, "0")).join("");
const rgb = (h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16));
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const dur = (m) => (m >= 60 ? `${Math.floor(m / 60)}h ${String(m % 60).padStart(2, "0")}m` : `${m}m`);

// ---------- the cube's screen ----------

async function draw() {
  try {
    const buf = await call("preview", { which });
    $("#screen").getContext("2d").putImageData(new ImageData(new Uint8ClampedArray(buf), 240, 240), 0, 0);
  } catch {}
}

const HINTS = {
  now: "What the cube shows right now.",
  rest: "Your time at the PC today, and the weather.",
  air: "A microphone in use, or live in a Discord voice channel.",
  muted: "In a Discord voice channel, muted.",
  deaf: "In a Discord voice channel, deafened.",
  message: "Someone wrote to you on Discord: for 7 seconds.",
  standby: "When this PC is off, the cube draws its own clock in your colours.",
};

$("#screens").onclick = (e) => {
  const b = e.target.closest("button");
  if (!b) return;
  which = b.dataset.s;
  for (const x of $("#screens").querySelectorAll("button")) x.setAttribute("aria-pressed", String(x === b));
  $("#try").hidden = which === "now" || which === "standby";
  $("#screen-hint").textContent = HINTS[which];
  draw();
};
$("#try").onclick = () => call("try_on_cube", { which }).then(() => said("On the cube for 6 seconds."), failed);

// ---------- saying what happened ----------

let saidTimer = 0;
function said(text, err = false) {
  const s = $("#saved");
  s.textContent = text;
  s.classList.toggle("err", err);
  s.style.opacity = 1;
  clearTimeout(saidTimer);
  if (!err) saidTimer = setTimeout(() => (s.style.opacity = 0), 2500);
}
const failed = (e) => said(`Couldn't do that: ${String(e).replace(/^Error: /, "")}`, true);

let saveTimer = 0;
function save(note) {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(async () => {
    try {
      await call("set_settings", { settings });
      said(note || (app?.cube.connected ? "Saved · sent to the cube" : "Saved"));
    } catch (e) {
      failed(e);
    }
    draw();
  }, 200);
}

// ---------- light ----------

function swatches() {
  const box = $("#swatches");
  box.textContent = "";
  let current = "Your own";
  for (const [name, a, b] of PRESETS) {
    const on = same(settings.frame, [a, b]);
    if (on) current = name;
    const s = document.createElement("button");
    s.className = "swatch";
    s.setAttribute("aria-pressed", String(on));
    s.setAttribute("aria-label", name);
    s.style.setProperty("--g", `linear-gradient(135deg, ${hex(a)}, ${hex(b)})`);
    s.append(document.createElement("i"), Object.assign(document.createElement("span"), { textContent: name }));
    s.onclick = () => {
      settings.frame = [a, b];
      $("#c1").value = hex(a);
      $("#c2").value = hex(b);
      light();
      save();
    };
    box.append(s);
  }
  $("#light-name").textContent = current;
}
function light() {
  swatches();
  document.documentElement.style.setProperty("--a", hex(settings.frame[0]));
  document.documentElement.style.setProperty("--b", hex(settings.frame[1]));
}
$("#c1").oninput = (e) => { settings.frame = [rgb(e.target.value), settings.frame[1]]; light(); save(); };
$("#c2").oninput = (e) => { settings.frame = [settings.frame[0], rgb(e.target.value)]; light(); save(); };
$("#brightness").oninput = (e) => { settings.brightness = +e.target.value; $("#brightness-v").textContent = e.target.value + "%"; save(); };
$("#reset-light").onclick = () => {
  settings.frame = [PRESETS[0][1], PRESETS[0][2]];
  settings.brightness = 80;
  fill();
  save("Back to Neon, 80%");
};

// ---------- weather ----------

function placeView() {
  const has = !!settings.place && !placeEditing;
  $("#place").hidden = !has;
  $("#place-search").hidden = has;
  if (has) $("#place-name").textContent = settings.place.name;
  $("#places").textContent = "";
}
$("#place-change").onclick = () => { placeEditing = true; placeView(); $("#place-q").focus(); };
$("#place-remove").onclick = () => { settings.place = null; placeEditing = false; placeView(); save("Removed: the cube shows no weather"); };

async function search() {
  const q = $("#place-q").value.trim();
  const list = $("#places");
  if (!q) return;
  list.innerHTML = "<li class='small'>Looking…</li>";
  try {
    const found = await call("search_places", { name: q });
    list.textContent = "";
    if (!found.length) list.innerHTML = "<li class='small'>Nothing by that name. Try the nearest city.</li>";
    for (const p of found) {
      const b = Object.assign(document.createElement("button"), { textContent: p.name });
      b.onclick = () => {
        settings.place = p;
        placeEditing = false;
        $("#place-q").value = "";
        placeView();
        save(`Weather for ${p.name.split(",")[0]}`);
      };
      const li = document.createElement("li");
      li.append(b);
      list.append(li);
    }
  } catch {
    list.innerHTML = "<li class='small'>Couldn't reach the weather service. Check the internet connection and try again.</li>";
  }
}
$("#place-go").onclick = search;
$("#place-q").onkeydown = (e) => {
  if (e.key === "Enter") search();
  if (e.key === "Escape" && settings.place) { placeEditing = false; placeView(); }
  if (e.key === "ArrowDown") $("#places button")?.focus();
};
$("#places").onkeydown = (e) => {
  const items = [...$("#places").querySelectorAll("button")];
  const i = items.indexOf(document.activeElement);
  if (e.key === "ArrowDown" && i < items.length - 1) { e.preventDefault(); items[i + 1].focus(); }
  if (e.key === "ArrowUp") { e.preventDefault(); (i > 0 ? items[i - 1] : $("#place-q")).focus(); }
};
function units() {
  $("#unit-c").setAttribute("aria-pressed", String(!settings.fahrenheit));
  $("#unit-f").setAttribute("aria-pressed", String(settings.fahrenheit));
}
$("#unit-c").onclick = () => { settings.fahrenheit = false; units(); save(); };
$("#unit-f").onclick = () => { settings.fahrenheit = true; units(); save(); };
$("#show-feels").onchange = (e) => { settings.show_feels = e.target.checked; save(); };

// ---------- on air ----------

function ignoreList() {
  const box = $("#ignore");
  box.textContent = "";
  for (const name of settings.ignore) {
    const chip = Object.assign(document.createElement("span"), { className: "chip", textContent: name });
    const x = Object.assign(document.createElement("button"), { textContent: "×", title: `Count ${name} again` });
    x.setAttribute("aria-label", `Count ${name} again`);
    x.onclick = () => { settings.ignore = settings.ignore.filter((n) => n !== name); ignoreList(); save(); };
    chip.append(x);
    box.append(chip);
  }
  if (!settings.ignore.length) box.append(Object.assign(document.createElement("span"), { className: "small", textContent: "Nothing: every program counts." }));
  candidates();
}
// the programs using a microphone now, to add with one click
function candidates() {
  const box = $("#mic-candidates");
  box.textContent = "";
  const now = (app?.microphone || []).filter((n) => !settings.ignore.includes(n));
  if (!now.length) {
    box.textContent = "Programs using a microphone show up here to add.";
    return;
  }
  box.append("Using a microphone now: ");
  for (const n of now) {
    const b = Object.assign(document.createElement("button"), { className: "chip add", textContent: `+ ${n}` });
    b.setAttribute("aria-label", `Never count ${n}`);
    b.onclick = () => { settings.ignore = [...settings.ignore, n]; ignoreList(); save(`${n} no longer puts you on air`); };
    box.append(b, " ");
  }
}
$("#on-air-mic").onchange = (e) => { settings.on_air_mic = e.target.checked; save(); };

// ---------- discord ----------

const idOk = () => /^\d{17,20}$/.test($("#discord-id").value.trim());
const secretOk = () => $("#discord-secret").value.trim().length >= 16;
const linkable = () => ($("#discord-link").disabled = !(idOk() && secretOk()));
$("#discord-id").oninput = linkable;
$("#discord-secret").oninput = linkable;
$("#discord-link").onclick = () => {
  settings.discord = { client_id: $("#discord-id").value.trim(), client_secret: $("#discord-secret").value.trim() };
  $("#discord-secret").value = "";
  linkable();
  save("Linking: click Authorize in the Discord app");
};
$("#discord-unlink").onclick = async () => {
  try {
    await call("discord_unlink");
    settings.discord = { client_id: "", client_secret: "" };
    said("Discord unlinked");
    refresh();
  } catch (e) {
    failed(e);
  }
};
for (const [id, key] of [["#discord-on", "discord_on"], ["#discord-call", "discord_call_info"], ["#discord-messages", "discord_messages"]]) {
  $(id).onchange = (e) => { settings[key] = e.target.checked; save(); };
}

// ---------- time, cube, app ----------

$("#away").onchange = (e) => { settings.away_minutes = +e.target.value; awayHelp(); save(); };
function awayHelp() {
  const m = settings.away_minutes;
  $("#away-help").textContent = `While music or a video plays you count as here for up to ${m * 6} minutes without input. The day starts again at 4 am.`;
}
$("#h24").onchange = (e) => { settings.h24 = e.target.checked; save(); };
$("#copy-address").onclick = () => navigator.clipboard.writeText($("#pc-address").textContent).then(() => said("Copied"), failed);
$("#autostart").onchange = async (e) => {
  const on = e.target.checked;
  try {
    await call("set_autostart", { on });
    said(on ? "Lumos starts with Windows" : "Lumos won't start with Windows");
  } catch (err) {
    e.target.checked = !on; // it didn't happen
    failed(err);
  }
};

function fill() {
  const s = settings;
  light();
  $("#c1").value = hex(s.frame[0]);
  $("#c2").value = hex(s.frame[1]);
  $("#brightness").value = s.brightness;
  $("#brightness-v").textContent = s.brightness + "%";
  units();
  $("#show-feels").checked = s.show_feels;
  $("#on-air-mic").checked = s.on_air_mic;
  ignoreList();
  $("#discord-on").checked = s.discord_on;
  $("#discord-call").checked = s.discord_call_info;
  $("#discord-messages").checked = s.discord_messages;
  if (![...$("#away").options].some((o) => +o.value === s.away_minutes)) $("#away").append(new Option(`${s.away_minutes} minutes`, s.away_minutes));
  $("#away").value = s.away_minutes;
  awayHelp();
  $("#h24").checked = s.h24;
  placeView();
}

// ---------- what the app says ----------

async function refresh() {
  try {
    app = await call("state");
  } catch {
    return;
  }
  if (!settings) {
    settings = app.settings;
    fill();
  }
  const c = app.cube;
  $("#status").classList.toggle("up", c.connected);
  $("#status span").textContent = c.connected ? "Cube connected" : c.problem || "Cube not connected: set it up";
  $("#status").setAttribute("href", "#cube");
  $("#cube-state").textContent = c.connected ? `Firmware ${c.version} · ${c.address}` : "not connected";
  const port = settings.port === 8766 ? "" : ` port ${settings.port}`;
  $("#connect").hidden = c.connected;
  $("#pc-address").textContent = (app.addresses[0] || "this PC's address") + (port ? `:${settings.port}` : "");
  $("#other-addresses").textContent = app.addresses.length > 1 ? `If the cube can't reach that, try ${app.addresses.slice(1).join(" or ")}.` : "";

  const w = app.weather;
  const deg = (v) => (settings.fahrenheit ? Math.round((v * 9) / 5 + 32) : Math.round(v)) + "°";
  $("#now-today").textContent = `${dur(app.minutes_today)} · ${app.present ? "here" : "away"}`;
  $("#now-weather").textContent = !settings.place ? "no place set" : w ? `${deg(w.temp_c)}, feels ${deg(w.feels_c)}` : app.weather_note ? "can't reach the service" : "fetching…";
  $("#now-mic").textContent = app.microphone.length ? app.microphone.join(", ") : "not in use";
  const d = app.discord;
  const linked = d.linked;
  $("#now-discord").textContent = linked ? (d.in_voice ? `${d.channel || "voice"} · ${d.deaf ? "deafened" : d.mute ? "muted" : "live"}` : "not in voice") : settings.discord.client_id ? d.note || "linking…" : "not linked";
  $("#discord-state").textContent = linked ? "linked" : settings.discord.client_id ? d.note || "linking…" : "";
  const hasKeys = !!settings.discord.client_id;
  $("#discord-linked").hidden = !hasKeys;
  $("#discord-unlinked").hidden = hasKeys;
  for (const id of ["#discord-on", "#discord-call", "#discord-messages"]) $(id).disabled = !linked;
  if (document.activeElement?.closest("#mic-candidates") == null) candidates();
  $("#autostart").checked = app.autostart;
  $("#version").textContent = `Lumos ${app.version}`;
  if (which === "now") draw();
}

// section names in Runiga, drawn from outlines (the font itself isn't shipped)
for (const h of document.querySelectorAll("h2")) {
  const word = runiga.words[h.textContent.trim()];
  if (!word) continue;
  const tall = runiga.ascent - runiga.descent;
  const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  svg.setAttribute("viewBox", `0 0 ${word.width} ${tall}`);
  svg.setAttribute("aria-hidden", "true");
  svg.style.height = `${(tall / runiga.unitsPerEm).toFixed(3)}em`;
  const path = document.createElementNS("http://www.w3.org/2000/svg", "path");
  path.setAttribute("d", word.d);
  path.setAttribute("fill", "currentColor");
  svg.append(path);
  const label = Object.assign(document.createElement("span"), { className: "sr", textContent: h.textContent });
  h.replaceChildren(svg, label);
}

$("#screen-hint").textContent = HINTS.now;
refresh();
setInterval(refresh, 2000);
