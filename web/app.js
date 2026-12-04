import { ESPLoader, Transport } from "./vendor/esptool-js.bundle.js";
import { md5 } from "./md5.js";
import {
  buildFlashPlan,
  classifyLayout,
  ESP32C3_EXPECTED_FLASH_SIZE,
  parsePartitionTable,
} from "./partitions.js";

const DEVICES = {
  x3: { id: "x3", label: "Xteink X3", chip: "ESP32-C3", hasCrosspointDual: false },
  x4: { id: "x4", label: "Xteink X4", chip: "ESP32-C3", hasCrosspointDual: true },
  x4pro: { id: "x4pro", label: "Xteink X4 Pro", chip: "ESP32-S3", hasCrosspointDual: true },
};

const state = {
  device: "x4",
  mode: "dual",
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
};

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

function formatMB(bytes) {
  return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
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
}

function setProgress(active, label = "", pct = 0, detail = "") {
  const wrap = $("progress-wrap");
  if (!active) {
    wrap.classList.add("hidden");
    return;
  }
  wrap.classList.remove("hidden");
  $("progress-label").textContent = label;
  const clamped = Math.max(0, Math.min(100, Math.round(pct)));
  $("progress-pct").textContent = `${clamped}%`;
  $("progress-fill").style.width = `${clamped}%`;
  $("progress-detail").textContent = detail;
}

function syncModeForDevice() {
  if (state.device === "x3" && state.mode === "dual") {
    state.mode = "x3_stock_dual";
  } else if (state.device !== "x3" && state.mode === "x3_stock_dual") {
    state.mode = "dual";
  }
}

function updateSizes() {
  const devManifest = state.manifest?.devices?.[state.device];
  if (!devManifest?.files) {
    $("dual-size").textContent = "Sizes unavailable until manifest loads";
    $("standalone-size").textContent = "Sizes unavailable until manifest loads";
    return;
  }
  const f = devManifest.files;
  const xtypeSize = state.localXtype ? state.localXtype.bytes.length : f.xtype.size;
  const standaloneTotal = f.bootloader.size + f.partitions_standalone.size + xtypeSize;
  $("standalone-size").textContent = `${DEVICES[state.device].label} download: ${formatMB(standaloneTotal)}`;

  if (state.device === "x3") {
    $("dual-size").textContent = `${DEVICES.x3.label} download: ${formatMB(xtypeSize)} (stock firmware untouched)`;
    return;
  }

  const cpSize = state.localCrosspoint ? state.localCrosspoint.bytes.length : f.crosspoint.size;
  const dualTotal = f.bootloader.size + f.partitions_dual.size + xtypeSize + cpSize;
  $("dual-size").textContent =
    `${DEVICES[state.device].label} download: ${formatMB(dualTotal)} ` +
    `(XType ${formatMB(xtypeSize)} + CrossPoint ${formatMB(cpSize)})`;
}

function safetyAssessment() {
  if (!state.esploader) return { ok: false, text: "Not connected" };
  const expected = DEVICES[state.device];
  if (!state.connectedDeviceId) {
    return {
      ok: false,
      text: `Unsupported chip (${state.connectedChip || "unknown"}) — only X3 / X4 (ESP32-C3) and X4 Pro (ESP32-S3) are supported.`,
    };
  }
  if (state.connectedChip !== expected.chip) {
    return {
      ok: false,
      text: `Device mismatch: connected board is ${DEVICES[state.connectedDeviceId].label} (${state.connectedChip}), but ${expected.label} is selected above.`,
    };
  }
  if (state.flashSize !== ESP32C3_EXPECTED_FLASH_SIZE) {
    return {
      ok: false,
      text: `Unexpected flash size (${state.flashSize || "unknown"}); expected ${ESP32C3_EXPECTED_FLASH_SIZE}.`,
    };
  }
  const layoutId = state.layout?.id;
  if (state.device === "x3" && (layoutId === "dual" || layoutId === "launcher")) {
    return {
      ok: false,
      text: "Device mismatch: partition table matches Xteink X4, but Xteink X3 is selected above.",
    };
  }
  if (state.device === "x4" && layoutId === "stock_x3") {
    return {
      ok: false,
      text: "Device mismatch: partition table matches stock Xteink X3, but Xteink X4 is selected above.",
    };
  }
  if (state.device === "x3" && state.mode === "x3_stock_dual" && layoutId !== "stock_x3") {
    return {
      ok: false,
      text: "Side-by-Side requires the stock X3 two-slot layout — choose XType Only above, or check your device.",
    };
  }
  if (state.connectedChip === "ESP32-C3" && layoutId !== "stock_x3" && layoutId !== "dual" && layoutId !== "launcher") {
    return {
      ok: true,
      text: `Ready — ${expected.label} (${state.connectedChip}, ${state.flashSize} — confirm X3 vs X4 tab above)`,
    };
  }
  return { ok: true, text: `Ready — ${expected.label} (${state.connectedChip}, ${state.flashSize})` };
}

function updateUI() {
  const isX3 = state.device === "x3";
  const isPro = state.device === "x4pro";
  $("tab-x3").classList.toggle("selected", isX3);
  $("tab-x3").setAttribute("aria-selected", String(isX3));
  $("tab-x4").classList.toggle("selected", state.device === "x4");
  $("tab-x4").setAttribute("aria-selected", String(state.device === "x4"));
  $("tab-x4pro").classList.toggle("selected", isPro);
  $("tab-x4pro").setAttribute("aria-selected", String(isPro));
  $("x3-notice").classList.toggle("hidden", !isX3);
  $("x4pro-notice").classList.toggle("hidden", !isPro);

  const dualCard = $("mode-dual");
  dualCard.dataset.mode = isX3 ? "x3_stock_dual" : "dual";
  $("mode-dual-title").textContent = isX3 ? "Side-by-Side with Stock X3" : "Dual Boot: XType + CrossPoint";
  $("mode-dual-badge").textContent = "Recommended";
  $("mode-dual-desc").textContent = isX3
    ? "Writes XType into the second stock slot (ota_1 at 0x780000) and switches otadata to boot XType, leaving the stock X3 firmware untouched in ota_0."
    : "Installs XType and patched CrossPoint Reader side by side. Switch between them from each app's main menu; whichever was selected last boots across sleep and power-off.";
  $("mode-dual-notes").innerHTML = isX3
    ? "<li>Stock X3 firmware in <code>ota_0</code> (<code>0x10000</code>) is left completely intact as a fallback.</li>" +
      "<li>SD card files, Wi-Fi networks, Bluetooth pairings, and NVS are kept.</li>" +
      "<li>Requires a stock X3 two-slot partition table (<code>0x10000</code> / <code>0x780000</code>).</li>"
    : "<li>SD card files, XType settings, Wi-Fi, Bluetooth pairing, and NVS are kept.</li>" +
      "<li>CrossPoint in-app OTA/SD updates are disabled so they cannot overwrite XType.</li>" +
      "<li><strong>Switch to XType</strong> works in all CrossPoint UI themes (list home menus, Cover Grid's <code>XT</code> tab, and Settings).</li>";

  $("mode-dual").classList.toggle("selected", state.mode === "dual" || state.mode === "x3_stock_dual");
  $("mode-standalone").classList.toggle("selected", state.mode === "standalone");

  $("picker-crosspoint").classList.toggle("hidden", isX3);

  for (const el of document.querySelectorAll(".device-tab, .mode-card")) {
    el.disabled = state.busy;
  }

  updateSizes();

  const devLabel = DEVICES[state.device].label;
  $("btn-flash").textContent =
    state.mode === "x3_stock_dual"
      ? `Flash ${devLabel}: Side-by-Side (Stock + XType)`
      : state.mode === "dual"
        ? `Flash ${devLabel}: Dual Boot (XType + CrossPoint)`
        : `Flash ${devLabel}: XType Only`;

  const connected = Boolean(state.esploader);
  const serialSupported = "serial" in navigator;
  $("btn-connect").disabled = state.busy || !serialSupported || connected;
  $("btn-connect-all").disabled = state.busy || !serialSupported || connected;
  $("btn-disconnect").classList.toggle("hidden", !connected);
  $("btn-disconnect").disabled = state.busy;

  const safety = safetyAssessment();
  const manifestReady = Boolean(state.manifest?.devices?.[state.device]);
  const hasLocalForMode = Boolean(state.localXtype && (state.mode !== "dual" || state.localCrosspoint));
  const canFlash = !state.busy && connected && safety.ok && (manifestReady || hasLocalForMode);

  $("btn-flash").disabled = !canFlash;
  $("btn-backup").disabled = state.busy || !connected || !state.connectedDeviceId;
  $("btn-update-xtype").disabled =
    state.busy || !connected || !safety.ok || !manifestReady || !state.layout?.canUpdateXtypeOnly;
  $("btn-force-xtype").disabled =
    state.busy || !connected || !safety.ok || !state.layout?.isDual;

  const hasLocal = Boolean(state.localXtype || state.localCrosspoint);
  $("btn-clear-local").classList.toggle("hidden", !hasLocal);

  const badge = $("connection-badge");
  const info = $("device-info");
  if (!connected) {
    badge.textContent = "Not connected";
    badge.className = "badge";
    info.classList.add("hidden");
  } else {
    badge.textContent = safety.ok ? `${devLabel} connected` : "Check device warning";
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

async function loadImagesForMode(mode) {
  if (mode === "reset_otadata") {
    return { otadataCurrent: state.otadataBytes };
  }

  const devManifest = state.manifest?.devices?.[state.device];
  if (!devManifest?.files && !state.localXtype) {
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

  if (state.localXtype) {
    images.xtype = state.localXtype.bytes;
    logLine(`[local] Using local XType file: ${state.localXtype.name} (${images.xtype.length} bytes)`);
  } else {
    images.xtype = await fetchVerifiedBinary(f.xtype, "XType firmware");
  }

  if (mode === "dual") {
    if (state.localCrosspoint) {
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

async function connectDevice(useFilters) {
  clearFeedback();
  setProgress(true, "Waiting for USB serial permission…", 0, "Select your device in the browser dialog.");
  let port;
  try {
    port = useFilters
      ? await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x303a }] })
      : await navigator.serial.requestPort();
  } catch (err) {
    setProgress(false);
    if (err?.name !== "NotFoundError") {
      setBanner("status-err", err?.message || String(err));
    }
    return;
  }

  state.busy = true;
  updateUI();
  await disconnectDevice();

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
    setProgress(true, "Connecting to bootloader…", 5, "Holding reset lines stable at 115200 baud…");
    const transport = new Transport(port, false);
    const loader = new ESPLoader({
      transport,
      baudrate: 115200,
      romBaudrate: 115200,
      terminal,
    });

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
      } else if (layout.id === "dual" || layout.id === "launcher") {
        state.connectedDeviceId = "x4";
        state.device = "x4";
      } else {
        state.device = state.device === "x3" ? "x3" : "x4";
        state.connectedDeviceId = state.device;
      }
    } else if (chipName === "ESP32-S3") {
      state.connectedDeviceId = "x4pro";
      state.device = "x4pro";
    } else {
      state.connectedDeviceId = null;
    }
    syncModeForDevice();

    logLine(`[info] Detected ${chipDesc} (${chipName}), flash=${flashSize}, layout=${layout.id}`);
    setProgress(false);
  } catch (err) {
    logLine(`[error] ${err?.message || err}`);
    $("log-accordion").open = true;
    await disconnectDevice();
    setProgress(false);
    setBanner(
      "status-err",
      `Could not connect: ${err?.message || err}. Make sure the device is awake and no other serial monitor is open.`
    );
  } finally {
    state.busy = false;
    updateUI();
  }
}

async function runFlashMode(mode) {
  if (!state.esploader) return;
  clearFeedback();
  state.busy = true;
  updateUI();

  try {
    const images = await loadImagesForMode(mode);
    const plan = buildFlashPlan(mode, state.parsedTable, images);
    const totalBytes = plan.reduce((sum, seg) => sum + seg.data.length, 0);
    const segmentStarts = [];
    let acc = 0;
    for (const seg of plan) {
      segmentStarts.push(acc);
      acc += seg.data.length;
    }

    if (plan.length === 0) {
      logLine(`[flash] ${DEVICES[state.device].label} otadata already selects XType; restarting.`);
      setProgress(true, "Restarting device…", 100, "Boot record already selects XType.");
    } else {
      logLine(`[flash] Starting mode=${mode} for ${DEVICES[state.device].label} (${plan.length} region(s), ${totalBytes} bytes)`);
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
          const done = segmentStarts[fileIndex] + written;
          const pct = totalBytes > 0 ? (100 * done) / totalBytes : 100;
          const label = seg ? `Writing ${seg.label}…` : "Writing…";
          const detail = seg
            ? `Region ${fileIndex + 1}/${plan.length} at 0x${seg.address.toString(16)} (${formatMB(written)} / ${formatMB(fileTotal)})`
            : "";
          setProgress(true, label, pct, detail);
        },
      });

      setProgress(true, "Restarting device…", 100, "All MD5 flash checksums verified.");
    }
    await state.esploader.after("hard_reset");
    await disconnectDevice();
    setProgress(false);

    if (mode === "x3_stock_dual") {
      setBanner(
        "status-ok",
        "Done! XType is installed in ota_1 alongside your stock Xteink X3 firmware in ota_0 and is restarting into XType."
      );
    } else if (mode === "dual") {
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
  } catch (err) {
    logLine(`[error] ${err?.message || err}`);
    $("log-accordion").open = true;
    setProgress(false);
    setBanner("status-err", `Flashing failed: ${err?.message || err}`);
  } finally {
    state.busy = false;
    updateUI();
  }
}

async function runFullBackup() {
  if (!state.esploader) return;
  clearFeedback();
  state.busy = true;
  updateUI();

  const totalSize = 16 * 1024 * 1024;
  try {
    setProgress(true, "Reading 16 MB flash backup…", 0, "Do not unplug USB while reading.");
    const data = await state.esploader.readFlash(0, totalSize, (_pkt, received, size) => {
      const pct = (100 * received) / size;
      setProgress(true, "Reading 16 MB flash backup…", pct, `${formatMB(received)} / ${formatMB(size)}`);
    });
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
    $("log-accordion").open = true;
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
    $("build-badge").textContent = `Build ${state.manifest.commit || state.manifest.version || "ready"}`;
    setBanner("manifest-error", "");
  } catch (err) {
    $("build-badge").textContent = "Manifest unavailable";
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
    if (state.connectedChip === "ESP32-C3") state.connectedDeviceId = "x3";
    syncModeForDevice();
    updateUI();
  });
  $("tab-x4").addEventListener("click", () => {
    if (state.busy) return;
    state.device = "x4";
    if (state.connectedChip === "ESP32-C3") state.connectedDeviceId = "x4";
    syncModeForDevice();
    updateUI();
  });
  $("tab-x4pro").addEventListener("click", () => {
    if (state.busy) return;
    state.device = "x4pro";
    syncModeForDevice();
    updateUI();
  });

  $("mode-dual").addEventListener("click", () => {
    if (state.busy) return;
    state.mode = state.device === "x3" ? "x3_stock_dual" : "dual";
    updateUI();
  });
  $("mode-standalone").addEventListener("click", () => {
    if (state.busy) return;
    state.mode = "standalone";
    updateUI();
  });

  $("btn-connect").addEventListener("click", () => connectDevice(true));
  $("btn-connect-all").addEventListener("click", () => connectDevice(false));
  $("btn-disconnect").addEventListener("click", async () => {
    await disconnectDevice();
    clearFeedback();
  });

  $("btn-flash").addEventListener("click", () => runFlashMode(state.mode));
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

  function setSiteView(view, updateHash) {
    const isEmu = view === "emulator";
    $("nav-flasher").classList.toggle("selected", !isEmu);
    $("nav-flasher").setAttribute("aria-selected", String(!isEmu));
    $("nav-emulator").classList.toggle("selected", isEmu);
    $("nav-emulator").setAttribute("aria-selected", String(isEmu));
    $("view-flasher").classList.toggle("hidden", isEmu);
    $("view-emulator").classList.toggle("hidden", !isEmu);
    document.querySelector(".page")?.classList.toggle("emu-wide", isEmu);
    if (updateHash) {
      const targetHash = isEmu ? "#emulator" : "#flasher";
      if (location.hash !== targetHash) history.replaceState(null, "", targetHash);
    }
    window.dispatchEvent(new CustomEvent("xtype-view-change", { detail: { view } }));
  }

  $("nav-flasher").addEventListener("click", () => setSiteView("flasher", true));
  $("nav-emulator").addEventListener("click", () => setSiteView("emulator", true));
  window.addEventListener("hashchange", () => {
    setSiteView(location.hash === "#emulator" ? "emulator" : "flasher", false);
  });

  if (location.hash === "#emulator") {
    setSiteView("emulator", false);
  }
}

initEvents();
updateUI();
loadManifest();
