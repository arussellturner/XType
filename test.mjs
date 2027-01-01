import test from "node:test";
import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { ESPLoader, Transport } from "./vendor/esptool-js.bundle.js";
import { md5 } from "./md5.js";
import {
  APP_SLOT_BYTES,
  X3_STOCK_SLOT_BYTES,
  buildFlashPlan,
  buildOta1BootRecord,
  classifyLayout,
  crc32,
  dualBootBlankSegment,
  parsePartitionTable,
  validateAppImage,
  validateBootloaderImage,
} from "./partitions.js";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const FIRMWARE_DIR = path.join(__dirname, "firmware");

function makeTable(entries) {
  const buf = new Uint8Array(0xc00).fill(0xff);
  const view = new DataView(buf.buffer);
  const enc = new TextEncoder();
  entries.forEach((e, idx) => {
    const off = idx * 32;
    buf[off] = 0xaa;
    buf[off + 1] = 0x50;
    buf[off + 2] = e.type;
    buf[off + 3] = e.subtype;
    view.setUint32(off + 4, e.offset, true);
    view.setUint32(off + 8, e.size, true);
    buf.set(enc.encode(e.label).subarray(0, 16), off + 12);
  });
  return buf;
}

function makeFakeApp(size = 64, magic0 = 0xe9, desc = 0xabcd5432) {
  const buf = new Uint8Array(size);
  buf[0] = magic0;
  new DataView(buf.buffer).setUint32(32, desc, true);
  return buf;
}

test("md5 matches node:crypto across block boundaries", () => {
  const cases = [
    new Uint8Array(0),
    new TextEncoder().encode("abc"),
    new TextEncoder().encode("message digest"),
    new Uint8Array(55).fill(0x61),
    new Uint8Array(56).fill(0x62),
    new Uint8Array(63).fill(0x63),
    new Uint8Array(64).fill(0x64),
    new Uint8Array(65).fill(0x65),
    new Uint8Array(crypto.randomBytes(65537)),
  ];
  for (const input of cases) {
    const expected = crypto.createHash("md5").update(input).digest("hex");
    assert.equal(md5(input), expected, `mismatch for len=${input.length}`);
  }
});

test("parsePartitionTable and classifyLayout handle compiled tables & synthetic layouts", () => {
  const standaloneBytes = new Uint8Array(fs.readFileSync(path.join(FIRMWARE_DIR, "partitions_standalone.bin")));
  const standaloneParsed = parsePartitionTable(standaloneBytes);
  const standaloneLayout = classifyLayout(standaloneParsed);
  assert.equal(standaloneLayout.id, "standalone");
  assert.equal(standaloneLayout.canUpdateXtypeOnly, true);
  assert.equal(standaloneLayout.xtypeUpdateOffset, 0x10000);
  assert.equal(standaloneLayout.nvsPreserved5Pages, false);
  assert.equal(standaloneLayout.isDual, false);
  assert.deepEqual(
    { address: dualBootBlankSegment(standaloneParsed).address, size: dualBootBlankSegment(standaloneParsed).size },
    { address: 0xd000, size: 0x3000 }
  );

  const dualBytes = new Uint8Array(fs.readFileSync(path.join(FIRMWARE_DIR, "partitions_dual.bin")));
  const dualParsed = parsePartitionTable(dualBytes);
  const dualLayout = classifyLayout(dualParsed);
  assert.equal(dualLayout.id, "dual");
  assert.equal(dualLayout.canUpdateXtypeOnly, true);
  assert.equal(dualLayout.xtypeUpdateOffset, 0x10000);
  assert.equal(dualLayout.nvsPreserved5Pages, true);
  assert.equal(dualLayout.isDual, true);
  assert.deepEqual(
    { address: dualBootBlankSegment(dualParsed).address, size: dualBootBlankSegment(dualParsed).size },
    { address: 0xe000, size: 0x2000 }
  );

  const launcherTable = makeTable([
    { label: "nvs", type: 1, subtype: 0x02, offset: 0x9000, size: 0x4000 },
    { label: "test", type: 0, subtype: 0x20, offset: 0x10000, size: 0x100000 },
    { label: "app0", type: 0, subtype: 0x10, offset: 0x650000, size: 0x640000 },
  ]);
  const launcherParsed = parsePartitionTable(launcherTable);
  const launcherLayout = classifyLayout(launcherParsed);
  assert.equal(launcherLayout.id, "launcher");
  assert.equal(launcherLayout.canUpdateXtypeOnly, true);
  assert.equal(launcherLayout.xtypeUpdateOffset, 0x650000);
  assert.equal(dualBootBlankSegment(launcherParsed).address, 0xd000);

  const stockX4ProTable = makeTable([
    { label: "nvs", type: 1, subtype: 0x02, offset: 0x9000, size: 0x5000 },
    { label: "otadata", type: 1, subtype: 0x00, offset: 0xe000, size: 0x2000 },
    { label: "app0", type: 0, subtype: 0x10, offset: 0x10000, size: 0x7e0000 },
    { label: "app1", type: 0, subtype: 0x11, offset: 0x7f0000, size: 0x7e0000 },
  ]);
  const proParsed = parsePartitionTable(stockX4ProTable);
  const proLayout = classifyLayout(proParsed);
  assert.equal(proLayout.id, "stock_x4pro");
  assert.equal(proLayout.canUpdateXtypeOnly, false);
  assert.equal(proLayout.nvsPreserved5Pages, true);
  assert.deepEqual(
    { address: dualBootBlankSegment(proParsed).address, size: dualBootBlankSegment(proParsed).size },
    { address: 0xe000, size: 0x2000 }
  );

  const emptyParsed = parsePartitionTable(new Uint8Array(64).fill(0xff));
  assert.equal(classifyLayout(emptyParsed).id, "unknown");

  const stockX3Table = makeTable([
    { label: "nvs", type: 1, subtype: 0x02, offset: 0x9000, size: 0x5000 },
    { label: "otadata", type: 1, subtype: 0x00, offset: 0xe000, size: 0x2000 },
    { label: "app0", type: 0, subtype: 0x10, offset: 0x10000, size: 0x770000 },
    { label: "app1", type: 0, subtype: 0x11, offset: 0x780000, size: 0x770000 },
  ]);
  const x3Parsed = parsePartitionTable(stockX3Table);
  const x3Layout = classifyLayout(x3Parsed);
  assert.equal(x3Layout.id, "stock_x3");
  assert.equal(x3Layout.canUpdateXtypeOnly, true);
  assert.equal(x3Layout.xtypeUpdateOffset, 0x780000);
  assert.equal(x3Layout.xtypeSlotSize, X3_STOCK_SLOT_BYTES);
  assert.equal(x3Layout.isDual, true);
});

test("crc32 & buildOta1BootRecord match ESP-IDF otadata selection for stock X3", () => {
  const mkRec = (seq, state = 0xffffffff) => {
    const rec = new Uint8Array(32).fill(0xff);
    const view = new DataView(rec.buffer);
    view.setUint32(0, seq, true);
    view.setUint32(24, state, true);
    view.setUint32(28, crc32(rec.subarray(0, 4), 0xffffffff), true);
    return rec;
  };
  assert.equal(crc32(new TextEncoder().encode("123456789")), 0xcbf43926);

  const blank = new Uint8Array(0x2000).fill(0xff);
  const fromBlank = buildOta1BootRecord(blank);
  assert.equal(fromBlank.skip, false);
  assert.equal(fromBlank.address, 0xe000);
  assert.equal(fromBlank.seq, 2);

  // Active ota_0 (seq=1) in sector 0 -> writes seq=2 into inactive sector 1 (0xf000)
  const ota0Sec0 = new Uint8Array(0x2000).fill(0xff);
  ota0Sec0.set(mkRec(1), 0x0000);
  const fromOta0Sec0 = buildOta1BootRecord(ota0Sec0);
  assert.equal(fromOta0Sec0.skip, false);
  assert.equal(fromOta0Sec0.address, 0xf000);
  assert.equal(fromOta0Sec0.seq, 2);

  // Active ota_1 (seq=2) -> skip
  const ota1Active = new Uint8Array(0x2000).fill(0xff);
  ota1Active.set(mkRec(1), 0x0000);
  ota1Active.set(mkRec(2), 0x1000);
  const fromOta1 = buildOta1BootRecord(ota1Active);
  assert.equal(fromOta1.skip, true);
  assert.equal(fromOta1.activeSeq, 2);

  // Active ota_0 (seq=3) in sector 1 -> writes seq=4 into inactive sector 0 (0xe000)
  const ota0Sec1 = new Uint8Array(0x2000).fill(0xff);
  ota0Sec1.set(mkRec(2), 0x0000);
  ota0Sec1.set(mkRec(3), 0x1000);
  const fromOta0Sec1 = buildOta1BootRecord(ota0Sec1);
  assert.equal(fromOta0Sec1.skip, false);
  assert.equal(fromOta0Sec1.address, 0xe000);
  assert.equal(fromOta0Sec1.seq, 4);

  const stockX3Parsed = parsePartitionTable(
    makeTable([
      { label: "nvs", type: 1, subtype: 0x02, offset: 0x9000, size: 0x5000 },
      { label: "otadata", type: 1, subtype: 0x00, offset: 0xe000, size: 0x2000 },
      { label: "app0", type: 0, subtype: 0x10, offset: 0x10000, size: 0x770000 },
      { label: "app1", type: 0, subtype: 0x11, offset: 0x780000, size: 0x770000 },
    ])
  );
  const x3App = makeFakeApp();
  const x3DualPlan = buildFlashPlan("x3_stock_dual", stockX3Parsed, { xtype: x3App, otadataCurrent: ota0Sec0 });
  assert.deepEqual(
    x3DualPlan.map((s) => [s.address, s.data.length]),
    [
      [0x780000, x3App.length],
      [0xf000, 32],
    ]
  );
  const x3UpdatePlan = buildFlashPlan("update_xtype", stockX3Parsed, { xtype: x3App });
  assert.deepEqual(
    x3UpdatePlan.map((s) => s.address),
    [0x780000]
  );
  const x3ResetSkip = buildFlashPlan("reset_otadata", stockX3Parsed, { otadataCurrent: ota1Active });
  assert.equal(x3ResetSkip.length, 0);
  const x3ResetWrite = buildFlashPlan("reset_otadata", stockX3Parsed, { otadataCurrent: ota0Sec0 });
  assert.deepEqual(
    x3ResetWrite.map((s) => [s.address, s.data.length]),
    [[0xf000, 32]]
  );
});

test("validateAppImage & buildFlashPlan enforce safety rules", () => {
  assert.throws(() => validateAppImage(makeFakeApp(64, 0x00, 0xabcd5432)), /0xE9/);
  assert.throws(() => validateAppImage(makeFakeApp(64, 0xe9, 0x12345678)), /0xABCD5432/);
  assert.throws(() => validateAppImage(makeFakeApp(APP_SLOT_BYTES + 1)), /exceeding/);
  assert.throws(() => validateBootloaderImage(new Uint8Array(0x8001).fill(0xe9)), /0x8000/);

  const images = {
    bootloader: new Uint8Array(fs.readFileSync(path.join(FIRMWARE_DIR, "x4/bootloader.bin"))),
    partitionsStandalone: new Uint8Array(fs.readFileSync(path.join(FIRMWARE_DIR, "partitions_standalone.bin"))),
    partitionsDual: new Uint8Array(fs.readFileSync(path.join(FIRMWARE_DIR, "partitions_dual.bin"))),
    xtype: makeFakeApp(),
    crosspoint: makeFakeApp(),
  };

  const standaloneParsed = parsePartitionTable(images.partitionsStandalone);
  const dualParsed = parsePartitionTable(images.partitionsDual);

  const dualFromStandalone = buildFlashPlan("dual", standaloneParsed, images);
  assert.deepEqual(
    dualFromStandalone.map((s) => [s.address, s.data.length]),
    [
      [0x0, images.bootloader.length],
      [0x8000, images.partitionsStandalone.length],
      [0xd000, 0x3000],
      [0x10000, images.xtype.length],
      [0x650000, images.crosspoint.length],
    ]
  );

  const stockX3Parsed = parsePartitionTable(
    makeTable([
      { label: "nvs", type: 1, subtype: 0x02, offset: 0x9000, size: 0x5000 },
      { label: "otadata", type: 1, subtype: 0x00, offset: 0xe000, size: 0x2000 },
      { label: "app0", type: 0, subtype: 0x10, offset: 0x10000, size: 0x770000 },
      { label: "app1", type: 0, subtype: 0x11, offset: 0x780000, size: 0x770000 },
    ])
  );
  const dualFromStockX3 = buildFlashPlan("dual", stockX3Parsed, images);
  assert.deepEqual(
    dualFromStockX3.map((s) => [s.address, s.data.length]),
    [
      [0x0, images.bootloader.length],
      [0x8000, images.partitionsDual.length],
      [0xe000, 0x2000],
      [0x10000, images.xtype.length],
      [0x650000, images.crosspoint.length],
    ]
  );

  const dualFromDual = buildFlashPlan("dual", dualParsed, images);
  assert.equal(dualFromDual[2].address, 0xe000);
  assert.equal(dualFromDual[2].data.length, 0x2000);

  const standalonePlan = buildFlashPlan("standalone", dualParsed, images);
  assert.deepEqual(
    standalonePlan.map((s) => s.address),
    [0x0, 0x8000, 0x10000]
  );

  assert.throws(() => buildFlashPlan("update_xtype", parsePartitionTable(new Uint8Array(32).fill(0xff)), images));
  assert.throws(() => buildFlashPlan("reset_otadata", standaloneParsed, images));
  const resetPlan = buildFlashPlan("reset_otadata", dualParsed, images);
  assert.equal(resetPlan[0].address, 0xe000);
  assert.equal(resetPlan[0].data.length, 0x2000);
});

test("manifest.json entries exist and match SHA-256 and image headers for x3, x4, x4c, and x4pro", () => {
  const manifest = JSON.parse(fs.readFileSync(path.join(FIRMWARE_DIR, "manifest.json"), "utf8"));
  // The date of the release, and a counter after it for a later release that day.
  assert.match(manifest.version || "", /^v\d{4}\.\d{2}\.\d{2}(\.\d+)?$/, "missing top-level calver version");
  assert.match(manifest.updatedDate || "", /^\d{4}-\d{2}-\d{2}$/, "missing top-level updatedDate");
  for (const devId of ["x3", "x4", "x4c", "x4pro"]) {
    const dev = manifest.devices[devId];
    assert.ok(dev, `missing device ${devId}`);
    assert.ok(dev.version && dev.version.length > 0, `${devId} missing version`);
    assert.match(dev.updatedDate || "", /^\d{4}-\d{2}-\d{2}$/, `${devId} missing updatedDate`);
    assert.ok(dev.crosspointVersion && dev.crosspointVersion.length > 0, `${devId} missing crosspointVersion`);
    assert.match(dev.crosspointUpdatedDate || "", /^\d{4}-\d{2}-\d{2}$/, `${devId} missing crosspointUpdatedDate`);
    for (const reqKey of ["bootloader", "partitions_standalone", "partitions_dual", "xtype", "crosspoint"]) {
      assert.ok(dev.files[reqKey], `${devId} missing ${reqKey}`);
    }
    for (const [key, info] of Object.entries(dev.files)) {
      const full = path.join(__dirname, info.path);
      const data = new Uint8Array(fs.readFileSync(full));
      assert.equal(data.length, info.size, `${devId}.${key} size mismatch`);
      const sha = crypto.createHash("sha256").update(data).digest("hex");
      assert.equal(sha, info.sha256, `${devId}.${key} sha256 mismatch`);
      assert.ok(info.version && info.version.length > 0, `${devId}.${key} missing version`);
      assert.match(info.updatedDate || "", /^\d{4}-\d{2}-\d{2}$/, `${devId}.${key} missing updatedDate`);
      assert.ok(info.updatedAt && info.updatedAt.length > 0, `${devId}.${key} missing updatedAt`);
      if (key === "bootloader") validateBootloaderImage(data);
      if (key === "xtype" || key === "crosspoint") validateAppImage(data, APP_SLOT_BYTES, `${devId}.${key}`);
    }
  }
});

test("index.html direct-download .bin links exist and match manifest.json", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  assert.ok(html.includes("XTEINK X4 v1 (USB-C)"), "missing XTEINK X4 v1 (USB-C) label in web/index.html");
  assert.ok(html.includes('XTEINK X4 v2 ("Classic")'), 'missing XTEINK X4 v2 ("Classic") label in web/index.html');
  assert.ok(html.includes('id="tab-x4c"'), "missing #tab-x4c device tab in web/index.html");
  assert.ok(html.includes('id="emu-tab-x4c"'), "missing #emu-tab-x4c emulator tab in web/index.html");
  for (const id of ["dual-versions", "standalone-versions"]) {
    assert.ok(html.includes(`id="${id}"`), `missing #${id} version element in web/index.html`);
  }
  const startIdx = html.indexOf('id="direct-downloads"');
  assert.ok(startIdx >= 0, "missing #direct-downloads panel in web/index.html");
  const endIdx = html.indexOf('id="view-emulator"', startIdx);
  assert.ok(endIdx > startIdx, "missing #view-emulator after #direct-downloads");
  const sectionHtml = html.slice(startIdx, endIdx);

  const manifest = JSON.parse(fs.readFileSync(path.join(FIRMWARE_DIR, "manifest.json"), "utf8"));

  const hrefRe = /<a\b[^>]*href="\.\/(firmware\/[^"]+\.bin)"[^>]*>/g;
  const hrefs = [];
  for (const m of sectionHtml.matchAll(hrefRe)) {
    hrefs.push(m[1]);
  }
  assert.ok(hrefs.length >= 13, `expected at least 13 .bin download links, got ${hrefs.length}`);

  for (const relPath of hrefs) {
    const full = path.join(__dirname, relPath);
    assert.ok(fs.existsSync(full), `direct download target missing: ${relPath}`);
    assert.ok(fs.statSync(full).size > 0, `direct download target empty: ${relPath}`);
  }

  const cardRe = /<article\b[^>]*data-dl-device="([^"]+)"[^>]*data-dl-key="([^"]+)"[^>]*>[\s\S]*?<\/article>/g;
  const cards = [...sectionHtml.matchAll(cardRe)];
  assert.ok(cards.length >= 13, `expected at least 13 download cards with manifest keys, got ${cards.length}`);

  for (const m of cards) {
    const devId = m[1];
    const key = m[2];
    const entry = manifest.devices?.[devId]?.files?.[key];
    assert.ok(entry, `manifest missing devices.${devId}.files.${key}`);
    const linkMatch = /href="\.\/(firmware\/[^"]+\.bin)"/.exec(m[0]);
    assert.ok(linkMatch, `card ${devId}.${key} missing .bin href`);
    assert.equal(linkMatch[1], entry.path, `card ${devId}.${key} href mismatch`);
  }
});

function slipEncode(payload) {
  const out = [0xc0];
  for (let i = 0; i < payload.length; i++) {
    const b = payload[i];
    if (b === 0xc0) out.push(0xdb, 0xdc);
    else if (b === 0xdb) out.push(0xdb, 0xdd);
    else out.push(b);
  }
  out.push(0xc0);
  return new Uint8Array(out);
}

function makeSlipDecoder(onFrame) {
  let frame = null;
  let escaping = false;
  return (chunk) => {
    for (let i = 0; i < chunk.length; i++) {
      const b = chunk[i];
      if (frame === null) {
        if (b === 0xc0) frame = [];
      } else if (escaping) {
        escaping = false;
        if (b === 0xdc) frame.push(0xc0);
        else if (b === 0xdd) frame.push(0xdb);
      } else if (b === 0xdb) {
        escaping = true;
      } else if (b === 0xc0) {
        onFrame(new Uint8Array(frame));
        frame = null;
      } else {
        frame.push(b);
      }
    }
  };
}

function createMockStubPort(flash, opts = {}) {
  let rxController = null;
  let closed = false;
  let activeRead = null;
  const readCmdCalls = [];
  const acks = [];
  const state = { openOptions: null, open: false, corruptDigest: Boolean(opts.corruptDigest) };

  function pushUsbFrames(rawBytes) {
    for (let off = 0; off < rawBytes.length; off += 64) {
      const slice = rawBytes.subarray(off, Math.min(rawBytes.length, off + 64));
      if (!closed && rxController) rxController.enqueue(slice);
    }
  }

  function startReadTransfer(offset, size, blockSize, maxInFlight) {
    const target = flash.subarray(offset, offset + size);
    const respHdr = new Uint8Array(10);
    respHdr[0] = 0x01;
    respHdr[1] = 0xd2;
    respHdr[2] = 0x02;
    activeRead = {
      offset,
      size,
      blockSize,
      maxInFlight,
      target,
      sent: 0,
      acked: 0,
      digestSent: false,
    };
    pushUsbFrames(slipEncode(respHdr));
    pumpReadTransfer();
  }

  function pumpReadTransfer() {
    if (!activeRead) return;
    while (activeRead.sent < activeRead.size && activeRead.sent - activeRead.acked < activeRead.maxInFlight * activeRead.blockSize) {
      const len = Math.min(activeRead.blockSize, activeRead.size - activeRead.sent);
      const pkt = activeRead.target.subarray(activeRead.sent, activeRead.sent + len);
      activeRead.sent += len;
      pushUsbFrames(slipEncode(pkt));
    }
    if (!activeRead.digestSent && activeRead.acked >= activeRead.size) {
      activeRead.digestSent = true;
      const digest = new Uint8Array(crypto.createHash("md5").update(activeRead.target).digest());
      if (state.corruptDigest) digest[0] ^= 0xff;
      pushUsbFrames(slipEncode(digest));
      activeRead = null;
    }
  }

  const decodeHostFrame = makeSlipDecoder((frame) => {
    if (activeRead && frame.length === 4) {
      const ack = new DataView(frame.buffer, frame.byteOffset, frame.byteLength).getUint32(0, true);
      acks.push(ack);
      activeRead.acked = ack;
      pumpReadTransfer();
      return;
    }
    if (frame.length >= 24 && frame[0] === 0x00 && frame[1] === 0xd2) {
      const dv = new DataView(frame.buffer, frame.byteOffset, frame.byteLength);
      const offset = dv.getUint32(8, true);
      const size = dv.getUint32(12, true);
      const blockSize = dv.getUint32(16, true);
      const maxInFlight = dv.getUint32(20, true);
      readCmdCalls.push({ offset, size, blockSize, maxInFlight });
      setTimeout(() => startReadTransfer(offset, size, blockSize, maxInFlight), 2);
    }
  });

  const readable = new ReadableStream({
    start(controller) {
      rxController = controller;
    },
    cancel() {
      closed = true;
    },
  });

  const writable = new WritableStream({
    write(chunk) {
      decodeHostFrame(chunk);
    },
  });

  const port = {
    getInfo: () => ({ usbVendorId: 0x303a, usbProductId: 0x1001 }),
    async open(options) {
      state.openOptions = options;
      state.open = true;
    },
    async close() {
      closed = true;
      state.open = false;
      try {
        rxController?.close();
      } catch (_) {
        // already closed/cancelled
      }
    },
    async setSignals() {},
    readable,
    writable,
  };

  return { port, state, readCmdCalls, acks };
}

test("esptool-js Transport + ESPLoader.readFlash uses 64 KiB buffer, maxInFlight=4, ACKs, and MD5 digest", async () => {
  const flash = new Uint8Array(0x14000).fill(0xff);
  for (let i = 0; i < flash.length; i++) {
    flash[i] = i % 251;
  }
  // Inject raw SLIP control bytes (0xC0, 0xDB) inside read regions across 64-byte USB chunks
  flash.set([0xc0, 0xdb, 0xdc, 0xdd, 0xc0, 0xdb], 0x803e);
  flash.set([0xc0, 0xdb, 0xaa, 0x50, 0xc0], 0xeffe);

  const mock = createMockStubPort(flash);
  const transport = new Transport(mock.port, false);
  const terminal = { clean() {}, writeLine() {}, write() {} };
  const loader = new ESPLoader({ transport, baudrate: 115200, romBaudrate: 115200, terminal });
  loader.FLASH_READ_TIMEOUT = 2000;

  await transport.connect(115200);
  void transport.readLoop();

  try {
    assert.equal(mock.state.openOptions.bufferSize, 65536);

    const tableBytes = await loader.readFlash(0x8000, 0xc00);
    assert.deepEqual(tableBytes, flash.subarray(0x8000, 0x8000 + 0xc00));
    assert.equal(transport.inWaiting(), 0);
    assert.deepEqual(mock.readCmdCalls[0], {
      offset: 0x8000,
      size: 0xc00,
      blockSize: 4096,
      maxInFlight: 4,
    });
    assert.deepEqual(mock.acks, [0xc00]);

    const otadataBytes = await loader.readFlash(0xe000, 0x2000);
    assert.deepEqual(otadataBytes, flash.subarray(0xe000, 0xe000 + 0x2000));
    assert.equal(transport.inWaiting(), 0);
    assert.deepEqual(mock.acks, [0xc00, 0x1000, 0x2000]);

    mock.state.corruptDigest = true;
    await assert.rejects(() => loader.readFlash(0x8000, 0xc00), /Digest mismatch/);
  } finally {
    await transport.disconnect();
  }
});

test("index.html lists compatible keyboards with a source for each", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const start = html.indexOf('id="compatible-keyboards"');
  assert.ok(start >= 0, "missing #compatible-keyboards section in web/index.html");
  assert.ok(html.includes('href="#compatible-keyboards"'), "missing a link to #compatible-keyboards");
  const section = html.slice(start, html.indexOf("</details>", start));
  assert.ok(/Bluetooth Low Energy \(BLE\)/.test(section), "the section must say that only BLE keyboards pair");

  const items = [...section.matchAll(/<li class="kb-item">[\s\S]*?<\/li>/g)].map((m) => m[0]);
  assert.ok(items.length >= 2, `expected a list of keyboards, got ${items.length}`);
  const tested = items.filter((item) => item.includes("Fully tested"));
  assert.equal(tested.length, 1, "exactly one keyboard carries the Fully tested badge");
  assert.ok(tested[0].includes("Logitech Pebble Keys 2 K380s"), "Fully tested belongs to the Pebble Keys 2 K380s");
  assert.ok(!tested[0].includes("reddit.com"), "the tested keyboard does not rest on a Reddit report");
  for (const item of items.filter((entry) => !entry.includes("Fully tested"))) {
    // A keyboard nobody here has tried must say whose word it is, and where.
    assert.ok(item.includes("According to Reddit"), `keyboard without a status badge: ${item.slice(0, 120)}`);
    const links = [...item.matchAll(/href="(https:\/\/www\.reddit\.com\/r\/[^"]+\/comments\/[^"]+)"/g)];
    assert.equal(links.length, 1, `keyboard without a link to its Reddit post: ${item.slice(0, 120)}`);
  }
});

test("index.html says what is new in each version, in a few plain points, newest first", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const start = html.indexOf('id="whats-new"');
  assert.ok(start >= 0, "missing #whats-new section in web/index.html");
  assert.ok(html.includes('id="nav-whats-new"'), "missing #nav-whats-new tab button");
  const section = html.slice(start, html.indexOf("</section>", start));
  const plain = (t) => t.replace(/<[^>]+>/g, "").replace(/&[a-z]+;/g, " ").replace(/\s+/g, " ").trim();
  const versions = section.split('<div class="news-version">').slice(1);
  assert.ok(versions.length >= 3, `the earlier versions are listed too, not just ${versions.length}`);
  for (const block of versions) {
    const title = plain(/<h3 class="news-title">([\s\S]*?)<\/h3>/.exec(block)?.[1] || "");
    assert.ok(title.length > 0, "a version without a title");
    const points = [...block.matchAll(/<li>[\s\S]*?<\/li>/g)].map((m) => plain(m[0]));
    assert.ok(points.length >= 1 && points.length <= 8, `${title}: a handful of points, not ${points.length}`);
    for (const point of points) {
      assert.ok(point.length <= 260, `${title}: too long to be simple: ${point.slice(0, 60)}...`);
      // Plain words: nothing a reader would have to look up.
      assert.doesNotMatch(point, /\b(firmware|HTTP|RTF|API|BLE|SSID|dBm|endpoint|ESP32|OAuth|Markdown|WASM|emulator|binary)\b/i, `${title}: jargon in: ${point.slice(0, 60)}...`);
    }
  }
  // Newest first: the dates in the titles never go up.
  const months = {
    January: 1, February: 2, March: 3, April: 4, May: 5, June: 6,
    July: 7, August: 8, September: 9, October: 10, November: 11, December: 12,
  };
  const dates = versions.map((block) => {
    const m = /(January|February|March|April|May|June|July|August|September|October|November|December) (\d+)(?:[^,]*)?, (\d{4})/.exec(plain(block.slice(0, block.indexOf("</h3>"))));
    assert.ok(m, "a version title without a date");
    return Number(m[3]) * 10000 + months[m[1]] * 100 + Number(m[2]);
  });
  for (let i = 1; i < dates.length; i++) assert.ok(dates[i] <= dates[i - 1], "versions are not newest first");
  // The first is the one being published.
  const named = /Version (v\d{4}\.\d{2}\.\d{2}(?:\.\d+)?)/.exec(versions[0]);
  assert.ok(named, "the newest entry names its version");
  const manifestPath = path.join(__dirname, "firmware", "manifest.json");
  if (fs.existsSync(manifestPath)) {
    const manifest = JSON.parse(fs.readFileSync(manifestPath, "utf8"));
    assert.equal(named[1], manifest.version, "What's new starts with a version other than the one in the manifest");
  }
});

test("top navigation has Install XType, See XType online, Compatible keyboards, What's new, Give me feedback, and footer links Specialty tools & Direct downloads", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  for (const [id, label] of [
    ["nav-flasher", "Install XType"],
    ["nav-emulator", "See XType online"],
    ["nav-keyboards", "Compatible keyboards"],
    ["nav-whats-new", "What&rsquo;s new"],
    ["nav-feedback", "Give me feedback"],
  ]) {
    const idx = html.indexOf(`id="${id}"`);
    assert.ok(idx >= 0, `missing nav tab #${id}`);
    assert.ok(html.slice(idx, idx + 120).includes(label), `#${id} should say ${label}`);
  }
  for (const viewId of ["view-flasher", "view-emulator", "view-keyboards", "view-whats-new", "view-feedback", "view-tools", "view-downloads", "view-reader"]) {
    assert.ok(html.includes(`id="${viewId}"`), `missing view #${viewId}`);
  }
  assert.ok(html.includes('href="#tools"') && html.includes('href="#downloads"'), "missing footer links for Specialty tools and Direct downloads");
  assert.ok(!html.includes('id="btn-emu-download-rtf"'), "Download .rtf button should be removed from emulator");
});

test("an image released in the latest release carries that release's version", () => {
  const manifestPath = path.join(__dirname, "firmware", "manifest.json");
  if (!fs.existsSync(manifestPath)) return; // no bundle built here
  const manifest = JSON.parse(fs.readFileSync(manifestPath, "utf8"));
  for (const [id, dev] of Object.entries(manifest.devices)) {
    const image = dev.files.xtype;
    assert.equal(dev.version, image.version, `${id}: the device's version is its XType image's`);
    if (image.updatedDate !== manifest.updatedDate) continue; // from an earlier release
    assert.equal(image.version.replace(/-beta$/, ""), manifest.version, `${id}: released in ${manifest.version} but labelled ${image.version}`);
  }
});

test("the support bar sits in the footer area below a hairline and above the footer links", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const wrap = html.indexOf('class="footer-wrap"');
  const bar = html.indexOf('class="support-bar"');
  const footer = html.indexOf('<footer class="footer">');
  assert.ok(wrap >= 0 && bar > wrap && footer > bar, "support bar sits inside .footer-wrap above <footer>");
  assert.equal(html.split('class="support-bar"').length - 1, 1, "one support bar, not two");
  const css = fs.readFileSync(path.join(__dirname, "style.css"), "utf8");
  assert.match(css, /\.footer-wrap \{[^}]*border-top: 1px solid var\(--rule\);/);
});

test("device cards stay clean with just device names and no pre-selected green state on initial load", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  for (const id of ["tab-x3", "tab-x4", "tab-x4c", "tab-x4pro"]) {
    const m = new RegExp(`<button[^>]*id="${id}"[^>]*>`).exec(html);
    assert.ok(m, `missing #${id}`);
    assert.doesNotMatch(m[0], /class="[^"]*\bselected\b/, `#${id} should not start pre-selected`);
  }
  for (const id of ["mode-dual", "mode-standalone"]) {
    const m = new RegExp(`<button[^>]*id="${id}"[^>]*>`).exec(html);
    assert.ok(m, `missing #${id}`);
    assert.doesNotMatch(m[0], /class="[^"]*\bselected\b/, `#${id} should not start pre-selected`);
  }
});

test("the flash button names the device and the setup chosen, underlined on the button", () => {
  const app = fs.readFileSync(path.join(__dirname, "app.js"), "utf8");
  for (const name of ['short: "X3"', 'short: "X4 v1 (USB-C)"', `short: 'X4 v2 ("Classic")'`, 'short: "X4 Pro"']) {
    assert.ok(app.includes(name), `missing the device name ${name}`);
  }
  assert.match(app, /"Flash my ",\s*chip\(deviceChipText\),\s*" with ",\s*chip\(modeChipText\)/);
  const css = fs.readFileSync(path.join(__dirname, "style.css"), "utf8");
  assert.match(css, /\.flash-chip \{[^}]*text-decoration: underline;/);
});

test("what is selected has a bold line all the way round and a green fill", () => {
  const css = fs.readFileSync(path.join(__dirname, "style.css"), "utf8");
  const rule = /\.device-tab\.selected,\s*\.mode-card\.selected,\s*\.emu-device-tab\.selected,\s*\.panel\.selected \{([^}]*)\}/.exec(css);
  assert.ok(rule, "one rule for every selected card");
  assert.match(rule[1], /border-color: var\(--green\);/);
  assert.match(rule[1], /outline: 2px solid var\(--green\);/);
  // Connect and Flash are filled with that same green.
  assert.match(css, /\.btn\.btn-go:not\(:disabled\) \{\s*background: var\(--green\);\s*border-color: var\(--green\);/);
  const page = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  assert.match(page, /class="btn btn-primary btn-go" id="btn-connect"/);
  assert.match(page, /class="btn btn-primary btn-go btn-flash" id="btn-flash"/);
  assert.match(rule[1], /background: var\(--selected-bg\);/);
  // No card that can be selected keeps the old thick bar down its left side only.
  for (const name of ["device-tab", "mode-card", "emu-device-tab"]) {
    for (const m of css.matchAll(new RegExp(`\\.${name}[^{,]*\\{([^}]*)\\}`, "g"))) {
      assert.doesNotMatch(m[1], /border-left:/, `.${name} still has a left bar`);
    }
  }
});

test("the emulator: every device takes typing from the start, and the buttons-only ones grey less", () => {
  // The demo keyboard is paired before the firmware asks, so the X4 Pro (which
  // leaves Bluetooth off when nothing is paired) starts with a keyboard too.
  const emu = fs.readFileSync(path.join(__dirname, "..", "emu", "EmuPlatform.cpp"), "utf8");
  const begin = /bool begin\(\) \{\s*g_isPro = js_is_pro\(\) != 0;([\s\S]*?)ensureLoaded\(\);/.exec(emu);
  assert.ok(begin, "hw::begin() not found in emu/EmuPlatform.cpp");
  assert.match(begin[1], /initBleDefaults\(\);/, "the demo keyboard is not paired at boot");

  // 40% of the old 0.14 brightness / 0.12 contrast; the X4 Pro is unchanged.
  const js = fs.readFileSync(path.join(__dirname, "emulator.js"), "utf8");
  assert.match(js, /other: \{ brightness: 0\.056, contrast: 0\.048 \}/);
  assert.match(js, /pro: \{ brightness: 0\.28, contrast: 0\.24 \}/);
});

test("keyboard layouts: the list is what the site says, and the emulator reads keys by their place", () => {
  // The layouts built into the firmware (generated by tools/layoutgen.py).
  const data = fs.readFileSync(path.join(__dirname, "..", "lib", "xcore", "src", "KeyLayoutData.cpp"), "utf8");
  const table = /extern const KeyLayout kKeyLayouts\[\] = \{([\s\S]*?)\n\};/.exec(data);
  assert.ok(table, "kKeyLayouts not found");
  const layouts = [...table[1].matchAll(/\{"([a-z-]+)", "([^"]+)", kKeys_\w+, (true|false)\}/g)].map((m) => ({ id: m[1], name: m[2] }));
  assert.equal(layouts[0].id, "us", "US English is the first layout: the default");
  assert.equal(new Set(layouts.map((l) => l.id)).size, layouts.length, "two layouts with one id");
  for (const id of ["fr", "be", "de", "ch-de", "es", "latam", "pt", "br", "uk", "it", "ro", "ro-prog", "us-intl"]) {
    assert.ok(layouts.some((l) => l.id === id), `no ${id} layout`);
  }
  assert.match(data, new RegExp(`kKeyLayoutCount = ${layouts.length};`));
  // Every layout names the file it was made from, and the file is there with its licence.
  const gen = fs.readFileSync(path.join(__dirname, "..", "tools", "layoutgen.py"), "utf8");
  const sources = [...gen.matchAll(/^\s+\("([a-z-]+)", "([^"]+)", "([^"]+)"\),$/gm)];
  assert.deepEqual(sources.map((m) => m[1]), layouts.map((l) => l.id), "KeyLayoutData.cpp is not what tools/layoutgen.py makes");
  for (const m of sources) {
    assert.ok(fs.existsSync(path.join(__dirname, "..", "tools", "keyboards", `${m[2]}.xml`)), `missing tools/keyboards/${m[2]}.xml`);
  }
  assert.ok(fs.existsSync(path.join(__dirname, "..", "tools", "keyboards", "UNICODE-LICENSE.txt")));

  // The site gives the number there is, and says the others are Beta.
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const others = layouts.length - 1;
  // (What's new gives the number there was in the version it tells of, and is left as it was written.)
  assert.ok(html.includes(`offers ${others} layouts besides US English (Beta)`), "the emulator's notes give another number");
  assert.match(html, /Every layout but US English is marked <strong>Beta<\/strong>/);
  assert.ok(html.includes('id="emu-layout-indicator"'));

  // The emulator: a key is sent as which key it is (a HID usage) once another
  // layout is chosen, and the firmware decodes it.
  const js = fs.readFileSync(path.join(__dirname, "emulator.js"), "utf8");
  assert.match(js, /const physical = !!emu\.lastState\.kbLayout && emu\.lastState\.kbLayout !== "us";/);
  assert.match(js, /if \(physical && sendPhysicalKey\(e, activeEl\)\) return;/);
  for (const [code, usage] of [["Digit1", "0x1e"], ["Minus", "0x2d"], ["BracketLeft", "0x2f"], ["Backslash", "0x31"], ["Semicolon", "0x33"], ["Quote", "0x34"], ["Backquote", "0x35"], ["Slash", "0x38"], ["IntlBackslash", "0x64"], ["IntlRo", "0x87"], ["Space", "0x2c"]]) {
    assert.match(js, new RegExp(`\\b${code}: ${usage}\\b`), `${code} is not sent as usage ${usage}`);
  }
  assert.match(js, /CODE_TO_USAGE\[`Key\$\{String\.fromCharCode\(65 \+ i\)\}`\] = 0x04 \+ i;/);
  const emu = fs.readFileSync(path.join(__dirname, "..", "emu", "EmuPlatform.cpp"), "utf8");
  assert.match(emu, /g_hid\.feed\(down, sizeof\(down\), now\);\s*g_hid\.feed\(up, sizeof\(up\), now\);/);
});

// --- The flasher page itself, gone through with a stand-in for the device ---------
//
// app.js is loaded here with a stand-in for the page (every element it asks
// for, by id) and for the device (an ESPLoader that takes the writes and says
// they went well). What is checked is what no check of the files alone can
// see: that the page still works once a device is connected. A slip there
// (a name used that no longer existed) once left the published page stuck,
// looking busy, the moment a device was connected and Flash was pressed.

function makeStandInPage() {
  const asked = new Set();
  const elements = new Map();
  const makeEl = (id = "") => {
    const classes = new Set();
    const el = {
      id,
      textContent: "",
      className: "",
      disabled: false,
      open: false,
      title: "",
      href: "",
      download: "",
      dataset: {},
      style: {},
      listeners: {},
      classList: {
        add: (c) => classes.add(c),
        remove: (c) => classes.delete(c),
        contains: (c) => classes.has(c),
        toggle: (c, on) => {
          const want = on === undefined ? !classes.has(c) : Boolean(on);
          if (want) classes.add(c);
          else classes.delete(c);
          return want;
        },
      },
      addEventListener(type, fn) {
        (el.listeners[type] ||= []).push(fn);
      },
      setAttribute() {},
      getAttribute: () => null,
      replaceChildren(...nodes) {
        el.textContent = nodes.map((n) => (typeof n === "string" ? n : n.textContent)).join("");
      },
      appendChild() {},
      remove() {},
      click() {},
      focus() {},
      scrollIntoView() {},
      closest: () => null,
      querySelector: () => null,
      querySelectorAll: () => [],
    };
    return el;
  };
  const document = {
    getElementById(id) {
      if (!id) return null;
      asked.add(id);
      if (!elements.has(id)) elements.set(id, makeEl(id));
      return elements.get(id);
    },
    createElement: () => makeEl(),
    querySelector: () => null,
    querySelectorAll: () => [],
    body: makeEl("body"),
  };
  return { document, asked, el: (id) => document.getElementById(id) };
}

test("the flasher page works once a device is connected, and shows the log while it flashes", async () => {
  const page = makeStandInPage();
  const faults = [];
  globalThis.document = page.document;
  globalThis.window = { addEventListener() {}, dispatchEvent() {} };
  globalThis.location = { hash: "" };
  globalThis.history = { replaceState() {} };
  globalThis.requestAnimationFrame = (fn) => fn();
  Object.defineProperty(globalThis, "navigator", { value: { serial: {} }, configurable: true });
  const realFetch = globalThis.fetch;
  let remoteCount = 41;
  let statCommits = 0;
  let failStats = false;
  globalThis.fetch = async (url, init) => {
    const u = String(url);
    if (u.startsWith("https://firestore.googleapis.com/")) {
      if (failStats) throw new Error("offline");
      if (init?.method === "POST") {
        statCommits += 1;
        remoteCount += 1;
        return {
          ok: true,
          status: 200,
          json: async () => ({
            writeResults: [{ transformResults: [{ integerValue: String(remoteCount) }] }],
          }),
        };
      }
      return {
        ok: true,
        status: 200,
        json: async () => ({ fields: { count: { integerValue: String(remoteCount) } } }),
      };
    }
    const file = path.join(__dirname, u.replace(/^\.\//, ""));
    if (!fs.existsSync(file)) return { ok: false, status: 404 };
    const bytes = fs.readFileSync(file);
    return {
      ok: true,
      status: 200,
      json: async () => JSON.parse(bytes.toString("utf8")),
      arrayBuffer: async () => bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength),
    };
  };

  try {
    await import("./app.js");
    const flasher = globalThis.window.__xtypeFlasher;
    assert.ok(flasher, "app.js does not hand its state and steps to the tests");
    const { state, updateUI, runFlashMode, DEVICES } = flasher;
    for (let i = 0; i < 200 && !state.manifest; i++) await new Promise((r) => setTimeout(r, 5));
    assert.ok(state.manifest, "the manifest was not loaded");

    // Every element the script asks for by id is on the page.
    const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
    for (const id of page.asked) assert.ok(html.includes(`id="${id}"`), `app.js asks for #${id}, which index.html does not have`);

    // Not connected: nothing to flash yet.
    updateUI();
    assert.equal(page.el("btn-flash").disabled, true);
    assert.equal(page.el("connection-badge").textContent, "Not connected");
    assert.equal(page.el("log-accordion").open, false, "the log starts closed");

    // A device, as connecting leaves it: every device and both setups.
    const dualTable = parsePartitionTable(new Uint8Array(fs.readFileSync(path.join(FIRMWARE_DIR, "partitions_dual.bin"))));
    const wrote = [];
    const makeLoader = (fail) => ({
      async writeFlash({ fileArray, reportProgress }) {
        // While the device is written to: busy, the log open, the progress bar shown.
        assert.equal(state.busy, true);
        assert.equal(page.el("log-accordion").open, true, "the log is not opened when flashing starts");
        assert.equal(page.el("progress-wrap").classList.contains("hidden"), false, "the progress bar is not shown");
        assert.equal(page.el("btn-flash").disabled, true);
        fileArray.forEach((f, i) => {
          reportProgress(i, f.data.length / 2, f.data.length);
          wrote.push({ address: f.address, size: f.data.length });
          reportProgress(i, f.data.length, f.data.length);
        });
        if (fail) throw new Error("the cable was pulled");
      },
      usesUsbOtg: async () => false,
      after: async () => {},
    });
    const connect = (device, loader = makeLoader(false)) => {
      Object.assign(state, {
        device,
        esploader: loader,
        transport: { disconnect: async () => {} },
        port: { close: async () => {} },
        connectedChip: DEVICES[device].chip,
        connectedDeviceId: device,
        connectedDesc: `${DEVICES[device].chip} (stand-in)`,
        flashSize: "16MB",
        mac: "00:11:22:33:44:55",
        parsedTable: dualTable,
        layout: classifyLayout(dualTable),
        otadataBytes: null,
      });
    };
    for (const device of Object.keys(DEVICES)) {
      for (const mode of ["dual", "standalone"]) {
        connect(device);
        state.deviceChosen = true;
        state.modeChosen = true;
        state.mode = mode;
        updateUI(); // the published page threw here, and stayed busy for good
        assert.equal(page.el("connection-badge").textContent, `${DEVICES[device].label} connected`);
        assert.equal(page.el("connect-panel").classList.contains("selected"), true, "connect panel turns green when connected");
        assert.equal(page.el("btn-connect").classList.contains("hidden"), true, "Connect via USB hides when connected");
        assert.equal(page.el("btn-connect-all").classList.contains("hidden"), true, "Show all ports hides when connected");
        assert.equal(page.el("btn-flash").disabled, false, `${device}/${mode}: Flash is not offered`);
        assert.equal(
          page.el("btn-flash").textContent,
          `Flash my ${DEVICES[device].short} with ${mode === "dual" ? "Dual Boot: XType + CrossPoint" : "XType Only"}`
        );
        assert.equal(page.el("btn-disconnect").classList.contains("hidden"), false);
      }
    }

    // Flashing the X4 v1 (USB-C) as Dual Boot, start to finish.
    assert.equal(page.el("flash-count-badge").textContent, "Installed 41 times");
    assert.equal(page.el("flash-count-badge").classList.contains("hidden"), false);
    connect("x4");
    state.mode = "dual";
    updateUI();
    await runFlashMode("dual");
    assert.equal(statCommits, 1, "starting a flash did not increment the stats counter");
    assert.equal(page.el("flash-count-badge").textContent, "Installed 42 times");
    assert.ok(wrote.length >= 3, "nothing was written");
    const files = state.manifest.devices.x4.files;
    assert.ok(wrote.some((w) => w.address === 0x10000 && w.size === files.xtype.size), "XType was not written to its slot");
    assert.ok(wrote.some((w) => w.address === 0x650000 && w.size === files.crosspoint.size), "CrossPoint was not written to its slot");
    assert.equal(state.busy, false, "the page is left busy after flashing");
    assert.equal(state.esploader, null, "the device is not let go after flashing");
    assert.match(page.el("status-ok").textContent, /^Done! Dual Boot/);
    assert.equal(flasher.celebrations, 1, "no confetti for a flash that went through");
    assert.equal(page.el("status-err").textContent, "");
    assert.equal(page.el("progress-wrap").classList.contains("hidden"), true);
    assert.equal(page.el("log-accordion").open, true, "the log stays open to be read");
    const log = page.el("log-output").textContent;
    assert.match(log, /\[flash\] Starting mode=dual for XTEINK X4 v1 \(USB-C\)/);
    assert.match(log, /\[verify\] XType firmware: \d+ bytes/);
    assert.match(log, /\[flash\] Done\. The device is restarting\./);
    assert.equal(page.el("btn-connect").disabled, false, "Connect is not offered again");

    // A write that fails says so, and the page can be used again.
    // Every flash started still counts, even if it fails mid-write.
    connect("x4", makeLoader(true));
    await runFlashMode("standalone");
    assert.equal(statCommits, 2, "a failed flash start was not counted");
    assert.equal(page.el("flash-count-badge").textContent, "Installed 43 times");
    assert.equal(state.busy, false);
    assert.match(page.el("status-err").textContent, /Reset button on your device/);
    assert.equal(flasher.celebrations, 1, "confetti for a flash that failed");
    assert.match(page.el("log-output").textContent, /\[error\] the cable was pulled/);
    assert.equal(page.el("btn-flash").disabled, false, "Flash cannot be tried again");

    // If the stats endpoint is blocked or offline, flashing still succeeds cleanly.
    failStats = true;
    connect("x4");
    await runFlashMode("standalone");
    assert.match(page.el("status-ok").textContent, /^Done! XType Only/);
    assert.equal(page.el("status-err").textContent, "");
    failStats = false;

    // A fault in the page's own code is reported too, and never leaves it busy.
    connect("x4");
    state.device = "no-such-device";
    await runFlashMode("dual").catch((err) => faults.push(err));
    assert.equal(state.busy, false, "a fault left the page busy");
    assert.match(page.el("status-err").textContent, /Flashing didn't finish|Reset button on your device/);
    state.device = "x4";
    state.esploader = null;
    updateUI();
  } finally {
    globalThis.fetch = realFetch;
  }
});

test("the flasher log is in the Flash box, under the Flash button and the progress bar", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const button = html.indexOf('id="btn-flash"');
  const progress = html.indexOf('id="progress-wrap"');
  const log = html.indexOf('<details class="accordion log-inline" id="log-accordion">');
  const boxEnd = html.indexOf("</section>", button);
  const moreTools = html.indexOf('id="more-tools"');
  assert.ok(button >= 0 && progress > button && log > progress, "the order is: Flash button, progress bar, log");
  assert.ok(log < boxEnd && boxEnd < moreTools, "the log is inside the Flash box, above More tools");
  assert.equal(html.split('id="log-accordion"').length, 2, "one log on the page");
  assert.ok(html.indexOf('id="log-output"') > log && html.indexOf('id="btn-copy-log"') > log);
  // It starts closed, and is opened by the script when work on the device starts.
  const js = fs.readFileSync(path.join(__dirname, "app.js"), "utf8");
  assert.match(js, /async function runFlashMode\(mode\) \{[\s\S]*?try \{\s*updateUI\(\);\s*showLog\(\);/);
  assert.match(js, /async function runFullBackup\(\) \{[\s\S]*?try \{\s*updateUI\(\);\s*showLog\(\);/);
});

test("the flasher goes: select your device, select the firmware you want, connect your device, flash your device", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const at = (needle) => {
    const i = html.indexOf(needle);
    assert.ok(i >= 0, `missing ${needle}`);
    return i;
  };
  const steps = [
    at('<h2 id="step-device-heading">1. Select your device</h2>'),
    at('id="tab-x3"'),
    at('id="tab-x4pro"'),
    at('<h2 id="step-mode-heading">2. Select the firmware you want</h2>'),
    at('id="mode-dual"'),
    at('id="mode-standalone"'),
    at('<h2 id="step-connect-heading">3. Connect your device</h2>'),
    at('id="btn-connect"'),
    at('id="device-info"'),
    at('id="connect-progress-wrap"'),
    at('id="connect-err"'),
    at('<h2 id="step-flash-heading">4. Flash your device</h2>'),
    at('id="btn-flash"'),
    at('id="progress-wrap"'),
    at('id="status-ok"'),
    at('id="log-accordion"'),
    at('id="more-tools"'),
  ];
  for (let i = 1; i < steps.length; i++) assert.ok(steps[i] > steps[i - 1], `out of order at item ${i}`);
  assert.ok(at('id="connection-badge"') < at('id="btn-connect"'), "whether a device is connected is said in the Connect section");
  // What connecting has to say is said in Connect; what flashing has to say, in Flash.
  const js = fs.readFileSync(path.join(__dirname, "app.js"), "utf8");
  const connect = /async function connectDevice\(useFilters\) \{[\s\S]*?\n\}\n/.exec(js)[0];
  assert.match(connect, /progressAt = "connect-";/);
  assert.ok(connect.includes('"connect-err"') && !connect.includes('"status-err"'));
  assert.match(connect, /finally \{\s*progressAt = "";/);
});

test("privacy policy discloses the anonymous flash counter", () => {
  const privacy = fs.readFileSync(path.join(__dirname, "privacy.html"), "utf8");
  assert.match(privacy, /anonymous.*counter/i);
  assert.match(privacy, /Firestore/i);
  assert.ok(!privacy.includes("stores nothing remotely"), "stale 'stores nothing remotely' claim still present");
});

test("Test Beta versions section and beta manifest binaries are valid", () => {
  const html = fs.readFileSync(path.join(__dirname, "index.html"), "utf8");
  const step3 = html.indexOf('id="step-mode-heading"');
  const beta = html.indexOf('id="beta-versions"');
  const step4 = html.indexOf('id="step-flash-heading"');
  assert.ok(step3 >= 0 && beta > step3 && beta < step4, "#beta-versions should sit inside Step 3 above Step 4");
  assert.ok(html.includes("OR TRY A BETA VERSION"), "missing 'OR TRY A BETA VERSION' summary");
  assert.ok(html.includes('id="beta-list"'), "missing #beta-list container");

  const css = fs.readFileSync(path.join(__dirname, "style.css"), "utf8");
  assert.match(css, /\.beta-red\s*\{[^}]*color:\s*#c62828/i, "BETA VERSION label should be styled in red");

  const manifest = JSON.parse(fs.readFileSync(path.join(FIRMWARE_DIR, "manifest.json"), "utf8"));
  assert.ok(Array.isArray(manifest.betas) && manifest.betas.length > 0, "manifest.betas should contain beta builds");
  for (const betaEntry of manifest.betas) {
    assert.ok(betaEntry.version.endsWith("_beta"), `beta version must end with _beta: ${betaEntry.version}`);
    assert.ok(manifest.devices[betaEntry.device], `unknown beta device: ${betaEntry.device}`);
    const full = path.join(__dirname, betaEntry.path);
    assert.ok(fs.existsSync(full), `missing beta file: ${full}`);
    const bytes = new Uint8Array(fs.readFileSync(full));
    assert.equal(bytes.length, betaEntry.size, `beta size mismatch for ${betaEntry.path}`);
    assert.equal(crypto.createHash("sha256").update(bytes).digest("hex"), betaEntry.sha256, `beta sha256 mismatch for ${betaEntry.path}`);
    validateAppImage(bytes, betaEntry.path);
  }
});

test("security: no private keys, tokens, config.json, or local secrets exist in web/", () => {
  const forbiddenNames = new Set(["config.json", ".env", "OAuthDefaults.h"]);
  const secretPatterns = [
    { name: "PEM private key body", re: /-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----[\r\n]+[A-Za-z0-9+/=]{20,}/ },
    { name: "plaintext Google OAuth secret", re: /GOCSPX-[A-Za-z0-9_-]{10,}/ },
    { name: "Google API key", re: /AIza[0-9A-Za-z_-]{30,}/ },
    { name: "GitHub token", re: /\b(?:ghp|gho|ghu|ghs|ghr)_[A-Za-z0-9]{20,}\b/ },
    { name: "Google OAuth refresh/access token", re: /\b(?:ya29\.[0-9A-Za-z_-]{20,}|1\/\/[0-9A-Za-z_-]{30,})\b/ },
  ];
  const walk = (dir) => {
    for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
      const full = path.join(dir, ent.name);
      if (ent.isDirectory()) {
        if (ent.name === "vendor") continue;
        walk(full);
        continue;
      }
      assert.ok(!forbiddenNames.has(ent.name), `forbidden secret file in web/: ${full}`);
      assert.ok(!/\.(pem|key|p12|pfx)$/i.test(ent.name), `forbidden key file in web/: ${full}`);
      if (/\.(png|jpg|jpeg|pdf|woff2?)$/i.test(ent.name)) continue;
      if (ent.name === "test.mjs") continue;
      const text = fs.readFileSync(full, "utf8");
      for (const { name, re } of secretPatterns) {
        assert.doesNotMatch(text, re, `${name} found in ${path.relative(__dirname, full)}`);
      }
    }
  };
  walk(__dirname);
});
