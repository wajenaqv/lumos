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
  ["Contrast", [40, 100, 255], [255, 130, 60]],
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
// each section, and the cube's screens it shapes (the first is shown when it opens)
const SECTIONS = {
  light: [["now", "Now"], ["rest", "At rest"], ["standby", "PC off"]],
  weather: [["rest", "At rest"]],
  onair: [["air", "On air"]],
  discord: [["muted", "Muted"], ["deaf", "Deafened"], ["message", "Message"], ["air", "Live"]],
  time: [["rest", "At rest"]],
  cube: [["standby", "PC off"], ["now", "Now"]],
};
let section = "light";

function view(w) {
  which = w;
  for (const b of $("#views").querySelectorAll("button")) b.setAttribute("aria-pressed", String(b.dataset.s === w));
  $("#try").hidden = w === "now" || w === "standby";
  $("#screen-hint").textContent = HINTS[w];
  draw();
}

function open(name) {
  section = name;
  // Time shows your history where the cube usually is
  $(".stage").hidden = name === "time";
  $("main").classList.toggle("wide", name === "time");
  $("#history").hidden = name !== "time";
  if (name === "time") loadHistory();
  for (const b of $("#menu").querySelectorAll("button")) b.setAttribute("aria-current", String(b.dataset.go === name));
  for (const k of Object.keys(SECTIONS)) $(`#p-${k}`).hidden = k !== name;
  const views = SECTIONS[name];
  const box = $("#views");
  box.textContent = "";
  if (views.length > 1) {
    for (const [w, label] of views) {
      const b = Object.assign(document.createElement("button"), { textContent: label });
      b.dataset.s = w;
      b.onclick = () => view(w);
      box.append(b);
    }
  }
  view(views[0][0]);
}
document.addEventListener("click", (e) => {
  const go = e.target.closest("[data-go]");
  if (!go) return;
  e.preventDefault();
  open(go.dataset.go);
});
$("#menu").addEventListener("keydown", (e) => {
  const items = [...$("#menu").querySelectorAll("button")];
  const i = items.indexOf(document.activeElement);
  if (i < 0) return;
  const next = e.key === "ArrowDown" || e.key === "ArrowRight" ? 1 : e.key === "ArrowUp" || e.key === "ArrowLeft" ? -1 : 0;
  if (!next) return;
  e.preventDefault();
  const t = items[(i + next + items.length) % items.length];
  t.focus();
  open(t.dataset.go);
});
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
  for (const [name, a, b] of PRESETS) {
    const on = same(settings.frame, [a, b]);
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

// ---------- today, minute by minute ----------

const NS = "http://www.w3.org/2000/svg";
// the hours along the strip: the day starts at 4 am
(function hours() {
  const box = $("#day-hours");
  for (let h = 0; h <= 24; h += 4) {
    const clock = (4 + h) % 24;
    const label = h === 24 ? "" : clock === 0 ? "midnight" : clock === 12 ? "noon" : clock < 12 ? `${clock} am` : `${clock - 12} pm`;
    if (!label) continue;
    const span = Object.assign(document.createElement("span"), { textContent: label });
    span.style.left = `${(h / 24) * 100}%`;
    box.append(span);
  }
})();

let dayKey = "";
function day(timeline, now) {
  const key = timeline.join("") + "|" + now;
  if (key === dayKey) return;
  dayKey = key;
  const svg = $("#day");
  svg.textContent = "";
  const cls = { 1: "t-away", 2: "t-here", 3: "t-air" };
  let air = 0;
  // one rectangle for each run of the same state
  for (let i = 0; i < timeline.length; ) {
    const v = timeline[i];
    let j = i + 1;
    while (j < timeline.length && timeline[j] === v) j++;
    if (v === 3) air += j - i;
    if (cls[v]) {
      const r = document.createElementNS(NS, "rect");
      r.setAttribute("x", i);
      r.setAttribute("width", j - i);
      r.setAttribute("y", v === 1 ? 7 : 0);
      r.setAttribute("height", v === 1 ? 6 : 20);
      r.setAttribute("class", cls[v]);
      svg.append(r);
    }
    i = j;
  }
  const n = document.createElementNS(NS, "rect");
  n.setAttribute("x", Math.max(0, now - 1));
  n.setAttribute("width", 2);
  n.setAttribute("height", 20);
  n.setAttribute("class", "t-now");
  svg.append(n);
  $("#day-total").textContent = `${dur(app.minutes_today)} at the PC${air ? ` · ${dur(air)} on air` : ""}`;
}

// ---------- history (Time) ----------

let past = []; // [{ day, seconds, minutes }], oldest first, today last
let pastAt = 0;
const DAYS = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];
const MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
const dateOf = (key) => { const [y, m, d] = key.split("-").map(Number); return new Date(y, m - 1, d, 12); };
const keyOf = (dt) => `${dt.getFullYear()}-${String(dt.getMonth() + 1).padStart(2, "0")}-${String(dt.getDate()).padStart(2, "0")}`;
const addDays = (dt, n) => new Date(dt.getFullYear(), dt.getMonth(), dt.getDate() + n, 12);
const onAirOf = (m) => (m.match(/3/g) || []).length;
const label = (dt) => `${DAYS[dt.getDay()]} ${dt.getDate()} ${MONTHS[dt.getMonth()]}`;

function strip(svg, minutes, upto = 1440) {
  svg.setAttribute("viewBox", "0 0 1440 20");
  svg.setAttribute("preserveAspectRatio", "none");
  svg.textContent = "";
  const cls = { 1: "t-away", 2: "t-here", 3: "t-air" };
  for (let i = 0; i < upto; ) {
    const v = +minutes[i] || 0;
    let j = i + 1;
    while (j < upto && (+minutes[j] || 0) === v) j++;
    if (cls[v]) {
      const r = document.createElementNS(NS, "rect");
      r.setAttribute("x", i);
      r.setAttribute("width", j - i);
      r.setAttribute("y", v === 1 ? 7 : 0);
      r.setAttribute("height", v === 1 ? 6 : 20);
      r.setAttribute("class", cls[v]);
      svg.append(r);
    }
    i = j;
  }
}

async function loadHistory(force) {
  if (!force && Date.now() - pastAt < 30000 && past.length) return drawHistory();
  try {
    past = await call("history");
    pastAt = Date.now();
  } catch {
    return;
  }
  drawHistory();
}

function drawHistory() {
  if (!past.length) return;
  const byDay = new Map(past.map((d) => [d.day, d]));
  const todayKey = past[past.length - 1].day;
  const today = dateOf(todayKey);
  const now = app?.minute_now ?? 1440;
  const secs = (d) => (d.day === todayKey && app ? app.minutes_today * 60 : d.seconds);

  // the last seven days
  const week = $("#week");
  week.textContent = "";
  const first = addDays(today, -6);
  $("#week-range").textContent = `${label(first)} – ${label(today)}`;
  let weekSecs = 0, weekAir = 0;
  for (let k = 0; k < 7; k++) {
    const dt = addDays(first, k);
    const key = keyOf(dt);
    const d = byDay.get(key);
    const isToday = key === todayKey;
    week.append(Object.assign(document.createElement("span"), { className: "d" + (isToday ? " today" : ""), textContent: isToday ? "Today" : `${DAYS[dt.getDay()]} ${dt.getDate()}` }));
    const svg = document.createElementNS(NS, "svg");
    strip(svg, d ? d.minutes : "", isToday ? now : 1440);
    week.append(svg);
    const tot = document.createElement("span");
    if (d) {
      const air = onAirOf(isToday ? d.minutes.slice(0, now) : d.minutes);
      weekSecs += secs(d);
      weekAir += air;
      tot.className = "tot";
      tot.innerHTML = `${dur(Math.round(secs(d) / 60))}${air ? `<small>${dur(air)}</small>` : ""}`;
    } else {
      tot.className = "none";
      tot.textContent = "–";
    }
    week.append(tot);
  }
  const hours = document.createElement("div");
  hours.className = "hours";
  for (const [h, t] of [[0, "4 am"], [4, "8 am"], [8, "noon"], [12, "4 pm"], [16, "8 pm"], [20, "midnight"]]) {
    const sp = Object.assign(document.createElement("span"), { textContent: t });
    sp.style.left = `${(h / 24) * 100}%`;
    hours.append(sp);
  }
  week.append(document.createElement("span"), hours);

  // the year: 53 weeks, Monday at the top, this week last
  const grid = $("#grid");
  grid.textContent = "";
  const monday = addDays(today, -((today.getDay() + 6) % 7));
  const start = addDays(monday, -52 * 7);
  const months = $("#months");
  months.textContent = "";
  let lastMonth = -1;
  for (let c = 0; c < 53; c++) {
    const colStart = addDays(start, c * 7);
    if (colStart.getMonth() !== lastMonth) {
      lastMonth = colStart.getMonth();
      if (c < 51) {
        const sp = Object.assign(document.createElement("span"), { textContent: MONTHS[lastMonth] });
        sp.style.left = `${(c / 53) * 100}%`;
        months.append(sp);
      }
    }
    for (let r = 0; r < 7; r++) {
      const dt = addDays(colStart, r);
      const key = keyOf(dt);
      const i = document.createElement("i");
      if (dt > today) i.className = "future";
      else {
        const d = byDay.get(key);
        if (d) {
          const h = secs(d) / 3600;
          i.className = `kept ${h < 1 ? "l0" : h < 4 ? "l1" : h < 6 ? "l2" : h < 8 ? "l3" : "l4"}${onAirOf(d.minutes) > 60 ? " air" : ""}${key === todayKey ? " today" : ""}`;
          i.dataset.day = key;
        }
      }
      grid.append(i);
    }
  }

  // the numbers
  const kept = past.filter((d) => secs(d) > 0);
  const avg = kept.length ? kept.reduce((a, d) => a + secs(d), 0) / kept.length : 0;
  const monthKey = todayKey.slice(0, 7);
  const monthSecs = past.filter((d) => d.day.startsWith(monthKey)).reduce((a, d) => a + secs(d), 0);
  const longest = kept.reduce((a, d) => (!a || secs(d) > secs(a) ? d : a), null);
  const h = (sec) => dur(Math.round(sec / 60));
  $("#stats").innerHTML = [
    [h(weekSecs), "last 7 days"],
    [h(avg), "average day"],
    [h(monthSecs), MONTHS[today.getMonth()]],
    [longest ? h(secs(longest)) : "–", longest ? `longest · ${label(dateOf(longest.day))}` : "longest"],
    [dur(weekAir), "on air, last 7 days", "air"],
    [`${kept.length} ${kept.length === 1 ? "day" : "days"}`, "kept so far"],
  ].map(([b, t, c]) => `<div class="${c || ""}"><b>${b}</b><span>${t}</span></div>`).join("");
}

// a day's card, on hovering its square
$("#grid").addEventListener("mouseover", (e) => {
  const cell = e.target.closest("i.kept");
  const tip = $("#tip");
  if (!cell) { tip.hidden = true; return; }
  const d = past.find((x) => x.day === cell.dataset.day);
  if (!d) return;
  const isToday = d.day === past[past.length - 1].day;
  const m = isToday && app ? d.minutes.slice(0, app.minute_now) : d.minutes;
  const firstIn = m.search(/[23]/), lastOut = m.length - 1 - [...m].reverse().join("").search(/[23]/);
  const clock = (min) => { const t = (min + 240) % 1440, hh = Math.floor(t / 60), mm = String(t % 60).padStart(2, "0"); return `${((hh + 11) % 12) + 1}:${mm} ${hh < 12 ? "am" : "pm"}`; };
  const air = onAirOf(m);
  const secs = isToday && app ? app.minutes_today * 60 : d.seconds;
  tip.innerHTML = `<div class="row2"><b>${isToday ? "Today" : label(dateOf(d.day))}</b><span>${dur(Math.round(secs / 60))}${air ? ` · <span class="air-t">${dur(air)} on air</span>` : ""}</span></div><svg></svg>${firstIn >= 0 ? `<div class="row2"><span>first in ${clock(firstIn)}</span><span>last out ${clock(lastOut)}</span></div>` : ""}`;
  strip(tip.querySelector("svg"), d.minutes, isToday && app ? app.minute_now : 1440);
  tip.hidden = false;
  const r = cell.getBoundingClientRect(), y = $("#year").getBoundingClientRect();
  tip.style.left = `${Math.max(0, Math.min(y.width - tip.offsetWidth, r.left - y.left - tip.offsetWidth / 2))}px`;
  tip.style.top = `${r.top - y.top - tip.offsetHeight - 10}px`;
});
$("#grid").addEventListener("mouseleave", () => ($("#tip").hidden = true));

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
  $("#cube-state").textContent = c.connected ? `Connected · firmware ${c.version} · ${c.address}` : "Not connected yet.";
  const port = settings.port === 8766 ? "" : ` port ${settings.port}`;
  $("#connect").hidden = c.connected;
  $("#pc-address").textContent = (app.addresses[0] || "this PC's address") + (port ? `:${settings.port}` : "");
  $("#other-addresses").textContent = app.addresses.length > 1 ? `If the cube can't reach that, try ${app.addresses.slice(1).join(" or ")}.` : "";

  const w = app.weather;
  const deg = (v) => (settings.fahrenheit ? Math.round((v * 9) / 5 + 32) : Math.round(v)) + "°";
  const preset = PRESETS.find(([, a, b]) => same(settings.frame, [a, b]));
  $("#sum-light").textContent = `${preset ? preset[0] : "Your own"} · ${settings.brightness}%`;
  const town = settings.place ? settings.place.name.split(",")[0] : "";
  $("#sum-weather").textContent = !settings.place ? "no place set" : w ? `${town} · ${deg(w.temp_c)}` : app.weather_note ? `${town} · can't reach it` : `${town} · fetching…`;
  $("#sum-onair").textContent = !settings.on_air_mic ? "microphone ignored" : app.microphone.filter((n) => !settings.ignore.includes(n)).length ? "on air now" : "microphone not in use";
  const d = app.discord;
  const linked = d.linked;
  $("#sum-discord").textContent = linked ? (d.in_voice ? `${d.channel || "voice"} · ${d.deaf ? "deafened" : d.mute ? "muted" : "live"}` : "linked · not in voice") : settings.discord.client_id ? d.note || "linking…" : "not linked";
  $("#sum-time").textContent = `${dur(app.minutes_today)} today · ${app.present ? "here" : "away"}`;
  $("#today-big").textContent = dur(app.minutes_today);
  day(app.timeline || [], app.minute_now || 0);
  if (section === "time") loadHistory();
  $("#sum-cube").textContent = c.connected ? `connected · ${c.address}` : "not connected";
  const hasKeys = !!settings.discord.client_id;
  $("#discord-linked").hidden = !hasKeys;
  $("#discord-unlinked").hidden = hasKeys;
  for (const id of ["#discord-on", "#discord-call", "#discord-messages"]) $(id).disabled = !linked;
  if (document.activeElement?.closest("#mic-candidates") == null) candidates();
  $("#autostart").checked = app.autostart;
  $("#version").textContent = `Lumos ${app.version}.`;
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

open("light");
refresh();
setInterval(refresh, 2000);
