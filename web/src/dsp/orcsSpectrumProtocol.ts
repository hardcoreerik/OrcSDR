// Preview-only binary spectrum frame codec ("ORCS" v1).
// Distinct from real Tab5 firmware routes (current firmware only serves 0..64 raw bytes
// on GET /api/spectrum with no header or dB calibration; see apps/orcsdr-tab5/ui/web_console.cpp:208,470).

export const ORCS_MAGIC = 0x5343524f; // 'O','R','C','S' little-endian
export const ORCS_VERSION = 1;
export const ORCS_HEADER_BYTES = 32;
export const ORCS_MIN_BINS = 32;
export const ORCS_MAX_BINS = 2048;

export const ORCS_FLAG_PEAK_DECIMATED = 1 << 0;
export const ORCS_FLAG_SIMULATED = 1 << 1;
export const ORCS_FLAG_DROPPED_PRIOR = 1 << 2;

export interface OrcsSpectrumHeader {
  version: number;
  headerBytes: number;
  sequence: number;
  centerHz: number;
  sampleRateSps: number;
  spanHz: number;
  fftSize: number;
  binCount: number;
  dbFloor: number; // e.g. -110.0 dBFS
  dbSpan: number;  // e.g. 80.0 dB
  flags: number;
}

export interface OrcsSpectrumFrame extends OrcsSpectrumHeader {
  bins: Uint8Array;
}

export function encodeOrcsFrame(
  header: Omit<OrcsSpectrumHeader, 'version' | 'headerBytes'>,
  bins: Uint8Array,
): Uint8Array {
  if (bins.length < ORCS_MIN_BINS || bins.length > ORCS_MAX_BINS) {
    throw new RangeError(`ORCS binCount out of range: ${bins.length}`);
  }
  const out = new Uint8Array(ORCS_HEADER_BYTES + bins.length);
  const view = new DataView(out.buffer, out.byteOffset, out.byteLength);

  view.setUint32(0, ORCS_MAGIC, true);
  view.setUint16(4, ORCS_VERSION, true);
  view.setUint16(6, ORCS_HEADER_BYTES, true);
  view.setUint32(8, header.sequence >>> 0, true);
  view.setUint32(12, header.centerHz >>> 0, true);
  view.setUint32(16, header.sampleRateSps >>> 0, true);
  view.setUint32(20, header.spanHz >>> 0, true);
  view.setUint16(24, header.fftSize & 0xffff, true);
  view.setUint16(26, bins.length & 0xffff, true);
  view.setInt16(28, Math.round(header.dbFloor * 10), true);
  // Offset 30..31: bits 0..11 = dbSpan in tenths of dB (max 409.5 dB), bits 12..15 = 4-bit flags
  const dbSpanTenth = Math.min(4095, Math.max(10, Math.round(header.dbSpan * 10)));
  const packedSpanFlags = (dbSpanTenth & 0x0fff) | ((header.flags & 0x0f) << 12);
  view.setUint16(30, packedSpanFlags, true);

  out.set(bins, ORCS_HEADER_BYTES);
  return out;
}

export function decodeOrcsFrame(buffer: ArrayBuffer | Uint8Array): OrcsSpectrumFrame {
  const bytes = buffer instanceof Uint8Array ? buffer : new Uint8Array(buffer);
  if (bytes.byteLength < ORCS_HEADER_BYTES + ORCS_MIN_BINS) {
    throw new Error(`ORCS frame too short (${bytes.byteLength} B)`);
  }
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const magic = view.getUint32(0, true);
  const version = view.getUint16(4, true);
  const headerBytes = view.getUint16(6, true);
  if (magic !== ORCS_MAGIC || version !== ORCS_VERSION || headerBytes !== ORCS_HEADER_BYTES) {
    throw new Error('Invalid ORCS v1 header');
  }
  const sequence = view.getUint32(8, true);
  const centerHz = view.getUint32(12, true);
  const sampleRateSps = view.getUint32(16, true);
  const spanHz = view.getUint32(20, true);
  const fftSize = view.getUint16(24, true);
  const binCount = view.getUint16(26, true);
  const dbFloor = view.getInt16(28, true) / 10;
  const packedSpanFlags = view.getUint16(30, true);
  const dbSpan = (packedSpanFlags & 0x0fff) / 10;
  const flags = (packedSpanFlags >>> 12) & 0x0f;

  if (
    binCount < ORCS_MIN_BINS ||
    binCount > ORCS_MAX_BINS ||
    bytes.byteLength !== ORCS_HEADER_BYTES + binCount
  ) {
    throw new Error(`Invalid ORCS payload length (bins=${binCount}, len=${bytes.byteLength})`);
  }

  return {
    version,
    headerBytes,
    sequence,
    centerHz,
    sampleRateSps,
    spanHz,
    fftSize,
    binCount,
    dbFloor,
    dbSpan,
    flags,
    bins: bytes.subarray(ORCS_HEADER_BYTES, ORCS_HEADER_BYTES + binCount),
  };
}

export function estimateSpectrumBandwidthKbps(binCount: number, fps: number): {
  payloadBytesPerSec: number;
  wireBytesPerSec: number;
  wireKbps: number;
} {
  const frameBytes = ORCS_HEADER_BYTES + binCount;
  // WebSocket server->client binary frame header (4 B for >=126 B payload) + TCP/IPv4/Wi-Fi ~66 B avg overhead
  const wsHeader = frameBytes >= 126 ? 4 : 2;
  const tcpIpOverhead = 54;
  const payloadBytesPerSec = frameBytes * fps;
  const wireBytesPerSec = (frameBytes + wsHeader + tcpIpOverhead) * fps;
  return {
    payloadBytesPerSec,
    wireBytesPerSec,
    wireKbps: (wireBytesPerSec * 8) / 1000,
  };
}

export function estimateIqBandwidthMbps(
  sampleRateSps: number,
  bytesPerComplexSample: number,
  protocolOverheadFactor = 1.05,
): {
  rawMBps: number;
  rawMbps: number;
  wireMbps: number;
} {
  const rawBytesPerSec = sampleRateSps * bytesPerComplexSample;
  const rawMBps = rawBytesPerSec / 1_000_000;
  const rawMbps = (rawBytesPerSec * 8) / 1_000_000;
  return {
    rawMBps,
    rawMbps,
    wireMbps: rawMbps * protocolOverheadFactor,
  };
}
