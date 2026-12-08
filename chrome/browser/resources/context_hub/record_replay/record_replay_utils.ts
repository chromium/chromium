// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from '//resources/js/load_time_data.js';
import type {TimeDelta} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import type {SkillRecordingAction, SkillRecordingSessionData, SkillRecordingState} from '../context_hub.mojom-webui.js';

const MICROSECONDS_PER_MS = 1000;
const MS_PER_SECOND = 1000;
const SECONDS_PER_MINUTE = 60;
const MS_PER_MINUTE = SECONDS_PER_MINUTE * MS_PER_SECOND;
const TIME_UNIT_PAD_LENGTH = 2;
const MS_PAD_LENGTH = 3;
// Matches `RecordingArtifacts::kMaxRecordedTranscripts` on the browser side.
const MAX_RECORDED_TRANSCRIPTS = 1000;
const JPEG_DATA_URL_PREFIX = 'data:image/jpeg;base64,';

export interface LiveActionEntry {
  actionIndex: number;
  action: SkillRecordingAction;
}

export interface TranscriptEntry {
  text: string;
  timestampStr: string;
  isFinal: boolean;
  timeUsec: bigint;
  stepIndex: number;
}

export function isRecordReplayEnabled(): boolean {
  return loadTimeData.valueExists('kRecordReplay') &&
      loadTimeData.getBoolean('kRecordReplay');
}

export function getSafeScreenshotDataUrl(
    screenshotDataUrl: string|null|undefined): string|null {
  return screenshotDataUrl &&
          screenshotDataUrl.startsWith(JPEG_DATA_URL_PREFIX) &&
          screenshotDataUrl.length > JPEG_DATA_URL_PREFIX.length ?
      screenshotDataUrl :
      null;
}

export function formatTimestamp(timestamp: TimeDelta|null): string {
  if (!timestamp) {
    return 'N/A';
  }
  const totalMs = Math.max(
      0, Math.floor(Number(timestamp.microseconds) / MICROSECONDS_PER_MS));
  const minutes = Math.floor(totalMs / MS_PER_MINUTE)
                      .toString()
                      .padStart(TIME_UNIT_PAD_LENGTH, '0');
  const seconds = Math.floor((totalMs % MS_PER_MINUTE) / MS_PER_SECOND)
                      .toString()
                      .padStart(TIME_UNIT_PAD_LENGTH, '0');
  const millis = Math.floor(totalMs % MS_PER_SECOND)
                     .toString()
                     .padStart(MS_PAD_LENGTH, '0');
  return `${minutes}:${seconds}.${millis}`;
}

function upsertActionInPlace(
    actions: LiveActionEntry[], actionIndex: number,
    action: SkillRecordingAction): void {
  if (actionIndex < 0 || !Number.isInteger(actionIndex)) {
    return;
  }
  const existingPos = actions.findIndex(item => item.actionIndex === actionIndex);
  if (existingPos >= 0) {
    actions[existingPos] = {actionIndex, action};
    return;
  }
  const insertPos = actions.findIndex(item => item.actionIndex > actionIndex);
  if (insertPos >= 0) {
    actions.splice(insertPos, 0, {actionIndex, action});
  } else {
    actions.push({actionIndex, action});
  }
}

export function applyActionUpdate(
    liveActions: readonly LiveActionEntry[], actionIndex: number,
    action: SkillRecordingAction): LiveActionEntry[] {
  if (actionIndex < 0 || !Number.isInteger(actionIndex)) {
    return liveActions as LiveActionEntry[];
  }
  const nextActions = [...liveActions];
  upsertActionInPlace(nextActions, actionIndex, action);
  return nextActions;
}

function findStepIndexForTimestamp(
    liveActions: readonly LiveActionEntry[], timeUsec: bigint): number {
  for (let i = liveActions.length - 1; i >= 0; --i) {
    const entry = liveActions[i]!;
    const actionTimeUsec =
        entry.action.timestamp ? entry.action.timestamp.microseconds : 0n;
    if (actionTimeUsec <= timeUsec) {
      return entry.actionIndex;
    }
  }
  return -1;
}

function appendOrUpdateTranscript(
    transcripts: TranscriptEntry[], liveActions: readonly LiveActionEntry[],
    text: string, timestamp: TimeDelta, isFinal: boolean): void {
  const normalizedText = text.trim();
  const last = transcripts.at(-1);
  if (normalizedText.length === 0) {
    if (last && !last.isFinal) {
      transcripts.pop();
    }
    return;
  }
  if (!(last && !last.isFinal) &&
      transcripts.length >= MAX_RECORDED_TRANSCRIPTS) {
    return;
  }
  const timeUsec = timestamp.microseconds;
  const tsStr = `[${formatTimestamp(timestamp)}]`;
  const stepIndex = (last && !last.isFinal) ?
      last.stepIndex :
      findStepIndexForTimestamp(liveActions, timeUsec);

  const entry: TranscriptEntry = {
    text: normalizedText,
    timestampStr: tsStr,
    isFinal,
    timeUsec,
    stepIndex,
  };

  if (last && !last.isFinal) {
    transcripts[transcripts.length - 1] = entry;
  } else {
    transcripts.push(entry);
  }
}

export function applyTranscriptUpdate(
    transcripts: readonly TranscriptEntry[],
    liveActions: readonly LiveActionEntry[], text: string, timestamp: TimeDelta,
    isFinal: boolean): TranscriptEntry[] {
  const normalizedText = text.trim();
  const last = transcripts.at(-1);
  const hasTrailingInterim = Boolean(last && !last.isFinal);
  if (normalizedText.length === 0 && !hasTrailingInterim) {
    return transcripts as TranscriptEntry[];
  }
  if (normalizedText.length > 0 && !hasTrailingInterim &&
      transcripts.length >= MAX_RECORDED_TRANSCRIPTS) {
    return transcripts as TranscriptEntry[];
  }
  const nextTranscripts = [...transcripts];
  appendOrUpdateTranscript(
      nextTranscripts, liveActions, normalizedText, timestamp, isFinal);
  return nextTranscripts;
}

export function rehydrateRecordingState(
    state: SkillRecordingState, existingActions: readonly LiveActionEntry[],
    existingTranscripts: readonly TranscriptEntry[]):
    {liveActions: LiveActionEntry[], transcripts: TranscriptEntry[]} {
  const liveActions: LiveActionEntry[] =
      state.actions.map((action, actionIndex) => ({actionIndex, action}));
  if (state.isRecording) {
    for (const existing of existingActions) {
      const snapshotPos = liveActions.findIndex(
          item => item.actionIndex === existing.actionIndex);
      if (snapshotPos < 0 ||
          (liveActions[snapshotPos]!.action.isLoadingScreenshot &&
           !existing.action.isLoadingScreenshot)) {
        upsertActionInPlace(liveActions, existing.actionIndex, existing.action);
      }
    }
  }

  const transcripts: TranscriptEntry[] = [];
  const snapshotFinalCounts = new Map<string, number>();
  let latestSnapshotFinalTimeUsec: bigint|null = null;
  for (const item of state.transcripts) {
    const trimmedText = item.text.trim();
    if (trimmedText.length === 0) {
      continue;
    }
    appendOrUpdateTranscript(
        transcripts, liveActions, trimmedText, item.timestamp,
        /*isFinal=*/ true);
    if (state.isRecording) {
      const timeUsec = item.timestamp.microseconds;
      const key = `${timeUsec}:${trimmedText}`;
      snapshotFinalCounts.set(key, (snapshotFinalCounts.get(key) ?? 0) + 1);
      if (latestSnapshotFinalTimeUsec === null ||
          timeUsec > latestSnapshotFinalTimeUsec) {
        latestSnapshotFinalTimeUsec = timeUsec;
      }
    }
  }
  if (state.isRecording) {
    for (const existing of existingTranscripts) {
      if (existing.isFinal) {
        const trimmedText = existing.text.trim();
        if (trimmedText.length === 0) {
          continue;
        }
        const key = `${existing.timeUsec}:${trimmedText}`;
        const remaining = snapshotFinalCounts.get(key) ?? 0;
        if (remaining > 0) {
          snapshotFinalCounts.set(key, remaining - 1);
          continue;
        }
      } else if (
          latestSnapshotFinalTimeUsec !== null &&
          existing.timeUsec <= latestSnapshotFinalTimeUsec) {
        continue;
      }
      const timestamp: TimeDelta = {microseconds: existing.timeUsec};
      appendOrUpdateTranscript(
          transcripts, liveActions, existing.text, timestamp, existing.isFinal);
    }
  }
  return {liveActions, transcripts};
}

export function hasRecordedArtifacts(
    isRecording: boolean, sessionData: SkillRecordingSessionData|null,
    transcripts: readonly TranscriptEntry[]): boolean {
  return !isRecording && sessionData !== null &&
      (sessionData.actions.length > 0 ||
       transcripts.some(item => item.isFinal && item.text.trim().length > 0));
}

const CRC32_TABLE: Uint32Array = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; ++n) {
    let c = n;
    for (let k = 0; k < 8; ++k) {
      c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
    }
    table[n] = c;
  }
  return table;
})();

function computeCrc32(data: Uint8Array): number {
  let crc = 0xFFFFFFFF;
  for (let i = 0; i < data.length; ++i) {
    crc = (crc >>> 8) ^ CRC32_TABLE[(crc ^ data[i]!) & 0xFF]!;
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

function decodeBase64DataUrl(dataUrl: string): Uint8Array|null {
  const commaIndex = dataUrl.indexOf(',');
  if (commaIndex < 0) {
    return null;
  }
  try {
    const binaryString = atob(dataUrl.slice(commaIndex + 1));
    const bytes = new Uint8Array(binaryString.length);
    for (let i = 0; i < binaryString.length; ++i) {
      bytes[i] = binaryString.charCodeAt(i);
    }
    return bytes;
  } catch {
    return null;
  }
}

interface ZipEntry {
  nameBytes: Uint8Array;
  data: Uint8Array;
  offset: number;
  crc32: number;
}

// Writes an uncompressed (STORE) ZIP archive in memory for teamfood export.
export class ZipWriter {
  private entries_: ZipEntry[] = [];
  private offset_: number = 0;
  private chunks_: Uint8Array[] = [];
  private readonly encoder_ = new TextEncoder();

  addFile(name: string, data: Uint8Array): void {
    const nameBytes = this.encoder_.encode(name);
    const crc = computeCrc32(data);

    // Local file header (30 bytes + filename).
    const header = new Uint8Array(30 + nameBytes.length);
    const view = new DataView(header.buffer);
    view.setUint32(0, 0x04034b50, true);         // Local file header signature.
    view.setUint16(4, 20, true);                 // Version needed to extract.
    view.setUint16(6, 0x0800, true);             // UTF-8 filename flag.
    view.setUint16(8, 0, true);                  // Compression method (STORE).
    view.setUint16(10, 0, true);                 // Mod time.
    view.setUint16(12, 0, true);                 // Mod date.
    view.setUint32(14, crc, true);               // CRC-32.
    view.setUint32(18, data.length, true);       // Compressed size.
    view.setUint32(22, data.length, true);       // Uncompressed size.
    view.setUint16(26, nameBytes.length, true);  // File name length.
    view.setUint16(28, 0, true);                 // Extra field length.
    header.set(nameBytes, 30);

    this.entries_.push({nameBytes, data, offset: this.offset_, crc32: crc});
    this.chunks_.push(header, data);
    this.offset_ += header.length + data.length;
  }

  generate(): Uint8Array<ArrayBuffer> {
    let centralDirSize = 0;
    const centralDirs: Uint8Array[] = [];

    for (const entry of this.entries_) {
      const header = new Uint8Array(46 + entry.nameBytes.length);
      const view = new DataView(header.buffer);
      view.setUint32(0, 0x02014b50, true);          // Central dir signature.
      view.setUint16(4, 20, true);                  // Version made by.
      view.setUint16(6, 20, true);                  // Version needed.
      view.setUint16(8, 0x0800, true);              // UTF-8 filename flag.
      view.setUint16(10, 0, true);                  // Compression (STORE).
      view.setUint16(12, 0, true);                  // Mod time.
      view.setUint16(14, 0, true);                  // Mod date.
      view.setUint32(16, entry.crc32, true);        // CRC-32.
      view.setUint32(20, entry.data.length, true);  // Compressed size.
      view.setUint32(24, entry.data.length, true);  // Uncompressed size.
      view.setUint16(28, entry.nameBytes.length, true);  // File name length.
      view.setUint16(30, 0, true);                       // Extra field length.
      view.setUint16(32, 0, true);                       // Comment length.
      view.setUint16(34, 0, true);                       // Disk number start.
      view.setUint16(36, 0, true);                       // Internal file attrs.
      view.setUint32(38, 0, true);                       // External file attrs.
      view.setUint32(42, entry.offset, true);            // Local header offset.
      header.set(entry.nameBytes, 46);

      centralDirs.push(header);
      centralDirSize += header.length;
    }

    const endRecord = new Uint8Array(22);
    const endView = new DataView(endRecord.buffer);
    endView.setUint32(0, 0x06054b50, true);             // EOCD signature.
    endView.setUint16(4, 0, true);                      // Disk number.
    endView.setUint16(6, 0, true);                      // Central dir disk.
    endView.setUint16(8, this.entries_.length, true);   // Entries on disk.
    endView.setUint16(10, this.entries_.length, true);  // Total entries.
    endView.setUint32(12, centralDirSize, true);        // Central dir size.
    endView.setUint32(16, this.offset_, true);          // Central dir offset.
    endView.setUint16(20, 0, true);                     // Comment length.

    const totalSize = this.offset_ + centralDirSize + endRecord.length;
    const result = new Uint8Array(new ArrayBuffer(totalSize));
    let ptr = 0;

    for (const chunk of this.chunks_) {
      result.set(chunk, ptr);
      ptr += chunk.length;
    }
    for (const dir of centralDirs) {
      result.set(dir, ptr);
      ptr += dir.length;
    }
    result.set(endRecord, ptr);

    return result;
  }
}

export const NO_MES_RESPONSE_TEXT = 'No response returned from MES.';

export function buildRecordingExportZip(
    sessionData: SkillRecordingSessionData,
    transcripts: readonly TranscriptEntry[],
    mesResponse: string = ''): Uint8Array<ArrayBuffer> {
  const zip = new ZipWriter();
  const encoder = new TextEncoder();

  const exportedActions = sessionData.actions.map((action, index) => {
    const {screenshotDataUrl, ...rest} = action;
    let screenshotFile: string|null = null;
    const safeUrl = getSafeScreenshotDataUrl(screenshotDataUrl);
    if (safeUrl) {
      const bytes = decodeBase64DataUrl(safeUrl);
      if (bytes && bytes.length > 0) {
        screenshotFile = `action_${index + 1}_screenshot.jpg`;
        zip.addFile(screenshotFile, bytes);
      }
    }
    return {...rest, screenshotFile};
  });

  const trimmedMes = mesResponse.trim();
  const hasValidMesResponse =
      Boolean(trimmedMes && trimmedMes !== NO_MES_RESPONSE_TEXT);

  const payload: Record<string, unknown> = {
    sessionData: {
      ...sessionData,
      actions: exportedActions,
    },
    transcripts,
  };
  if (hasValidMesResponse) {
    payload['mesResponse'] = mesResponse;
  }
  const dataJson = JSON.stringify(
      payload,
      (_key, value) => typeof value === 'bigint' ? value.toString() : value, 2);
  zip.addFile('data.json', encoder.encode(dataJson));

  zip.addFile(
      'prompt.txt', encoder.encode(sessionData.compiledPromptPreview || ''));

  if (hasValidMesResponse) {
    zip.addFile('mes_response.txt', encoder.encode(mesResponse));
  }

  return zip.generate();
}

const MAX_FILENAME_SLUG_LENGTH = 40;

function slugifyFilenamePart(raw: string): string {
  return raw.toLowerCase()
      .replace(/[^a-z0-9]+/g, '-')
      .replace(/^-+|-+$/g, '')
      .slice(0, MAX_FILENAME_SLUG_LENGTH)
      .replace(/-+$/, '');
}

function extractTitleSlug(
    sessionData: SkillRecordingSessionData,
    transcripts: readonly TranscriptEntry[], mesResponse: string): string {
  const trimmedMes = mesResponse.trim();
  if (trimmedMes && trimmedMes !== NO_MES_RESPONSE_TEXT) {
    const firstLine = trimmedMes.split('\n')
                          .map(line => line.trim())
                          .find(line => line.length > 0) ||
        '';
    const cleaned =
        firstLine.replace(/^#+\s*/, '').replace(/^(?:name|title)\s*:\s*/i, '');
    const slug = slugifyFilenamePart(cleaned);
    if (slug) {
      return slug;
    }
  }

  for (const action of sessionData.actions) {
    if (!action.currentUrl) {
      continue;
    }
    try {
      const host = new URL(action.currentUrl).hostname.replace(/^www\./i, '');
      const slug = slugifyFilenamePart(host);
      if (slug) {
        return slug;
      }
    } catch {
      // Ignore malformed URLs.
    }
  }

  const firstTranscript =
      transcripts.find(item => item.isFinal && item.text.trim().length > 0);
  if (firstTranscript) {
    const slug = slugifyFilenamePart(firstTranscript.text);
    if (slug) {
      return slug;
    }
  }

  const firstAction = sessionData.actions[0];
  if (firstAction?.description) {
    const slug = slugifyFilenamePart(firstAction.description);
    if (slug) {
      return slug;
    }
  }

  return '';
}

export function buildRecordingExportFilename(
    sessionData: SkillRecordingSessionData,
    transcripts: readonly TranscriptEntry[], mesResponse: string = '',
    now: Date = new Date()): string {
  const pad = (n: number) => n.toString().padStart(TIME_UNIT_PAD_LENGTH, '0');
  const datePart = `${now.getFullYear()}-${pad(now.getMonth() + 1)}-${
      pad(now.getDate())}_${pad(now.getHours())}-${pad(now.getMinutes())}-${
      pad(now.getSeconds())}`;
  const slug = extractTitleSlug(sessionData, transcripts, mesResponse);
  return slug ? `rnr_${datePart}_${slug}.zip` : `rnr_${datePart}.zip`;
}
