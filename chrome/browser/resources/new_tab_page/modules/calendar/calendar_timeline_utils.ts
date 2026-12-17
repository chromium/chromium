// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CalendarEvent} from '../../calendar_data.mojom-webui.js';

import {toJsTimestamp} from './common.js';

const HOURS_BEFORE_ANCHOR = 1;
const HOURS_PER_COLUMN = 8;
const TICK_INTERVAL_HOURS = 2;

export interface TimelineTick {
  label: string;
  positionPercent: number;
  isDayBoundary: boolean;
}

export interface TimelineWindow {
  windowStartMs: number;
  windowEndMs: number;
  ticks: TimelineTick[];
  dayBoundaryPercents: number[];
}

export interface TimelineBlock {
  leftPercent: number;
  widthPercent: number;
  laneIndex: number;
  laneCount: number;
  title: string;
  timeRange: string;
  isExpanded: boolean;
  isPast: boolean;
}

export interface TimelineLayout {
  ticks: TimelineTick[];
  dayBoundaryPercents: number[];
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
 * Formats the short localized weekday name for `date` (e.g. "Tue").
 */
function formatShortWeekday(date: Date): string {
  return Intl.DateTimeFormat(undefined, {weekday: 'short'}).format(date);
}

/**
 * Returns the Unix timestamp in ms for local wall-clock `hour` relative to the
 * calendar day of `date` (values < 0 or >= 24 roll cleanly across days).
 *
 * Example: (2024-07-01 11:30, 9) -> 2024-07-01 09:00:00 in Unix ms.
 */
function getLocalHourTimestampMs(date: Date, hour: number): number {
  return new Date(date.getFullYear(), date.getMonth(), date.getDate(), hour)
      .getTime();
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
 * Builds the rolling timeline window starting 1 hour before the current hour
 * and spanning `1 + 8 * colSpan` hours (9h at 1x1, 17h at 2x1, 25h at 3x1,
 * 33h at 4x1), with even-hour axis ticks and short weekday labels at midnight.
 *
 * Example: Mon 10:15 AM at colSpan=1 -> 9:00 AM-6:00 PM with ticks
 *   10, 12, 2, 4, 6.
 */
export function getTimelineWindow(
    nowMs: number, colSpan: number = 1): TimelineWindow {
  const now = new Date(nowMs);
  const effectiveColSpan =
      Number.isFinite(colSpan) ? Math.max(1, Math.floor(colSpan)) : 1;
  const totalHours = HOURS_BEFORE_ANCHOR + HOURS_PER_COLUMN * effectiveColSpan;
  const startHour = now.getHours() - HOURS_BEFORE_ANCHOR;
  const endHour = startHour + totalHours;

  const windowStartMs = getLocalHourTimestampMs(now, startHour);
  const windowEndMs = getLocalHourTimestampMs(now, endHour);
  const windowDurationMs = windowEndMs - windowStartMs;

  const ticks: TimelineTick[] = [];
  const dayBoundaryPercents: number[] = [];
  let prevTickMs: number|null = null;
  for (let hour = startHour; hour <= endHour; hour++) {
    const tickDate =
        new Date(now.getFullYear(), now.getMonth(), now.getDate(), hour);
    const tickMs = tickDate.getTime();
    if (tickMs === prevTickMs) {
      continue;
    }
    prevTickMs = tickMs;

    const localHour = tickDate.getHours();
    if (localHour % TICK_INTERVAL_HOURS !== 0) {
      continue;
    }

    const positionPercent =
        toWindowPercent(tickMs - windowStartMs, windowDurationMs);
    const isDayBoundary = localHour === 0;
    ticks.push({
      label: isDayBoundary ? formatShortWeekday(tickDate) :
                             formatShortHour(localHour),
      positionPercent,
      isDayBoundary,
    });
    if (isDayBoundary && positionPercent > 0 && positionPercent < 100) {
      dayBoundaryPercents.push(positionPercent);
    }
  }

  return {
    windowStartMs,
    windowEndMs,
    ticks,
    dayBoundaryPercents,
  };
}

/**
 * Computes the horizontal percentage (0-100) for the current-time indicator,
 * or null if `nowMs` is outside `window`.
 *
 * Example: 10:15 AM in a 9:00 AM-6:00 PM window -> ~13.89.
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
  timeRange: string;
  isExpanded: boolean;
  isPast: boolean;
  laneIndex: number;
  laneCount: number;
}

/**
 * Formats an event's unclipped start and end timestamps as a locale-aware
 * short time range (e.g. "10:30 – 11:00 AM").
 */
function formatEventTimeRange(startMs: number, endMs: number): string {
  return Intl.DateTimeFormat(undefined, {timeStyle: 'short'})
      .formatRange(new Date(startMs), new Date(endMs));
}

/**
 * Clips a single calendar event to `window`, or returns null if the event does
 * not overlap the window.
 */
function clipTimelineEvent(
    event: CalendarEvent, index: number, expandedEventIndex: number,
    doubleBookedIndices: number[], nowMs: number,
    window: TimelineWindow): ClippedTimelineEvent|null {
  const rawStartMs = toJsTimestamp(event.startTime);
  const rawEndMs = toJsTimestamp(event.endTime);
  const startMs = Math.max(window.windowStartMs, rawStartMs);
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
    timeRange: formatEventTimeRange(rawStartMs, rawEndMs),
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
 * Computes the full timeline layout (axis ticks, midnight day dividers,
 * current-time marker position, and visible event blocks) for
 * `<ntp-calendar-timeline>`.
 */
export function computeTimelineLayout(
    events: CalendarEvent[], expandedEventIndex: number, nowMs: number,
    doubleBookedIndices: number[] = [], colSpan: number = 1): TimelineLayout {
  const window = getTimelineWindow(nowMs, colSpan);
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
  const blocks: TimelineBlock[] = clippedEvents.map(
      entry => ({
        leftPercent: toWindowPercent(
            entry.startMs - window.windowStartMs, windowDurationMs),
        widthPercent:
            toWindowPercent(entry.endMs - entry.startMs, windowDurationMs),
        laneIndex: entry.laneIndex,
        laneCount: entry.laneCount,
        title: entry.title,
        timeRange: entry.timeRange,
        isExpanded: entry.isExpanded,
        isPast: entry.isPast,
      }));

  return {
    ticks: window.ticks,
    dayBoundaryPercents: window.dayBoundaryPercents,
    nowPercent: computeNowPercent(nowMs, window),
    blocks,
  };
}
