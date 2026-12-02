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
