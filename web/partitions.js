// Pure-JS ESP32 partition-table inspection and flash-plan construction.
// Mirrors scripts/flash_dual.sh and scripts/flash_app.sh so the Web Serial
// flasher preserves X4 settings (NVS) and blocks unsafe layouts or bad images.

export const APP_SLOT_BYTES = 0x640000;
export const ESP32C3_EXPECTED_FLASH_SIZE = "16MB";

export function parsePartitionTable(bytes) {
  if (!(bytes instanceof Uint8Array)) {
    throw new TypeError("parsePartitionTable() expects a Uint8Array");
  }
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const decoder = new TextDecoder("ascii");
  const entries = [];

  let nvs = null;
  let otadata = null;
  let factory = null;
  let ota0 = null;
  let ota1 = null;
  let launcher = null;

  for (let i = 0; i + 32 <= bytes.length; i += 32) {
    if (bytes[i] !== 0xaa || bytes[i + 1] !== 0x50) break;
    const type = bytes[i + 2];
    const subtype = bytes[i + 3];
    const offset = view.getUint32(i + 4, true);
    const size = view.getUint32(i + 8, true);
    let labelEnd = i + 12;
    while (labelEnd < i + 28 && bytes[labelEnd] !== 0) labelEnd++;
    const label = decoder.decode(bytes.subarray(i + 12, labelEnd));
    const flags = view.getUint32(i + 28, true);

    const entry = { label, type, subtype, offset, size, flags };
    entries.push(entry);

    if (type === 1 && subtype === 0x02) nvs = entry; // data, nvs
    if (type === 1 && subtype === 0x00) otadata = entry; // data, ota
    if (type === 0 && subtype === 0x00) factory = entry; // app, factory
    if (type === 0 && subtype === 0x10) ota0 = entry; // app, ota_0
    if (type === 0 && subtype === 0x11) ota1 = entry; // app, ota_1
    if (type === 0 && subtype === 0x20) launcher = entry; // app, test (Launcher-X4)
  }

  return { entries, nvs, otadata, factory, ota0, ota1, launcher };
}

export function classifyLayout(parsed) {
  const { nvs, otadata, factory, ota0, ota1, launcher } = parsed;
  const nvsSize = nvs ? nvs.size : 0;
  const nvsPreserved5Pages = Boolean(nvs && nvs.offset === 0x9000 && nvs.size === 0x5000);

  if (
    ota0 &&
    ota1 &&
    ota0.offset === 0x10000 &&
    ota1.offset === 0x650000 &&
    ota0.offset + ota0.size <= ota1.offset &&
    otadata &&
    otadata.offset === 0xe000 &&
    otadata.size === 0x2000 &&
    !launcher &&
    !factory
  ) {
    return {
      id: "dual",
      label: "Two-slot layout (XType + CrossPoint / stock CrossPoint)",
      nvsSize,
      nvsPreserved5Pages,
      canUpdateXtypeOnly: true,
      xtypeUpdateOffset: ota0.offset,
      xtypeSlotSize: ota0.size,
      isDual: true,
    };
  }

  if (launcher && ota0 && ota0.offset === 0x650000 && !factory && !ota1) {
    return {
      id: "launcher",
      label: "Launcher-X4 layout (ota_0 at 0x650000)",
      nvsSize,
      nvsPreserved5Pages,
      canUpdateXtypeOnly: true,
      xtypeUpdateOffset: ota0.offset,
      xtypeSlotSize: ota0.size,
      isDual: false,
    };
  }

  if (factory && factory.offset === 0x10000 && !launcher && !ota0 && !ota1) {
    return {
      id: "standalone",
      label: "XType standalone layout (factory at 0x10000)",
      nvsSize,
      nvsPreserved5Pages,
      canUpdateXtypeOnly: true,
      xtypeUpdateOffset: factory.offset,
      xtypeSlotSize: factory.size,
      isDual: false,
    };
  }

  if (
    ota0 &&
    ota1 &&
    ota0.offset === 0x10000 &&
    ota1.offset === 0x7f0000 &&
    otadata &&
    otadata.offset === 0xe000 &&
    otadata.size === 0x2000 &&
    !launcher &&
    !factory
  ) {
    return {
      id: "stock_x4pro",
      label: "Stock Xteink X4 Pro layout (0x7E0000 slots)",
      nvsSize,
      nvsPreserved5Pages,
      canUpdateXtypeOnly: false,
      xtypeUpdateOffset: null,
      xtypeSlotSize: 0,
      isDual: false,
    };
  }

  return {
    id: "unknown",
    label: parsed.entries.length === 0 ? "Blank or unreadable partition table" : "Unrecognized partition layout",
    nvsSize,
    nvsPreserved5Pages,
    canUpdateXtypeOnly: false,
    xtypeUpdateOffset: null,
    xtypeSlotSize: 0,
    isDual: false,
  };
}

export function dualBootBlankSegment(parsed) {
  const nvs = parsed?.nvs;
  if (nvs && nvs.offset === 0x9000 && nvs.size === 0x5000) {
    return {
      address: 0xe000,
      size: 0x2000,
      note: "Blanking otadata (0xE000-0xFFFF) so the X4 starts XType; 20 KB settings storage (0x9000-0xDFFF) kept whole.",
    };
  }
  return {
    address: 0xd000,
    size: 0x3000,
    note: "Blanking 0xD000-0xDFFF (new settings page) and otadata (0xE000-0xFFFF) while preserving existing settings (0x9000-0xCFFF).",
  };
}

export function validateAppImage(bytes, maxBytes = APP_SLOT_BYTES, name = "image") {
  if (!(bytes instanceof Uint8Array)) {
    throw new Error(`${name} must be a Uint8Array`);
  }
  if (bytes.length < 40) {
    throw new Error(`${name} is too small (${bytes.length} bytes) to be an ESP32 app image.`);
  }
  if (bytes[0] !== 0xe9) {
    throw new Error(`${name} is missing the ESP32 image magic (expected 0xE9, got 0x${bytes[0].toString(16)}).`);
  }
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const descMagic = view.getUint32(32, true);
  if (descMagic !== 0xabcd5432) {
    throw new Error(`${name} is missing the ESP app descriptor magic (0xABCD5432).`);
  }
  if (bytes.length > maxBytes) {
    throw new Error(`${name} is ${bytes.length} bytes, exceeding the ${maxBytes}-byte slot.`);
  }
}

export function validateBootloaderImage(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length < 32) {
    throw new Error("Bootloader image is missing or truncated.");
  }
  if (bytes[0] !== 0xe9) {
    throw new Error("Bootloader image is missing the ESP32 image magic (0xE9).");
  }
  if (bytes.length > 0x8000) {
    throw new Error(`Bootloader image (${bytes.length} bytes) overlaps partition table at 0x8000.`);
  }
}

export function buildFlashPlan(mode, parsed, images) {
  const layout = classifyLayout(parsed);

  if (mode === "standalone") {
    validateBootloaderImage(images.bootloader);
    if (!(images.partitionsStandalone instanceof Uint8Array) || images.partitionsStandalone.length === 0) {
      throw new Error("Standalone partition table image is missing.");
    }
    validateAppImage(images.xtype, APP_SLOT_BYTES, "XType image");
    return [
      { label: "Bootloader", address: 0x0, data: images.bootloader },
      { label: "Partition table (standalone)", address: 0x8000, data: images.partitionsStandalone },
      { label: "XType firmware", address: 0x10000, data: images.xtype },
    ];
  }

  if (mode === "dual") {
    validateBootloaderImage(images.bootloader);
    if (!(images.partitionsDual instanceof Uint8Array) || images.partitionsDual.length === 0) {
      throw new Error("Dual-boot partition table image is missing.");
    }
    validateAppImage(images.xtype, APP_SLOT_BYTES, "XType image");
    validateAppImage(images.crosspoint, APP_SLOT_BYTES, "CrossPoint image");
    const blank = dualBootBlankSegment(parsed);
    const blankBytes = new Uint8Array(blank.size).fill(0xff);
    return [
      { label: "Bootloader", address: 0x0, data: images.bootloader },
      { label: "Partition table (dual boot)", address: 0x8000, data: images.partitionsDual },
      { label: "Reset boot slot & expand NVS", address: blank.address, data: blankBytes },
      { label: "XType firmware (slot 0)", address: 0x10000, data: images.xtype },
      { label: "CrossPoint firmware (slot 1)", address: 0x650000, data: images.crosspoint },
    ];
  }

  if (mode === "update_xtype") {
    if (!layout.canUpdateXtypeOnly) {
      throw new Error(`Cannot update XType in place on this partition layout (${layout.label}). Choose Dual Boot or XType Only instead.`);
    }
    validateAppImage(images.xtype, layout.xtypeSlotSize || APP_SLOT_BYTES, "XType image");
    return [
      { label: `XType firmware (0x${layout.xtypeUpdateOffset.toString(16)})`, address: layout.xtypeUpdateOffset, data: images.xtype },
    ];
  }

  if (mode === "reset_otadata") {
    if (!layout.isDual) {
      throw new Error("Force boot to XType only applies to the two-slot XType + CrossPoint layout.");
    }
    return [
      { label: "Blank boot selection record (otadata)", address: 0xe000, data: new Uint8Array(0x2000).fill(0xff) },
    ];
  }

  throw new Error(`Unknown flash mode: ${mode}`);
}
