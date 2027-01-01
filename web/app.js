import { ESPLoader, Transport } from "./vendor/esptool-js.bundle.js";
import { md5 } from "./md5.js";
import {
  buildFlashPlan,
  classifyLayout,
  ESP32C3_EXPECTED_FLASH_SIZE,
  parsePartitionTable,
} from "./partitions.js";

const DEVICES = {
  x3: { id: "x3", label: "Xteink X3", short: "X3", chip: "ESP32-C3", hasCrosspointDual: true },
  x4: { id: "x4", label: "Xteink X4 v1 (USB-C)", short: "X4 v1 (USB-C)", chip: "ESP32-C3", hasCrosspointDual: true },
  x4c: { id: "x4c", label: 'Xteink X4 v2 ("Classic")', short: 'X4 v2 ("Classic")', chip: "ESP32-S3", hasCrosspointDual: true, beta: true },
  x4pro: { id: "x4pro", label: "Xteink X4 Pro", short: "X4 Pro", chip: "ESP32-S3", hasCrosspointDual: true },
};

const state = {
  device: "x4",
  deviceChosen: false,
  mode: "dual",
  modeChosen: false,
  selectedBeta: null,
  manifest: null,
  busy: false,
  port: null,
  transport: null,
  esploader: null,
  connectedChip: null,
  connectedDeviceId: null,
  connectedDesc: "",
  flashSize: "",
  mac: "",
  parsedTable: null,
  layout: null,
  otadataBytes: null,
  localXtype: null,
  localCrosspoint: null,
  flashCount: null,
};

const STATS_DOC_PATH = "projects/russells-writing/databases/(default)/documents/xtypeStats/flasher";
const STATS_DOC_URL = `https://firestore.googleapis.com/v1/${STATS_DOC_PATH}`;
const STATS_COMMIT_URL = "https://firestore.googleapis.com/v1/projects/russells-writing/databases/(default)/documents:commit";

function setFlashCount(count) {
  const el = $("flash-count-badge");
  if (!el || !Number.isFinite(count) || count < 0) return;
  const n = Math.floor(count);
  state.flashCount = n;
  el.textContent = `Installed ${n.toLocaleString()} ${n === 1 ? "time" : "times"}`;
  el.classList.remove("hidden");
}

async function loadFlashStats() {
  try {
    const res = await fetch(STATS_DOC_URL, { cache: "no-store" });
    if (res.status === 404) {
      setFlashCount(0);
      return;
    }
    if (!res.ok) return;
    const data = await res.json();
    const raw = data?.fields?.count?.integerValue;
    if (raw !== undefined) setFlashCount(Number(raw));
  } catch (_) {
    // Stats are best-effort; never surface errors or block flashing.
  }
}

async function recordFlashStart() {
  try {
    const res = await fetch(STATS_COMMIT_URL, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        writes: [
          {
            transform: {
              document: STATS_DOC_PATH,
              fieldTransforms: [
                {
                  fieldPath: "count",
                  increment: { integerValue: "1" },
                },
              ],
            },
          },
        ],
      }),
    });
    if (!res.ok) return;
    const data = await res.json();
    const raw = data?.writeResults?.[0]?.transformResults?.[0]?.integerValue;
    if (raw !== undefined) setFlashCount(Number(raw));
    else if (typeof state.flashCount === "number") setFlashCount(state.flashCount + 1);
  } catch (_) {
    // Stats are best-effort; never block or fail a flash.
  }
}

const $ = (id) => document.getElementById(id);

function appendLog(text) {
  const out = $("log-output");
  out.textContent += text;
  if (out.textContent.length > 60000) {
    out.textContent = out.textContent.slice(-45000);
  }
  out.scrollTop = out.scrollHeight;
}

function logLine(line) {
  appendLog(`${line}\n`);
}

// Confetti when a flash has gone through: it bursts out of the "Done!" box and
// falls down the page. Nothing is drawn for a reader who has asked for reduced
// motion, and nothing here can stop the page: any fault is swallowed.
let celebrations = 0;

function celebrate(fromEl) {
  celebrations += 1;
  try {
    if (!fromEl || typeof fromEl.getBoundingClientRect !== "function") return;
    if (window.matchMedia?.("(prefers-reduced-motion: reduce)").matches) return;
    const canvas = document.createElement("canvas");
    const ctx = canvas.getContext?.("2d");
    if (!ctx) return;
    const width = window.innerWidth;
    const height = window.innerHeight;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    canvas.className = "confetti";
    canvas.width = Math.round(width * dpr);
    canvas.height = Math.round(height * dpr);
    canvas.setAttribute("aria-hidden", "true");
    document.body.appendChild(canvas);
    ctx.scale(dpr, dpr);

    const box = fromEl.getBoundingClientRect();
    const colors = ["#1e5c3a", "#2c9e62", "#8fd4a8", "#ffdd00", "#f2a03d", "#e4572e", "#3a86c8", "#111111"];
    const pieces = [];
    for (let i = 0; i < 260; i++) {
      // Out of the box: upwards and to both sides, some thrown much harder than others.
      const angle = -Math.PI / 2 + (Math.random() - 0.5) * Math.PI * 1.25;
      const speed = 6 + Math.random() * 17;
      pieces.push({
        x: box.left + Math.random() * box.width,
        y: box.top + Math.random() * box.height,
        vx: Math.cos(angle) * speed,
        vy: Math.sin(angle) * speed,
        w: 6 + Math.random() * 7,
        h: 3 + Math.random() * 5,
        turn: Math.random() * Math.PI * 2,
        spin: (Math.random() - 0.5) * 0.5,
        sway: Math.random() * Math.PI * 2,
        color: colors[i % colors.length],
      });
    }

    const lastsMs = 5000;
    const start = performance.now();
    let last = start;
    const frame = (now) => {
      const step = Math.min(50, now - last) / 16.67;
      last = now;
      const age = now - start;
      ctx.clearRect(0, 0, width, height);
      let seen = 0;
      for (const p of pieces) {
        p.vy += 0.32 * step; // falls
        p.vx *= Math.pow(0.985, step); // and slows in the air
        p.vy = Math.min(p.vy, 7.5);
        p.sway += 0.08 * step;
        p.x += (p.vx + Math.sin(p.sway) * 0.9) * step;
        p.y += p.vy * step;
        p.turn += p.spin * step;
        if (p.y > height + 20) continue;
        seen += 1;
        ctx.save();
        ctx.globalAlpha = age > lastsMs - 900 ? Math.max(0, (lastsMs - age) / 900) : 1;
        ctx.translate(p.x, p.y);
        ctx.rotate(p.turn);
        ctx.fillStyle = p.color;
        // A paper piece turning over: its height comes and goes.
        ctx.fillRect(-p.w / 2, (-p.h / 2) * Math.cos(p.sway), p.w, p.h * Math.cos(p.sway));
        ctx.restore();
      }
      if (age < lastsMs && seen > 0) {
        requestAnimationFrame(frame);
      } else {
        canvas.remove();
      }
    };
    requestAnimationFrame(frame);
  } catch (_) {
    // decoration only
  }
}

// The log sits right under the Flash button. It opens by itself when work on
// the device starts, so that what is happening can be read as it happens.
function showLog() {
  const log = $("log-accordion");
  if (log) log.open = true;
}

function formatMB(bytes) {
  return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
}

function formatDlSize(bytes) {
  if (bytes < 100 * 1024) {
    return `${(bytes / 1024).toFixed(1)} KB`;
  }
  return formatMB(bytes);
}

const MONTH_NAMES = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];

function formatDate(dateStr) {
  if (!dateStr) return "";
  const parts = String(dateStr).split("-");
  if (parts.length !== 3) return String(dateStr);
  const year = Number(parts[0]);
  const month = Number(parts[1]);
  const day = Number(parts[2]);
  if (!year || month < 1 || month > 12 || !day) return String(dateStr);
  return `${MONTH_NAMES[month - 1]} ${day}, ${year}`;
}

function updateDirectDownloads() {
  for (const card of document.querySelectorAll("[data-dl-device][data-dl-key]")) {
    const devId = card.dataset.dlDevice;
    const key = card.dataset.dlKey;
    const meta = card.querySelector(".dl-meta");
    const badges = card.querySelector(".dl-badges");
    if (!meta) continue;
    const info = state.manifest?.devices?.[devId]?.files?.[key];
    if (badges) {
      let verBadge = badges.querySelector(".badge-ver");
      if (info?.version) {
        if (!verBadge) {
          verBadge = document.createElement("span");
          verBadge.className = "badge badge-ver";
          badges.prepend(verBadge);
        }
        verBadge.textContent = info.version;
      } else if (verBadge) {
        verBadge.remove();
      }
    }
    if (!info) {
      meta.textContent = "Version, size & SHA-256 unavailable until manifest loads";
      meta.removeAttribute("title");
      continue;
    }
    const verPart = info.version ? `${info.version} · ` : "";
    const datePart = info.updatedDate ? `Updated ${formatDate(info.updatedDate)} · ` : "";
    meta.textContent = `${verPart}${datePart}${formatDlSize(info.size)} (${info.size.toLocaleString()} bytes) · sha256: ${info.sha256.slice(0, 12)}…`;
    meta.title = [
      info.version ? `Version: ${info.version}` : "",
      info.updatedAt ? `Updated: ${info.updatedAt}` : "",
      `SHA-256: ${info.sha256}`,
    ]
      .filter(Boolean)
      .join(" · ");
  }
}

function sha256Hex(bytes) {
  const slice = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
  return crypto.subtle.digest("SHA-256", slice).then((buf) => {
    const view = new Uint8Array(buf);
    let hex = "";
    for (let i = 0; i < view.length; i++) {
      hex += view[i].toString(16).padStart(2, "0");
    }
    return hex;
  });
}

function setBanner(id, message) {
  const el = $(id);
  if (!message) {
    el.classList.add("hidden");
    el.textContent = "";
  } else {
    el.textContent = message;
    el.classList.remove("hidden");
  }
}

function clearFeedback() {
  setBanner("status-ok", "");
  setBanner("status-err", "");
  setBanner("connect-err", "");
}

// Progress is shown where the work was started: in step 1 while connecting,
// in step 4 (under the Flash button) for everything else.
let progressAt = "";

function setProgress(active, label = "", pct = 0, detail = "") {
  if (!active) {
    $("progress-wrap").classList.add("hidden");
    $("connect-progress-wrap").classList.add("hidden");
    return;
  }
  $(`${progressAt}progress-wrap`).classList.remove("hidden");
  $(`${progressAt}progress-label`).textContent = label;
  const clamped = Math.max(0, Math.min(100, Math.round(pct)));
  $(`${progressAt}progress-pct`).textContent = `${clamped}%`;
  $(`${progressAt}progress-fill`).style.width = `${clamped}%`;
  $(`${progressAt}progress-detail`).textContent = detail;
}

function updateSizes() {
  const devManifest = state.manifest?.devices?.[state.device];
  if (!devManifest?.files) {
    if ($("dual-versions")) $("dual-versions").textContent = "Versions unavailable until manifest loads";
    if ($("standalone-versions")) $("standalone-versions").textContent = "Version unavailable until manifest loads";
    return;
  }
  const f = devManifest.files;
  const xtypeVer = f.xtype.version || devManifest.version || "";
  const xtypeDate = f.xtype.updatedDate ? formatDate(f.xtype.updatedDate) : "";
  const cpVer = f.crosspoint.version || devManifest.crosspointVersion || "";
  const cpDate = f.crosspoint.updatedDate ? formatDate(f.crosspoint.updatedDate) : "";

  if ($("standalone-versions")) {
    $("standalone-versions").textContent = state.localXtype
      ? `Local XType: ${state.localXtype.name}`
      : `XType ${xtypeVer}${xtypeDate ? ` (${xtypeDate})` : ""}`;
  }

  const xtypeDualLabel = state.localXtype
    ? `Local XType (${state.localXtype.name})`
    : `XType ${xtypeVer}${xtypeDate ? ` (${xtypeDate})` : ""}`;
  const cpDualLabel = state.localCrosspoint
    ? `Local CrossPoint (${state.localCrosspoint.name})`
    : `CrossPoint ${cpVer}${cpDate ? ` (${cpDate})` : ""}`;
  if ($("dual-versions")) {
    $("dual-versions").textContent = `${xtypeDualLabel}\n${cpDualLabel}`;
  }
}

function safetyAssessment() {
  if (!state.esploader) return { ok: false, text: "Not connected" };
  const expected = DEVICES[state.device];
  if (!state.connectedDeviceId) {
    return {
      ok: false,
      text: `Unsupported chip (${state.connectedChip || "unknown"}) — only X3 / X4 v1 (USB-C) (ESP32-C3) and X4 v2 ("Classic") / X4 Pro (ESP32-S3) are supported.`,
    };
  }
  if (state.connectedChip !== expected.chip) {
    return {
      ok: false,
      text: `Device mismatch: connected board is ${DEVICES[state.connectedDeviceId].label} (${state.connectedChip}), but ${expected.label} is selected under Select your device.`,
    };
  }
  if (state.flashSize !== ESP32C3_EXPECTED_FLASH_SIZE) {
    return {
      ok: false,
      text: `Unexpected flash size (${state.flashSize || "unknown"}); expected ${ESP32C3_EXPECTED_FLASH_SIZE}.`,
    };
  }
  const layoutId = state.layout?.id;
  if (state.device === "x3" && layoutId === "launcher") {
    return {
      ok: false,
      text: "Device mismatch: partition table matches Xteink X4 v1 (USB-C) (Launcher-X4), but Xteink X3 is selected under Select your device.",
    };
  }
  if (state.device === "x4" && layoutId === "stock_x3") {
    return {
      ok: false,
      text: "Device mismatch: partition table matches stock Xteink X3, but Xteink X4 v1 (USB-C) is selected under Select your device.",
    };
  }
  if (state.connectedChip === "ESP32-C3" && layoutId !== "stock_x3" && layoutId !== "launcher") {
    return {
      ok: true,
      text: `Ready — ${expected.label} (${state.connectedChip}, ${state.flashSize} — confirm X3 or X4 v1 (USB-C))`,
    };
  }
  if (state.connectedChip === "ESP32-S3") {
    return {
      ok: true,
      text: `Ready — ${expected.label} (${state.connectedChip}, ${state.flashSize} — confirm X4 v2 ("Classic") or X4 Pro)`,
    };
  }
  return { ok: true, text: `Ready — ${expected.label} (${state.connectedChip}, ${state.flashSize})` };
}

function updateUI() {
  const isX3 = state.deviceChosen && state.device === "x3";
  const isX4 = state.deviceChosen && state.device === "x4";
  const isX4c = state.deviceChosen && state.device === "x4c";
  const isPro = state.deviceChosen && state.device === "x4pro";
  $("tab-x3").classList.toggle("selected", isX3);
  $("tab-x3").setAttribute("aria-selected", String(isX3));
  $("tab-x4").classList.toggle("selected", isX4);
  $("tab-x4").setAttribute("aria-selected", String(isX4));
  $("tab-x4c").classList.toggle("selected", isX4c);
  $("tab-x4c").setAttribute("aria-selected", String(isX4c));
  $("tab-x4pro").classList.toggle("selected", isPro);
  $("tab-x4pro").setAttribute("aria-selected", String(isPro));
  $("x3-notice").classList.toggle("hidden", !isX3);
  $("x4c-notice").classList.toggle("hidden", !isX4c);
  $("x4pro-notice").classList.toggle("hidden", !isPro);

  $("mode-dual").classList.toggle("selected", state.modeChosen && !state.selectedBeta && state.mode === "dual");
  $("mode-standalone").classList.toggle("selected", state.modeChosen && !state.selectedBeta && state.mode === "standalone");
  $("beta-versions")?.classList.toggle("beta-selected", Boolean(state.selectedBeta));

  for (const el of document.querySelectorAll(".device-tab, .mode-card")) {
    el.disabled = state.busy;
  }

  updateSizes();
  updateDirectDownloads();

  // "Flash my [device] with [setup]": what was chosen in steps 2 and 3, each in a box of its own.
  const flashButton = $("btn-flash");
  const chip = (text) => {
    const el = document.createElement("span");
    el.className = "flash-chip";
    el.textContent = text;
    return el;
  };
  const deviceChipText = state.deviceChosen ? DEVICES[state.device].short : "choose device";
  if (state.selectedBeta) {
    const betaChip = document.createElement("span");
    betaChip.className = "flash-chip flash-chip-beta";
    const betaTag = document.createElement("span");
    betaTag.className = "beta-red";
    betaTag.textContent = "BETA VERSION";
    const setupLabel = state.selectedBeta.mode === "dual" ? "Dual Boot" : "XType Only";
    betaChip.replaceChildren(betaTag, ` ${state.selectedBeta.beta.version} (${setupLabel})`);
    flashButton.replaceChildren(
      "Flash my ",
      chip(deviceChipText),
      " with ",
      betaChip,
    );
  } else {
    const modeChipText = state.modeChosen
      ? state.mode === "dual"
        ? "Dual Boot: XType + CrossPoint"
        : "XType Only"
      : "choose firmware";
    flashButton.replaceChildren(
      "Flash my ",
      chip(deviceChipText),
      " with ",
      chip(modeChipText),
    );
  }

  const connected = Boolean(state.esploader);
  const serialSupported = "serial" in navigator;
  $("connect-panel")?.classList.toggle("selected", connected);
  $("btn-connect").classList.toggle("hidden", connected);
  $("btn-connect").disabled = state.busy || !serialSupported || connected;
  $("btn-connect-all").classList.toggle("hidden", connected);
  $("btn-connect-all").disabled = state.busy || !serialSupported || connected;
  $("connect-hint")?.classList.toggle("hidden", connected);
  $("btn-disconnect").classList.toggle("hidden", !connected);
  $("btn-disconnect").disabled = state.busy;

  const revealStep = (id, show) => {
    const el = $(id);
    if (!el) return;
    const wasRevealed = el.classList.contains("revealed");
    el.classList.toggle("revealed", show);
    if (show && !wasRevealed) {
      requestAnimationFrame(() => el.scrollIntoView?.({ behavior: "smooth", block: "nearest" }));
    }
  };
  revealStep("step-firmware", state.deviceChosen);
  revealStep("step-connect", state.deviceChosen && state.modeChosen);
  revealStep("step-flash", (state.deviceChosen && state.modeChosen && connected) || Boolean($("status-ok")?.textContent));

  const safety = safetyAssessment();
  const manifestReady = Boolean(state.manifest?.devices?.[state.device]);
  const hasLocalForMode = Boolean(state.localXtype && (state.mode !== "dual" || state.localCrosspoint));
  const canFlash =
    !state.busy && connected && state.deviceChosen && state.modeChosen && safety.ok && (manifestReady || hasLocalForMode);

  $("btn-flash").disabled = !canFlash;
  $("btn-backup").disabled = state.busy || !connected || !state.connectedDeviceId;
  $("btn-update-xtype").disabled =
    state.busy || !connected || !safety.ok || !manifestReady || !state.layout?.canUpdateXtypeOnly;
  $("btn-force-xtype").disabled =
    state.busy || !connected || !safety.ok || !state.layout?.isDual;

  renderBetaVersions();

  const hasLocal = Boolean(state.localXtype || state.localCrosspoint);
  $("btn-clear-local").classList.toggle("hidden", !hasLocal);

  const badge = $("connection-badge");
  const info = $("device-info");
  if (!connected) {
    badge.textContent = "Not connected";
    badge.className = "badge";
    info.classList.add("hidden");
  } else {
    badge.textContent = safety.ok ? `${DEVICES[state.device].label} connected` : "Check device warning";
    badge.className = safety.ok ? "badge badge-ok" : "badge badge-err";
    info.classList.remove("hidden");
    $("info-chip").textContent = state.connectedDesc || state.connectedChip || "Unknown";
    $("info-flash").textContent = `${state.flashSize || "?"} · ${state.mac || "MAC unknown"}`;
    $("info-layout").textContent = state.layout
      ? `${state.layout.label} (NVS ${Math.round(state.layout.nvsSize / 1024)} KB)`
      : "Unknown";
    $("info-safety").textContent = safety.text;
  }
}

async function fetchVerifiedBinary(entry, label) {
  setProgress(true, `Downloading ${label}…`, 0, `${formatMB(entry.size)}`);
  const res = await fetch(`./${entry.path}`, { cache: "no-store" });
  if (!res.ok) {
    throw new Error(`Failed to fetch ${entry.path} (HTTP ${res.status})`);
  }
  const bytes = new Uint8Array(await res.arrayBuffer());
  if (bytes.length !== entry.size) {
    throw new Error(`${label} size mismatch: expected ${entry.size} bytes, got ${bytes.length}`);
  }
  const digest = await sha256Hex(bytes);
  if (digest !== entry.sha256) {
    throw new Error(`${label} SHA-256 verification failed`);
  }
  logLine(`[verify] ${label}: ${bytes.length} bytes, sha256=${digest.slice(0, 16)}…`);
  return bytes;
}

function renderBetaVersions() {
  const list = $("beta-list");
  if (!list) return;
  const betas = state.manifest?.betas || [];
  if (!betas.length) {
    const empty = document.createElement("p");
    empty.className = "subtitle";
    empty.textContent = "No beta test builds are posted right now.";
    list.replaceChildren(empty);
    return;
  }

  const cards = [];
  for (const beta of betas) {
    const dev = DEVICES[beta.device];
    if (!dev) continue;
    const isCardSelected = Boolean(state.selectedBeta && state.selectedBeta.beta.id === beta.id);

    const card = document.createElement("div");
    card.className = "beta-card";

    const head = document.createElement("div");
    head.className = "beta-card-head";
    const title = document.createElement("div");
    title.className = "beta-card-title";
    title.textContent = beta.title || `${dev.label} ${beta.version}`;
    const badges = document.createElement("div");
    badges.className = "beta-card-badges";
    const devBadge = document.createElement("span");
    devBadge.className = "badge";
    devBadge.textContent = dev.short;
    const verBadge = document.createElement("span");
    verBadge.className = "badge badge-warn";
    verBadge.textContent = beta.version;
    badges.appendChild(devBadge);
    badges.appendChild(verBadge);
    head.appendChild(title);
    head.appendChild(badges);
    card.appendChild(head);

    if (beta.notes) {
      const notes = document.createElement("p");
      notes.className = "beta-card-notes";
      notes.textContent = beta.notes;
      card.appendChild(notes);
    }

    const meta = document.createElement("div");
    meta.className = "beta-card-meta";
    meta.textContent = `${beta.version} · ${formatDate(beta.date)} · ${formatMB(beta.size)} · SHA-256 ${beta.sha256.slice(0, 12)}…`;
    card.appendChild(meta);

    const actions = document.createElement("div");
    actions.className = "beta-card-actions";

    const mkChoice = (label, mode) => {
      const selected = isCardSelected && state.selectedBeta.mode === mode;
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = selected ? "btn beta-choice selected" : "btn beta-choice";
      btn.textContent = label;
      btn.disabled = state.busy;
      btn.addEventListener("click", () => {
        if (state.busy) return;
        state.device = beta.device;
        state.deviceChosen = true;
        state.mode = mode;
        state.modeChosen = true;
        state.selectedBeta = { beta, mode };
        updateUI();
      });
      return btn;
    };

    actions.appendChild(mkChoice(`${beta.version} (Dual Boot)`, "dual"));
    actions.appendChild(mkChoice(`${beta.version} (XType Only)`, "standalone"));

    const dl = document.createElement("a");
    dl.className = "btn-link";
    dl.href = `./${beta.path}`;
    dl.download = beta.path.split("/").pop() || `${beta.version}.bin`;
    dl.textContent = "Download .bin";
    actions.appendChild(dl);
    card.appendChild(actions);

    cards.push(card);
  }
  list.replaceChildren(...cards);
}

async function loadImagesForMode(mode, betaEntry = null) {
  if (mode === "reset_otadata") {
    return { otadataCurrent: state.otadataBytes };
  }

  const targetDevice = betaEntry ? betaEntry.device : state.device;
  const devManifest = state.manifest?.devices?.[targetDevice];
  if (!devManifest?.files && !state.localXtype && !betaEntry) {
    throw new Error("Build manifest is not loaded.");
  }
  const f = devManifest?.files;

  const images = { otadataCurrent: state.otadataBytes };
  if (mode === "dual" || mode === "standalone") {
    if (!f) throw new Error("Build manifest is not loaded.");
    images.bootloader = await fetchVerifiedBinary(f.bootloader, "bootloader");
    images.partitionsStandalone =
      mode === "standalone" ? await fetchVerifiedBinary(f.partitions_standalone, "standalone partition table") : null;
    images.partitionsDual =
      mode === "dual" ? await fetchVerifiedBinary(f.partitions_dual, "dual-boot partition table") : null;
  }

  if (betaEntry) {
    images.xtype = await fetchVerifiedBinary(betaEntry, `XType beta (${betaEntry.version})`);
  } else if (state.localXtype) {
    images.xtype = state.localXtype.bytes;
    logLine(`[local] Using local XType file: ${state.localXtype.name} (${images.xtype.length} bytes)`);
  } else {
    images.xtype = await fetchVerifiedBinary(f.xtype, "XType firmware");
  }

  if (mode === "dual") {
    if (!betaEntry && state.localCrosspoint) {
      images.crosspoint = state.localCrosspoint.bytes;
      logLine(`[local] Using local CrossPoint file: ${state.localCrosspoint.name} (${images.crosspoint.length} bytes)`);
    } else {
      images.crosspoint = await fetchVerifiedBinary(f.crosspoint, "CrossPoint firmware");
    }
  }

  return images;
}

async function disconnectDevice() {
  if (state.transport) {
    try {
      await state.transport.disconnect();
    } catch (_) {
      // ignore disconnect noise
    }
  }
  if (state.port) {
    try {
      await state.port.close();
    } catch (_) {
      // already closed by transport
    }
  }
  state.transport = null;
  state.esploader = null;
  state.port = null;
  state.connectedChip = null;
  state.connectedDeviceId = null;
  state.connectedDesc = "";
  state.flashSize = "";
  state.mac = "";
  state.parsedTable = null;
  state.layout = null;
  state.otadataBytes = null;
  updateUI();
}

function friendlyConnectError(err) {
  const raw = String(err?.message || err || "").replace(/\.+$/, "");
  const lower = raw.toLowerCase();
  if (lower.includes("already open") || lower.includes("in use") || lower.includes("busy") || lower.includes("failed to open")) {
    return "Couldn't open the USB port — another browser tab or app may be using your device. Close any other flasher tabs, press the Reset button on your device, and click Connect via USB again.";
  }
  if (lower.includes("disconnect") || lower.includes("lost") || lower.includes("device has been lost")) {
    return "Lost connection to your device. Check your USB data cable, press the Reset button on your device, and click Connect via USB again.";
  }
  return "Couldn't connect to your device. Press the Reset button on your device (or hold Power for 1 second to wake it), make sure you're using a USB data cable, and click Connect via USB again.";
}

function friendlyFlashError(err) {
  const raw = String(err?.message || err || "").replace(/\.+$/, "");
  const lower = raw.toLowerCase();
  if (lower.includes("lost") || lower.includes("disconnect") || lower.includes("cable") || lower.includes("networkerror")) {
    return "Connection was interrupted while flashing. Reconnect your USB cable, press the Reset button on your device, and try again — nothing is permanently broken.";
  }
  if (lower.includes("timeout") || lower.includes("timed out") || lower.includes("sync")) {
    return "Your device stopped responding while flashing. Press the Reset button on your device, reconnect, and try again.";
  }
  return `Flashing didn't finish (${raw}). Press the Reset button on your device, reconnect, and try again.`;
}

async function connectDevice(useFilters) {
  clearFeedback();
  progressAt = "connect-";
  setProgress(true, "Waiting for USB permission…", 0, "Pick your device in the browser pop-up.");
  let port;
  try {
    port = useFilters
      ? await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x303a }] })
      : await navigator.serial.requestPort();
  } catch (err) {
    setProgress(false);
    progressAt = "";
    if (err?.name !== "NotFoundError") {
      setBanner("connect-err", friendlyConnectError(err));
    }
    return;
  }

  state.busy = true;

  let capturedMac = "";
  const terminal = {
    clean() {
      $("log-output").textContent = "";
    },
    writeLine(data) {
      const m = /^MAC:\s*(.+)$/i.exec(data.trim());
      if (m) capturedMac = m[1].trim();
      appendLog(`${data}\n`);
    },
    write(data) {
      appendLog(data);
    },
  };

  try {
    updateUI();
    await disconnectDevice();
    setProgress(true, "Connecting to bootloader…", 5, "Holding reset lines stable at 115200 baud…");
    const transport = new Transport(port, false);
    const loader = new ESPLoader({
      transport,
      baudrate: 115200,
      romBaudrate: 115200,
      serialOptions: { bufferSize: 65536 },
      terminal,
    });
    loader.FLASH_READ_TIMEOUT = 15000;

    const chipDesc = await loader.main();
    const chipName = loader.chip?.CHIP_NAME || "";
    const flashSize = await loader.detectFlashSize();

    setProgress(true, "Reading current partition table…", 65, "Checking flash layout so settings (NVS) stay intact…");
    const tableBytes = await loader.readFlash(0x8000, 0xc00);
    const parsed = parsePartitionTable(tableBytes);
    const layout = classifyLayout(parsed);
    let otadataBytes = null;
    if (layout.id === "stock_x3") {
      setProgress(true, "Reading boot selection record…", 80, "Checking current X3 active slot in otadata…");
      otadataBytes = await loader.readFlash(0xe000, 0x2000);
    }

    state.port = port;
    state.transport = transport;
    state.esploader = loader;
    state.connectedChip = chipName;
    state.connectedDesc = chipDesc;
    state.flashSize = flashSize || "";
    state.mac = capturedMac;
    state.parsedTable = parsed;
    state.layout = layout;
    state.otadataBytes = otadataBytes;

    if (chipName === "ESP32-C3") {
      if (layout.id === "stock_x3") {
        state.connectedDeviceId = "x3";
        state.device = "x3";
      } else if (layout.id === "launcher") {
        state.connectedDeviceId = "x4";
        state.device = "x4";
      } else {
        state.device = state.device === "x3" ? "x3" : "x4";
        state.connectedDeviceId = state.device;
      }
    } else if (chipName === "ESP32-S3") {
      state.device = state.device === "x4c" ? "x4c" : "x4pro";
      state.connectedDeviceId = state.device;
    } else {
      state.connectedDeviceId = null;
    }

    logLine(`[info] Detected ${chipDesc} (${chipName}), flash=${flashSize}, layout=${layout.id}`);
    setProgress(false);
  } catch (err) {
    const errText = String(err?.message || err).replace(/\.+$/, "");
    logLine(`[error] ${errText}`);
    showLog();
    await disconnectDevice();
    setProgress(false);
    setBanner("connect-err", friendlyConnectError(err));
  } finally {
    progressAt = "";
    state.busy = false;
    updateUI();
  }
}

async function runFlashMode(mode) {
  if (!state.esploader) return;
  const betaEntry = state.selectedBeta?.beta || null;
  clearFeedback();
  state.busy = true;

  try {
    updateUI();
    showLog();
    const targetDev = betaEntry ? betaEntry.device : state.device;
    const betaTag = betaEntry ? ` beta ${betaEntry.version}` : "";
    logLine(`[flash] ${DEVICES[targetDev].label}${betaTag}: getting the files…`);
    void recordFlashStart();
    const images = await loadImagesForMode(mode, betaEntry);
    const plan = buildFlashPlan(mode, state.parsedTable, images);
    const totalBytes = plan.reduce((sum, seg) => sum + seg.data.length, 0);
    const segmentStarts = [];
    let acc = 0;
    for (const seg of plan) {
      segmentStarts.push(acc);
      acc += seg.data.length;
    }

    if (plan.length === 0) {
      logLine(`[flash] ${DEVICES[targetDev].label} otadata already selects XType; restarting.`);
      setProgress(true, "Restarting device…", 100, "Boot record already selects XType.");
    } else {
      logLine(`[flash] Starting mode=${mode}${betaTag} for ${DEVICES[targetDev].label} (${plan.length} region(s), ${totalBytes} bytes)`);
      setProgress(true, "Flashing over USB…", 1, `Writing ${plan.length} flash region(s)…`);

      await state.esploader.writeFlash({
        fileArray: plan.map((seg) => ({ data: seg.data, address: seg.address })),
        flashSize: "keep",
        flashMode: "keep",
        flashFreq: "keep",
        eraseAll: false,
        compress: true,
        calculateMD5Hash: md5,
        reportProgress(fileIndex, written, fileTotal) {
          const seg = plan[fileIndex];
          const segBytes = seg ? seg.data.length : fileTotal;
          const segDone = fileTotal > 0 ? Math.min(segBytes, (written / fileTotal) * segBytes) : segBytes;
          const done = segmentStarts[fileIndex] + segDone;
          const pct = totalBytes > 0 ? (100 * done) / totalBytes : 100;
          const label = seg ? `Writing ${seg.label}…` : "Writing…";
          const detail = seg
            ? `Region ${fileIndex + 1}/${plan.length} at 0x${seg.address.toString(16)} (${formatMB(written)} / ${formatMB(fileTotal)} compressed)`
            : "";
          setProgress(true, label, pct, detail);
        },
      });

      setProgress(true, "Restarting device…", 100, "All MD5 flash checksums verified.");
    }
    try {
      const usbOtg = await state.esploader.usesUsbOtg();
      if (usbOtg) {
        await state.esploader.after("hard_reset", true);
      } else {
        await state.esploader.after("custom_reset", false, "D0|R1|W100|R0|W100");
      }
    } catch (resetErr) {
      logLine(`[info] Device reset sent (${resetErr?.message || resetErr})`);
    }
    await disconnectDevice();
    setProgress(false);
    logLine("[flash] Done. The device is restarting.");

    if (mode === "dual") {
      setBanner(
        "status-ok",
        `Done! Dual Boot (XType + CrossPoint) is flashed to your ${DEVICES[state.device].label} and restarting into XType. Use "Switch to CrossPoint" in XType's menu, and "Switch to XType" on CrossPoint's home screen.`
      );
    } else if (mode === "standalone") {
      setBanner(
        "status-ok",
        `Done! XType Only is flashed to your ${DEVICES[state.device].label} and restarting directly into XType.`
      );
    } else if (mode === "update_xtype") {
      setBanner("status-ok", `Done! XType was updated in place and your ${DEVICES[state.device].label} is restarting.`);
    } else if (mode === "reset_otadata") {
      setBanner("status-ok", `Done! Boot selection points to XType and your ${DEVICES[state.device].label} is restarting into XType.`);
    }
    celebrate($("status-ok"));
  } catch (err) {
    logLine(`[error] ${err?.message || err}`);
    showLog();
    setProgress(false);
    setBanner("status-err", friendlyFlashError(err));
  } finally {
    state.busy = false;
    updateUI();
  }
}

async function runFullBackup() {
  if (!state.esploader) return;
  clearFeedback();
  state.busy = true;

  const totalSize = 16 * 1024 * 1024;
  try {
    updateUI();
    showLog();
    logLine("[backup] Reading all 16 MB of flash…");
    const chunkSize = 64 * 1024;
    const data = new Uint8Array(totalSize);
    setProgress(true, "Reading 16 MB flash backup…", 0, "Do not unplug USB while reading.");
    for (let offset = 0; offset < totalSize; offset += chunkSize) {
      const len = Math.min(chunkSize, totalSize - offset);
      const chunk = await state.esploader.readFlash(offset, len, (_pkt, received) => {
        const done = offset + received;
        const pct = (100 * done) / totalSize;
        setProgress(true, "Reading 16 MB flash backup…", pct, `${formatMB(done)} / ${formatMB(totalSize)}`);
      });
      data.set(chunk, offset);
    }
    const stamp = new Date().toISOString().slice(0, 10);
    const filename = `${state.device}-flash-backup-${stamp}.bin`;
    const blob = new Blob([data], { type: "application/octet-stream" });
    const url = URL.createObjectURL(blob);
    const link = document.createElement("a");
    link.href = url;
    link.download = filename;
    document.body.appendChild(link);
    link.click();
    link.remove();
    URL.revokeObjectURL(url);
    setProgress(false);
    setBanner("status-ok", `Saved ${filename} (${formatMB(data.length)}).`);
    logLine(`[backup] Downloaded ${filename} (${data.length} bytes)`);
  } catch (err) {
    logLine(`[error] Backup failed: ${err?.message || err}`);
    showLog();
    setProgress(false);
    setBanner("status-err", `Backup failed: ${err?.message || err}`);
  } finally {
    state.busy = false;
    updateUI();
  }
}

async function loadLocalFile(input, targetKey) {
  const file = input.files?.[0];
  if (!file) {
    state[targetKey] = null;
    updateUI();
    return;
  }
  const bytes = new Uint8Array(await file.arrayBuffer());
  state[targetKey] = { name: file.name, bytes };
  updateUI();
}

async function loadManifest() {
  try {
    const res = await fetch("./firmware/manifest.json", { cache: "no-store" });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    state.manifest = await res.json();
    setBanner("manifest-error", "");
  } catch (err) {
    setBanner(
      "manifest-error",
      `Could not load firmware manifest (./firmware/manifest.json: ${err?.message || err}). Run scripts/build_web.sh before serving.`
    );
  }
  updateUI();
}

function initEvents() {
  if (!("serial" in navigator)) {
    $("serial-unsupported").classList.remove("hidden");
  }

  $("tab-x3").addEventListener("click", () => {
    if (state.busy) return;
    state.device = "x3";
    state.deviceChosen = true;
    if (state.selectedBeta && state.selectedBeta.beta.device !== "x3") {
      state.selectedBeta = null;
      state.modeChosen = false;
    }
    if (state.connectedChip === "ESP32-C3") state.connectedDeviceId = "x3";
    updateUI();
  });
  $("tab-x4").addEventListener("click", () => {
    if (state.busy) return;
    state.device = "x4";
    state.deviceChosen = true;
    if (state.selectedBeta && state.selectedBeta.beta.device !== "x4") {
      state.selectedBeta = null;
      state.modeChosen = false;
    }
    if (state.connectedChip === "ESP32-C3") state.connectedDeviceId = "x4";
    updateUI();
  });
  $("tab-x4c").addEventListener("click", () => {
    if (state.busy) return;
    state.device = "x4c";
    state.deviceChosen = true;
    if (state.selectedBeta && state.selectedBeta.beta.device !== "x4c") {
      state.selectedBeta = null;
      state.modeChosen = false;
    }
    if (state.connectedChip === "ESP32-S3") state.connectedDeviceId = "x4c";
    updateUI();
  });
  $("tab-x4pro").addEventListener("click", () => {
    if (state.busy) return;
    state.device = "x4pro";
    state.deviceChosen = true;
    if (state.selectedBeta && state.selectedBeta.beta.device !== "x4pro") {
      state.selectedBeta = null;
      state.modeChosen = false;
    }
    if (state.connectedChip === "ESP32-S3") state.connectedDeviceId = "x4pro";
    updateUI();
  });

  $("mode-dual").addEventListener("click", () => {
    if (state.busy) return;
    state.selectedBeta = null;
    state.mode = "dual";
    state.modeChosen = true;
    updateUI();
  });
  $("mode-standalone").addEventListener("click", () => {
    if (state.busy) return;
    state.selectedBeta = null;
    state.mode = "standalone";
    state.modeChosen = true;
    updateUI();
  });

  $("btn-connect").addEventListener("click", () => connectDevice(true));
  $("btn-connect-all").addEventListener("click", () => connectDevice(false));
  $("btn-disconnect").addEventListener("click", async () => {
    await disconnectDevice();
    clearFeedback();
  });

  $("btn-flash").addEventListener("click", () => runFlashMode(state.selectedBeta ? state.selectedBeta.mode : state.mode));
  $("btn-update-xtype").addEventListener("click", () => runFlashMode("update_xtype"));
  $("btn-force-xtype").addEventListener("click", () => runFlashMode("reset_otadata"));
  $("btn-backup").addEventListener("click", () => runFullBackup());

  $("file-xtype").addEventListener("change", (e) => loadLocalFile(e.target, "localXtype"));
  $("file-crosspoint").addEventListener("change", (e) => loadLocalFile(e.target, "localCrosspoint"));
  $("btn-clear-local").addEventListener("click", () => {
    $("file-xtype").value = "";
    $("file-crosspoint").value = "";
    state.localXtype = null;
    state.localCrosspoint = null;
    updateUI();
  });

  $("btn-copy-log").addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText($("log-output").textContent);
      $("btn-copy-log").textContent = "Copied";
      setTimeout(() => {
        $("btn-copy-log").textContent = "Copy log";
      }, 1500);
    } catch (_) {
      // ignore clipboard errors
    }
  });

  function setDownloadFilter(filter) {
    for (const btn of document.querySelectorAll(".dl-filter-btn")) {
      const match = btn.dataset.dlFilter === filter;
      btn.classList.toggle("selected", match);
      btn.setAttribute("aria-selected", String(match));
    }
    for (const card of document.querySelectorAll("#direct-downloads .dl-card")) {
      const devs = (card.dataset.devices || "").split(/\s+/).filter(Boolean);
      card.classList.toggle("hidden", filter !== "all" && !devs.includes(filter));
    }
  }

  for (const btn of document.querySelectorAll(".dl-filter-btn")) {
    btn.addEventListener("click", () => setDownloadFilter(btn.dataset.dlFilter || "all"));
  }

  const SITE_VIEWS = [
    { id: "flasher", nav: "nav-flasher", view: "view-flasher" },
    { id: "emulator", nav: "nav-emulator", view: "view-emulator" },
    { id: "keyboards", nav: "nav-keyboards", view: "view-keyboards" },
    { id: "whats-new", nav: "nav-whats-new", view: "view-whats-new" },
    { id: "feedback", nav: "nav-feedback", view: "view-feedback" },
    { id: "tools", nav: null, view: "view-tools" },
    { id: "downloads", nav: null, view: "view-downloads" },
  ];

  function setProduct(product, updateHash) {
    const isReader = product === "reader";
    $("prod-xtype")?.classList.toggle("selected", !isReader);
    $("prod-xtype")?.setAttribute("aria-selected", String(!isReader));
    $("prod-reader")?.classList.toggle("selected", isReader);
    $("prod-reader")?.setAttribute("aria-selected", String(isReader));
    $("product-xtype-shell")?.classList.toggle("hidden", isReader);
    $("view-reader")?.classList.toggle("hidden", !isReader);
    if (isReader) {
      document.querySelector(".page")?.classList.remove("emu-wide");
      if (updateHash && location.hash !== "#reader") history.replaceState(null, "", "#reader");
    } else if (updateHash && location.hash === "#reader") {
      history.replaceState(null, "", "#flasher");
    }
  }

  function setSiteView(view, updateHash) {
    setProduct("xtype", false);
    const active = SITE_VIEWS.some((v) => v.id === view) ? view : "flasher";
    for (const item of SITE_VIEWS) {
      const on = item.id === active;
      if (item.nav) {
        $(item.nav)?.classList.toggle("selected", on);
        $(item.nav)?.setAttribute("aria-selected", String(on));
      }
      $(item.view)?.classList.toggle("hidden", !on);
    }
    document.querySelector(".page")?.classList.toggle("emu-wide", active === "emulator");
    if (updateHash) {
      const targetHash = `#${active}`;
      if (location.hash !== targetHash) history.replaceState(null, "", targetHash);
    }
    if (active === "tools" || active === "downloads") {
      window.scrollTo?.({ top: 0, behavior: "smooth" });
    }
    window.dispatchEvent(new CustomEvent("xtype-view-change", { detail: { view: active } }));
  }

  for (const item of SITE_VIEWS) {
    if (item.nav) $(item.nav)?.addEventListener("click", () => setSiteView(item.id, true));
  }
  $("btn-tools-back")?.addEventListener("click", () => setSiteView("flasher", true));
  $("btn-downloads-back")?.addEventListener("click", () => setSiteView("flasher", true));
  $("prod-xtype")?.addEventListener("click", () => setProduct("xtype", true));
  $("prod-reader")?.addEventListener("click", () => setProduct("reader", true));
  $("btn-back-xtype")?.addEventListener("click", () => setProduct("xtype", true));
  $("btn-reader-feedback")?.addEventListener("click", () => setSiteView("feedback", true));

  $("feedback-form")?.addEventListener("submit", (e) => {
    e.preventDefault();
    const type = $("fb-type")?.value || "General feedback";
    const device = $("fb-device")?.value || "Not sure / General";
    const summary = ($("fb-title")?.value || "").trim();
    const details = ($("fb-body")?.value || "").trim();
    if (!summary || !details) return;
    const title = `[${type}] ${summary}`;
    const body = `**Type:** ${type}\n**Device:** ${device}\n\n${details}\n\n---\n_Submitted via the XType website feedback form._`;
    const url =
      `https://github.com/arussellturner/XType/issues/new?labels=${encodeURIComponent("Customer feedback")}` +
      `&title=${encodeURIComponent(title)}&body=${encodeURIComponent(body)}`;
    window.open(url, "_blank", "noopener");
    setBanner("feedback-ok", "Opened a pre-filled GitHub issue tagged 'Customer feedback'. Click 'Submit new issue' on GitHub to send it!");
  });

  function applyHash() {
    const h = location.hash.replace(/^#/, "");
    if (h === "reader") {
      setProduct("reader", false);
    } else if (h === "compatible-keyboards" || h === "keyboards") {
      setSiteView("keyboards", false);
    } else if (h === "more-tools" || h === "tools") {
      setSiteView("tools", false);
    } else if (h === "direct-downloads" || h === "downloads") {
      setSiteView("downloads", false);
    } else if (h === "beta-versions") {
      setSiteView("flasher", false);
      const el = $("beta-versions");
      if (el) {
        el.open = true;
        requestAnimationFrame(() => el.scrollIntoView());
      }
    } else if (SITE_VIEWS.some((v) => v.id === h)) {
      setSiteView(h, false);
    } else {
      setSiteView("flasher", false);
    }
  }

  window.addEventListener("hashchange", applyHash);
  applyHash();
}

// A fault in this page's own code must never pass in silence (it once left the
// page looking busy for good, with nothing said): it is shown, and logged.
function reportPageFault(what) {
  try {
    state.busy = false;
    logLine(`[error] This page ran into a fault: ${what}`);
    showLog();
    setProgress(false);
    setBanner("status-err", `This page ran into a fault (${what}). Reload it and try again; if it happens again, please report it on GitHub.`);
    updateUI();
  } catch (_) {
    // nothing more can be done here
  }
}
window.addEventListener("error", (e) => {
  // Faults of this script only: not of the emulator, or of a browser extension.
  if (e.filename && !/\/app\.js(\?|$)/.test(e.filename)) return;
  reportPageFault(e.message || "unknown error");
});
window.addEventListener("unhandledrejection", (e) => {
  const stack = String(e.reason?.stack || "");
  if (stack && !stack.includes("/app.js")) return;
  reportPageFault(e.reason?.message || String(e.reason));
});

// For the tests (web/test.mjs): the state and the steps, so that connecting
// and flashing can be gone through with a stand-in for the device.
window.__xtypeFlasher = {
  state,
  updateUI,
  runFlashMode,
  runFullBackup,
  loadFlashStats,
  recordFlashStart,
  STATS_DOC_URL,
  STATS_COMMIT_URL,
  DEVICES,
  get celebrations() {
    return celebrations;
  },
};

initEvents();
updateUI();
loadManifest();
loadFlashStats();
