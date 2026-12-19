// Serves the built firmware to a phone on the clock's Wi-Fi, with a button that sends it
// straight to the clock's update address. The stock settings page's own script rejects
// files it doesn't know; the clock itself only checks that the name starts with "SDC2" (SDC2 model; the ESP8266 SD Pro wants "SDP").
// Run: bun pc/serve-firmware.js [path/to/SDC2_....bin] [clock address]
import { basename } from "node:path";

const PORT = Number(process.env.PORT ?? 8765);
const path = process.argv[2] ?? new URL("../build/SDC2_lumos.bin", import.meta.url).pathname.replace(/^\/(\w:)/, "$1");
const CLOCK = process.argv[3] ?? "";  // the clock's address, as its screen shows it
const file = Bun.file(path);
if (!(await file.exists())) { console.log("no such file:", path); process.exit(1); }
const name = basename(path);
if (!name.startsWith("SDC2")) console.log(`warning: ${name} does not start with SDC2; the stock firmware will refuse it`);

const page = `<!doctype html><meta name=viewport content="width=device-width">
<body style="font:18px system-ui;padding:20px;max-width:28em">
<h2>Lumos firmware</h2>
<p><b>${name}</b>, ${(file.size / 1024).toFixed(0)} KB</p>
<p>Clock: <input id=clock value="${CLOCK}" style="font:inherit;width:9em"></p>
<button id=go style="font:inherit;font-size:22px;padding:12px 20px;background:#c60;color:#fff;border:0;border-radius:10px">Install on the clock</button>
<form id=otaform method=post enctype="multipart/form-data" style="display:none"><input type=file name=update id=otafile></form>
<p id=msg></p>
<p><button id=go-fetch style="font:inherit;padding:8px 14px">Install (old way, in the background)</button></p>
<p><button id=diag style="font:inherit;padding:8px 14px">Read the clock's update page</button></p>
<div id=sandbox style="display:none"></div>
<p style="color:#777;font-size:14px">Keep this page open and the clock plugged in until the clock restarts.
<br><a href="/${name}" download>Download the file instead</a></p>
<script>
const msg = (s) => (document.getElementById("msg").innerHTML = s);
// Install: a plain form post straight to the clock, so the phone shows the clock's own reply.
// (On the SDC2 clock both the page script and the firmware want names starting "SDC2".)
document.getElementById("go").onclick = async () => {
  const clock = document.getElementById("clock").value.trim();
  try {
    msg("Getting the firmware from the PC...");
    const blob = await (await fetch("/${name}")).blob();
    const dt = new DataTransfer();
    dt.items.add(new File([blob], "${name}", { type: "application/octet-stream" }));
    const f = document.getElementById("otaform");
    f.action = "http://" + clock + "/update_ota";
    document.getElementById("otafile").files = dt.files;
    log("form-submit", { clock, size: blob.size });
    msg("Sending it to the clock... the clock's answer opens next. It takes up to a minute.");
    f.submit();
  } catch (e) { msg("Failed: " + e); log("failed", { error: String(e) }); }
};
document.getElementById("go-fetch").onclick = async () => {
  const clock = document.getElementById("clock").value.trim();
  try {
    msg("Getting the firmware from the PC...");
    const blob = await (await fetch("/${name}")).blob();
    const fd = new FormData();
    fd.append("update", blob, "${name}");
    msg("Sending it to the clock... (about 30 s)");
    const t = Date.now();
    let err = "";
    await fetch("http://" + clock + "/update_ota", { method: "POST", body: fd, mode: "no-cors" })
      .catch((e) => { err = String(e); }); // the clock may also restart before it answers
    const s = ((Date.now() - t) / 1000).toFixed(1);
    log("sent", { seconds: s, error: err });
    msg((err ? "The clock didn't take it (" + err + ") after " : "Sent in ") + s + " s. Watch the clock.");
  } catch (e) { msg("Failed: " + e); log("failed", { error: String(e) }); }
};

// --- diagnosis: load the clock's own settings script and send the PC how it uploads firmware ---
function log(what, data) {
  fetch("/log?what=" + encodeURIComponent(what), { method: "POST", body: JSON.stringify(data) });
}
window.addEventListener("error", (e) => log("page-error", { message: e.message, src: e.filename, line: e.lineno }));
document.getElementById("diag").onclick = () => {
  const clock = document.getElementById("clock").value.trim();
  const before = new Set(Object.getOwnPropertyNames(window));
  const sc = document.createElement("script");
  sc.src = "http://" + clock + "/javascript.js";
  sc.onload = sc.onerror = (ev) => {
    const fns = {};
    for (const k of Object.getOwnPropertyNames(window)) {
      if (before.has(k)) continue;
      try { const v = window[k]; fns[k] = typeof v === "function" ? v.toString() : JSON.stringify(v)?.slice(0, 2000); } catch (e) { fns[k] = "?" + e; }
    }
    log("clock-script", { loaded: ev.type, names: Object.keys(fns), fns });
    msg(ev.type === "load" ? "Read the clock's page script (" + Object.keys(fns).length + " items). Tell Claude." : "Couldn't load the clock's page script.");
  };
  document.body.appendChild(sc);
};
</script>`;

Bun.serve({
  hostname: "0.0.0.0",
  port: PORT,
  async fetch(req, server) {
    const ip = server.requestIP(req)?.address ?? "?";
    const url = new URL(req.url);
    console.log(`${new Date().toISOString()} ${ip} ${req.method} ${url.pathname}${url.search}`);
    if (url.pathname === "/" + name)
      return new Response(file, { headers: { "content-type": "application/octet-stream", "content-disposition": `attachment; filename="${name}"` } });
    if (url.pathname === "/sent") return new Response("ok");
    if (url.pathname === "/log") {
      const body = await req.text();
      const what = url.searchParams.get("what");
      await Bun.write(new URL(`../build/log-${what}-${Date.now()}.json`, import.meta.url).pathname.replace(/^\/(\w:)/, "$1"), body);
      console.log(`  log ${what}: ${body.slice(0, 300)}`);
      return new Response("ok");
    }
    return new Response(page, { headers: { "content-type": "text/html; charset=utf-8" } });
  },
});
console.log(`serving ${name} (${file.size} bytes) on port ${PORT}, clock ${CLOCK}`);
