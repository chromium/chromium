// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CalendarEvent} from '../../calendar_data.mojom-webui.js';

import {toJsTimestamp} from './common.js';

const DEFAULT_START_HOUR = 9;
const TIMELINE_SPAN_HOURS = 8;
const TICK_INTERVAL_HOURS = 1;

export interface TimelineWindow {
  windowStartMs: number;
  windowEndMs: number;
  labels: string[];
}

export interface TimelineBlock {
  leftPercent: number;
  widthPercent: number;
  laneIndex: number;
  laneCount: number;
  title: string;
  isExpanded: boolean;
  isPast: boolean;
}

export interface TimelineLayout {
  labels: string[];
  nowPercent: number|null;
  blocks: TimelineBlock[];
}

/**
 * Converts a 24-hour clock hour (0-24) into a short 12-hour label ("1"-"12").
 *
 * Example: formatShortHour(13) -> '1', formatShortHour(0) -> '12'.
 */
export function formatShortHour(hour: number): string {
  const hour12 = hour % 12;
  return String(hour12 === 0 ? 12 : hour12);
}

/**
 * Returns the fractional local wall-clock hour (0-24) for `date`, avoiding
 * elapsed-ms drift on Daylight Saving Time transition days.
 *
 * Example: 2024-07-01 11:30:00 -> 11.5.
 */
function getLocalHourOfDay(date: Date): number {
  return date.getHours() + date.getMinutes() / 60 + date.getSeconds() / 3600 +
      date.getMilliseconds() / 3600000;
}

/**
 * Returns the Unix timestamp in ms for local wall-clock `hour` (0-24) on the
 * same calendar day as `date` (24 resolves to next-day midnight).
 *
 * Example: (2024-07-01 11:30, 9) -> 2024-07-01 09:00:00 in Unix ms.
 */
function getLocalHourTimestampMs(date: Date, hour: number): number {
  return new Date(date.getFullYear(), date.getMonth(), date.getDate(), hour)
      .getTime();
}

/**
 * Picks the 8-hour [startHour, endHour] range in 24-hour time. Defaults to
 * 9 AM-5 PM and shifts earlier or later if `nowHour` is outside that range.
 *
 * Examples:
 *   11.5 -> {startHour: 9, endHour: 17}
 *   7.5  -> {startHour: 7, endHour: 15}
 *   18.5 -> {startHour: 12, endHour: 20}
 */
function getWindowHourBounds(nowHour: number):
    {startHour: number, endHour: number} {
  let startHour = DEFAULT_START_HOUR;
  let endHour = DEFAULT_START_HOUR + TIMELINE_SPAN_HOURS;
  if (nowHour < startHour) {
    startHour = Math.max(0, Math.floor(nowHour));
    endHour = startHour + TIMELINE_SPAN_HOURS;
  } else if (nowHour >= endHour) {
    endHour = Math.min(24, Math.ceil(nowHour + 1));
    startHour = endHour - TIMELINE_SPAN_HOURS;
  }
  return {startHour, endHour};
}

/**
 * Generates hourly tick labels from `startHour` to `endHour`.
 *
 * Example: buildHourLabels(9, 17) ->
 *   ['9', '10', '11', '12', '1', '2', '3', '4', '5'].
 */
function buildHourLabels(startHour: number, endHour: number): string[] {
  const labels: string[] = [];
  for (let hour = startHour; hour <= endHour; hour += TICK_INTERVAL_HOURS) {
    labels.push(formatShortHour(hour));
  }
  return labels;
}

/**
 * Builds the 8-hour timeline window (start/end timestamps and hourly axis
 * labels) for the given current timestamp `nowMs`.
 *
 * Example: 11:00 AM -> 9 AM-5 PM bounds with hourly labels '9' through '5'.
 */
export function getTimelineWindow(nowMs: number): TimelineWindow {
  const now = new Date(nowMs);
  const nowHour = getLocalHourOfDay(now);
  const {startHour, endHour} = getWindowHourBounds(nowHour);

  return {
    windowStartMs: getLocalHourTimestampMs(now, startHour),
    windowEndMs: getLocalHourTimestampMs(now, endHour),
    labels: buildHourLabels(startHour, endHour),
  };
}

/**
 * Maps a duration or offset in milliseconds to a percentage of the window.
 *
 * Example: 2 hours inside an 8-hour window -> 25.
 */
function toWindowPercent(offsetMs: number, windowDurationMs: number): number {
  return (offsetMs / windowDurationMs) * 100;
}

/**
 * Computes the horizontal percentage (0-100) for the current-time indicator,
 * or null if `nowMs` is outside `window`.
 *
 * Example: 11:00 AM in a 9 AM-5 PM window -> 25.
 */
function computeNowPercent(nowMs: number, window: TimelineWindow): number|null {
  if (nowMs < window.windowStartMs || nowMs > window.windowEndMs) {
    return null;
  }
  const windowDurationMs = window.windowEndMs - window.windowStartMs;
  return toWindowPercent(nowMs - window.windowStartMs, windowDurationMs);
}

interface ClippedTimelineEvent {
  index: number;
  startMs: number;
  endMs: number;
  title: string;
  isExpanded: boolean;
  isPast: boolean;
  laneIndex: number;
  laneCount: number;
}

/**
 * Clips a single calendar event to `window`, or returns null if the event does
 * not overlap the window.
 */
function clipTimelineEvent(
    event: CalendarEvent, index: number, expandedEventIndex: number,
    doubleBookedIndices: number[], nowMs: number,
    window: TimelineWindow): ClippedTimelineEvent|null {
  const rawEndMs = toJsTimestamp(event.endTime);
  const startMs =
      Math.max(window.windowStartMs, toJsTimestamp(event.startTime));
  const endMs = Math.min(window.windowEndMs, rawEndMs);
  if (endMs <= startMs) {
    return null;
  }

  const isExpanded =
      index === expandedEventIndex || doubleBookedIndices.includes(index);
  return {
    index,
    startMs,
    endMs,
    title: event.title,
    isExpanded,
    isPast: !isExpanded && rawEndMs <= nowMs,
    laneIndex: 0,
    laneCount: 1,
  };
}

/**
 * Packs a single connected cluster of overlapping clipped events into the
 * minimum number of horizontal lanes and stamps `laneIndex` / `laneCount` on
 * each entry.
 */
function assignClusterLanes(cluster: ClippedTimelineEvent[]) {
  const laneEndMs: number[] = [];
  for (const entry of cluster) {
    let assignedLane = laneEndMs.findIndex(endMs => endMs <= entry.startMs);
    if (assignedLane === -1) {
      assignedLane = laneEndMs.length;
      laneEndMs.push(entry.endMs);
    } else {
      laneEndMs[assignedLane] = entry.endMs;
    }
    entry.laneIndex = assignedLane;
  }
  const laneCount = laneEndMs.length;
  for (const entry of cluster) {
    entry.laneCount = laneCount;
  }
}

/**
 * Groups overlapping clipped events into connected clusters so non-overlapping
 * blocks stay full-height while overlapping blocks split into stacked lanes.
 */
function assignLanes(
    entries: ClippedTimelineEvent[], expandedEventIndex: number) {
  if (entries.length === 0) {
    return;
  }

  const sorted = [...entries].sort((a, b) => {
    if (a.startMs !== b.startMs) {
      return a.startMs - b.startMs;
    }
    if (a.index === expandedEventIndex) {
      return -1;
    }
    if (b.index === expandedEventIndex) {
      return 1;
    }
    return a.index - b.index;
  });

  let cluster: ClippedTimelineEvent[] = [sorted[0]!];
  let clusterEndMs = sorted[0]!.endMs;
  for (let i = 1; i < sorted.length; i++) {
    const entry = sorted[i]!;
    if (entry.startMs < clusterEndMs) {
      cluster.push(entry);
      clusterEndMs = Math.max(clusterEndMs, entry.endMs);
    } else {
      assignClusterLanes(cluster);
      cluster = [entry];
      clusterEndMs = entry.endMs;
    }
  }
  assignClusterLanes(cluster);
}

/**
 * Computes the full timeline layout (hourly labels, current-time marker
 * position, and visible event blocks) for `<ntp-calendar-timeline>`.
 *
 * Example: at 11:00 AM with a 10:30-11:30 expanded event titled 'Sync' ->
 *   {
 *     labels: ['9', '10', '11', '12', '1', '2', '3', '4', '5'],
 *     nowPercent: 25,
 *     blocks: [{
 *       leftPercent: 18.75,
 *       widthPercent: 12.5,
 *       laneIndex: 0,
 *       laneCount: 1,
 *       title: 'Sync',
 *       isExpanded: true,
 *       isPast: false,
 *     }],
 *   }
 */
export function computeTimelineLayout(
    events: CalendarEvent[], expandedEventIndex: number, nowMs: number,
    doubleBookedIndices: number[] = []): TimelineLayout {
  const window = getTimelineWindow(nowMs);
  const clippedEvents: ClippedTimelineEvent[] = [];
  for (let i = 0; i < events.length; i++) {
    const clipped = clipTimelineEvent(
        events[i]!, i, expandedEventIndex, doubleBookedIndices, nowMs, window);
    if (clipped) {
      clippedEvents.push(clipped);
    }
  }

  assignLanes(clippedEvents, expandedEventIndex);

  const windowDurationMs = window.windowEndMs - window.windowStartMs;
  const blocks: TimelineBlock[] = clippedEvents.map(entry => ({
    leftPercent:
        toWindowPercent(entry.startMs - window.windowStartMs, windowDurationMs),
    widthPercent:
        toWindowPercent(entry.endMs - entry.startMs, windowDurationMs),
    laneIndex: entry.laneIndex,
    laneCount: entry.laneCount,
    title: entry.title,
    isExpanded: entry.isExpanded,
    isPast: entry.isPast,
  }));

  return {
    labels: window.labels,
    nowPercent: computeNowPercent(nowMs, window),
    blocks,
  };
}
