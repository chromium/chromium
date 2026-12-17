// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The canvas timeline of chrome://ttc-internals.

import {playRange} from './audio.js';
import {isLive, markTimelineDirty, sessionNowMs, state} from './state.js';
import {AudioStream, ToolEffect, ToolStatus} from './ttc_debug.mojom-webui.js';
import type {TimelineEvent} from './ttc_debug.mojom-webui.js';
import {$, formatClock, toMs, TOOL_STATUS_NAME, toolEffectText} from './util.js';

interface Lane {
  id: string;
  label: string;
  height: number;
}

interface HoverTarget {
  x: number;
  // The right end of a target that is a bar. A point if not set.
  xEnd?: number;
  // Null for a target that spans the height of the plot.
  y: number|null;
  label: string;
}

const LANES: Lane[] = [
  {id: 'mic', label: 'Mic level', height: 70},
  {id: 'sent', label: 'Sent', height: 22},
  {id: 'frames', label: 'Server frames', height: 40},
  // Server audio as it arrived, not as it played: see drawEventMarks().
  {id: 'out', label: 'Audio received', height: 70},
  {id: 'tools', label: 'Tool calls', height: 32},
  {id: 'issues', label: 'Problems', height: 24},
];
// Space between the lane labels and the plot.
const LABEL_PADDING = 16;
const AXIS_HEIGHT = 20;
const MIN_SPAN_MS = 3000;
const MAX_SPAN_MS = 2 * 60 * 60 * 1000;
const ZOOM_STEP = 1.5;
// Fraction of the visible span moved by the pan buttons.
const PAN_STEP = 0.5;
const MIN_THUMB_PX = 24;
const MIC_LEVEL_SCALE = 1.6;
// How often the browser reports the mic level, and so how wide a bar of the
// mic lane is: TtcDebugSession::kChunkDuration.
const MIC_LEVEL_INTERVAL_MS = 40;
// How wide a bar of the audio received lane is, as session time.
const OUTPUT_BAR_MS = 50;
// How much input audio a click on the mic lane plays.
const CLICK_PLAY_MS = 8000;
// The scrollbar's ARIA values are rounded to this, so that screen readers are
// not told about every frame of a live session.
const ARIA_STEP_MS = 1000;

const SEVERITIES = new Set(['error', 'warning', 'info']);
const SEVERITY_COLORS: Record<string, string> = {
  error: '#d93025',
  warning: '#f9ab00',
  info: '#1a73e8',
};
const TOOL_STATUS_COLORS: Record<ToolStatus, string> = {
  [ToolStatus.kPending]: '#80868b',
  [ToolStatus.kRunning]: '#1a73e8',
  [ToolStatus.kOk]: '#188038',
  [ToolStatus.kError]: '#d93025',
  [ToolStatus.kRejected]: '#d93025',
  [ToolStatus.kInterrupted]: '#e37400',
};
const MUTED_COLOR = 'rgba(95, 99, 104, 0.25)';
const CONTEXT_SENT_COLOR = '#a142f4';
const FRAME_COLORS: Record<string, string> = {
  transcript: '#188038',
  turn_complete: '#9334e6',
  tool_call: '#12b5cb',
  server_error: '#d93025',
  interrupted: '#e37400',
  session_status: '#5f6368',
  go_away: '#d93025',
  journal: '#bdc1c6',
  other: '#80868b',
};
// Kinds drawn as full-height markers.
const MARKER_COLORS: Record<string, string> = {
  no_response_suspected: '#d93025',
  error: '#d93025',
  transport: '#80868b',
  turn_complete: '#9334e6',
  interrupted: '#e37400',
  session_started: '#188038',
  audio_cap_reached: '#e37400',
  items_truncated: '#e37400',
  session_ended: '#202124',
};

let canvas: HTMLCanvasElement;
let ctx: CanvasRenderingContext2D;
let hoverTargets: HoverTarget[] = [];
let drag: {pointerId: number, startX: number, startEnd: number, moved: boolean}|
    null = null;
// Where the plot is on the canvas, right of the lane labels, and the session
// time at its left edge. Set on each draw.
let plotLeft = 96;
let plotWidth = 1;
let viewStart = 0;

// The severity of an "issue" timeline event, whose label is
// "<severity>: <title>". Empty if the label has no known severity.
export function issueSeverity(event: TimelineEvent): string {
  const separator = event.label.indexOf(':');
  const severity = separator < 0 ? '' : event.label.slice(0, separator);
  return SEVERITIES.has(severity) ? severity : '';
}

function setAttributeIfChanged(node: HTMLElement, name: string, value: string) {
  if (node.getAttribute(name) !== value) {
    node.setAttribute(name, value);
  }
}

function roundForAria(ms: number): number {
  return Math.round(ms / ARIA_STEP_MS) * ARIA_STEP_MS;
}

function lane(id: string): Lane {
  const found = LANES.find(l => l.id === id);
  if (!found) {
    throw new Error(`Unknown lane ${id}`);
  }
  return found;
}

function laneTop(id: string): number {
  let top = 0;
  for (const l of LANES) {
    if (l.id === id) {
      return top;
    }
    top += l.height;
  }
  return top;
}

function niceStep(ms: number): number {
  for (const step
           of [500, 1000, 2000, 5000, 10000, 15000, 30000, 60000, 120000,
               300000]) {
    if (step >= ms) {
      return step;
    }
  }
  return 600000;
}

// The session time at `clientX`, as of the last draw: the inverse of
// timeToX().
function timeAtX(clientX: number): number {
  const x = clientX - canvas.getBoundingClientRect().left;
  return viewStart + (x - plotLeft) / plotWidth * state.viewSpanMs;
}

function formatSpan(ms: number): string {
  const seconds = ms / 1000;
  if (seconds < 60) {
    return `${seconds < 10 ? seconds.toFixed(1) : Math.round(seconds)} s`;
  }
  const minutes = seconds / 60;
  return minutes < 60 ? `${minutes.toFixed(minutes < 10 ? 1 : 0)} min` :
                        `${(minutes / 60).toFixed(1)} h`;
}

// Length of the range the view can pan over: the session so far (all of it
// once it ended), or the visible span if the session is shorter.
function totalMs(): number {
  return Math.max(sessionNowMs(), state.viewSpanMs);
}

// Keeps the view inside [0, totalMs()].
function clampView() {
  state.viewEndMs =
      Math.min(totalMs(), Math.max(state.viewSpanMs, state.viewEndMs));
}

// Follows the present again once the view reaches the end of a live session.
function maybeResumeLive() {
  if (isLive() && state.viewEndMs >= sessionNowMs() - 1) {
    setLive(true);
  }
}

function updateControls() {
  const label = formatSpan(state.viewSpanMs);
  const zoomLabel = $('zoom-label');
  if (zoomLabel.textContent !== label) {
    zoomLabel.textContent = label;
  }
  const total = totalMs();
  const start = state.viewEndMs - state.viewSpanMs;
  const atEnd = state.live || state.viewEndMs >= total - 1;
  $<HTMLButtonElement>('zoom-in').disabled = state.viewSpanMs <= MIN_SPAN_MS;
  $<HTMLButtonElement>('zoom-out').disabled = state.viewSpanMs >= MAX_SPAN_MS;
  $<HTMLButtonElement>('pan-left').disabled = start <= 1;
  $<HTMLButtonElement>('pan-right').disabled = atEnd;

  // The scrollbar sits under the plot; its thumb is the visible window.
  const track = $('timeline-scrollbar');
  const thumb = $('timeline-thumb');
  track.style.marginLeft = `${plotLeft}px`;
  const fraction = Math.min(1, state.viewSpanMs / total);
  const {thumbWidth, travel} = thumbGeometry();
  const position = total > state.viewSpanMs ?
      Math.max(0, start) / (total - state.viewSpanMs) :
      0;
  thumb.style.width = `${thumbWidth}px`;
  thumb.style.left = `${position * travel}px`;
  track.classList.toggle('full', fraction >= 1);
  const ariaStart = roundForAria(Math.max(0, start));
  setAttributeIfChanged(
      track, 'aria-valuemax',
      String(roundForAria(Math.max(0, total - state.viewSpanMs))));
  setAttributeIfChanged(track, 'aria-valuenow', String(ariaStart));
  setAttributeIfChanged(
      track, 'aria-valuetext',
      `${formatClock(ariaStart)} to ` +
          `${formatClock(roundForAria(state.viewEndMs))}`);
}

// Thumb width (at least MIN_THUMB_PX) and how far it can move, in pixels.
function thumbGeometry(): {thumbWidth: number, travel: number} {
  const trackWidth = $('timeline-scrollbar').clientWidth;
  const fraction = Math.min(1, state.viewSpanMs / totalMs());
  const thumbWidth =
      Math.min(trackWidth, Math.max(MIN_THUMB_PX, fraction * trackWidth));
  return {thumbWidth, travel: Math.max(0, trackWidth - thumbWidth)};
}

// Shows the window starting at `startMs`.
function scrollViewTo(startMs: number) {
  setLive(false);
  state.viewEndMs = startMs + state.viewSpanMs;
  clampView();
  maybeResumeLive();
  markTimelineDirty();
  updateControls();
}

// Zooms by `factor` (> 1 zooms out), keeping the right edge when following
// the present and the center otherwise.
function zoomBy(factor: number) {
  const newSpan =
      Math.min(MAX_SPAN_MS, Math.max(MIN_SPAN_MS, state.viewSpanMs * factor));
  if (!state.live) {
    const center = state.viewEndMs - state.viewSpanMs / 2;
    state.viewEndMs = center + newSpan / 2;
  }
  state.viewSpanMs = newSpan;
  clampView();
  markTimelineDirty();
  updateControls();
}

// Moves the view by `fraction` of its span; negative is earlier.
function panBy(fraction: number) {
  scrollViewTo(
      state.viewEndMs - state.viewSpanMs + fraction * state.viewSpanMs);
}

// Shows the whole session.
function fitAll() {
  setLive(false);
  state.viewSpanMs =
      Math.min(MAX_SPAN_MS, Math.max(MIN_SPAN_MS, sessionNowMs() * 1.02));
  state.viewEndMs = state.viewSpanMs;
  markTimelineDirty();
  updateControls();
}

export function setLive(live: boolean) {
  state.live = live;
  const toggle = $('live-toggle');
  toggle.textContent = live ? 'Pause' : 'Live';
  toggle.title = live ? 'Stop following the present' : 'Follow the present';
  markTimelineDirty();
}

// Pauses the timeline and centers it on `ms`.
export function jumpToTime(ms: number) {
  setLive(false);
  state.viewEndMs = ms + state.viewSpanMs / 2;
  clampView();
  markTimelineDirty();
  canvas.scrollIntoView({behavior: 'smooth', block: 'center'});
}

// The x coordinate of session time `t` on the canvas.
function timeToX(t: number): number {
  return plotLeft + (t - viewStart) / state.viewSpanMs * plotWidth;
}

// Whether `t` is in view, or close enough for a mark at `t` to reach into it.
function isVisible(t: number): boolean {
  return t >= viewStart - 1000 && t <= state.viewEndMs + 1000;
}

// Sizes the canvas bitmap to its box and the device pixel ratio, and clears
// it. Returns the size of the canvas in CSS pixels.
function resizeCanvas(): {width: number, height: number} {
  const pixelRatio = window.devicePixelRatio || 1;
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  if (canvas.width !== Math.round(width * pixelRatio) ||
      canvas.height !== Math.round(height * pixelRatio)) {
    canvas.width = Math.round(width * pixelRatio);
    canvas.height = Math.round(height * pixelRatio);
  }
  ctx.setTransform(pixelRatio, 0, 0, pixelRatio, 0, 0);
  ctx.clearRect(0, 0, width, height);
  return {width, height};
}

// Draws the lane labels in a column sized to fit them, and sets `plotLeft`
// to where that column ends.
function drawLaneLabels() {
  ctx.font = '12px Roboto, system-ui, sans-serif';
  ctx.textBaseline = 'middle';
  plotLeft = Math.ceil(
      Math.max(...LANES.map(l => ctx.measureText(l.label).width)) + 4 +
      LABEL_PADDING);
  ctx.fillStyle = '#5f6368';
  for (const l of LANES) {
    ctx.fillText(l.label, 4, laneTop(l.id) + l.height / 2);
  }
}

function drawLaneBackgrounds() {
  for (const l of LANES) {
    ctx.fillStyle = '#f8f9fa';
    ctx.fillRect(plotLeft, laneTop(l.id) + 1, plotWidth, l.height - 2);
  }
}

// Shades the mic lane where speech was detected.
function drawSpeechRegions() {
  const micTop = laneTop('mic');
  const micHeight = lane('mic').height;
  let speechStart: number|null = null;
  ctx.fillStyle = 'rgba(26, 115, 232, 0.12)';
  for (const event of state.events) {
    if (event.kind === 'speech_start') {
      speechStart = event.tMs;
    } else if (event.kind === 'speech_end' && speechStart !== null) {
      ctx.fillRect(
          timeToX(speechStart), micTop,
          timeToX(event.tMs) - timeToX(speechStart), micHeight);
      speechStart = null;
    }
  }
  if (speechStart !== null && state.snapshot && state.snapshot.speaking) {
    ctx.fillRect(
        timeToX(speechStart), micTop,
        timeToX(sessionNowMs()) - timeToX(speechStart), micHeight);
  }
}

// Shades the mic lane while capture was muted (e.g. a hardware mute switch).
function drawMutedRegions() {
  const micTop = laneTop('mic');
  const micHeight = lane('mic').height;
  let mutedStart: number|null = null;
  ctx.fillStyle = MUTED_COLOR;
  const fillMuted = (start: number, end: number) => {
    ctx.fillRect(
        timeToX(start), micTop, timeToX(end) - timeToX(start), micHeight);
  };
  for (const event of state.events) {
    if (event.kind !== 'capture_muted') {
      continue;
    }
    if (event.value && mutedStart === null) {
      mutedStart = event.tMs;
    } else if (!event.value && mutedStart !== null) {
      fillMuted(mutedStart, event.tMs);
      mutedStart = null;
    }
    if (isVisible(event.tMs)) {
      hoverTargets.push({
        x: timeToX(event.tMs),
        y: micTop + micHeight / 2,
        label: `${formatClock(event.tMs)} mic ` +
            (event.value ? 'muted' : 'unmuted'),
      });
    }
  }
  if (mutedStart !== null) {
    fillMuted(mutedStart, sessionNowMs());
  }
}

// Draws the events that are single marks in their lane, such as mic levels.
function drawEventMarks() {
  const micTop = laneTop('mic');
  const micHeight = lane('mic').height;
  const sentTop = laneTop('sent');
  const sentHeight = lane('sent').height;
  const framesTop = laneTop('frames');
  const framesHeight = lane('frames').height;
  const outTop = laneTop('out');
  const outHeight = lane('out').height;
  const barWidth =
      Math.max(1, MIC_LEVEL_INTERVAL_MS / state.viewSpanMs * plotWidth - 0.5);
  const outBarWidth = Math.max(1, OUTPUT_BAR_MS / state.viewSpanMs * plotWidth);

  for (const event of state.events) {
    if (!isVisible(event.tMs)) {
      continue;
    }
    const ex = timeToX(event.tMs);
    switch (event.kind) {
      case 'mic_level': {
        const h = Math.min(1, Math.sqrt(event.value) * MIC_LEVEL_SCALE) *
            (micHeight - 4);
        ctx.fillStyle = event.value < 1e-4 ? '#dadce0' : '#1a73e8';
        ctx.fillRect(
            ex - barWidth, micTop + micHeight - 2 - Math.max(1, h), barWidth,
            Math.max(1, h));
        break;
      }
      case 'chunk_sent':
        ctx.fillStyle = '#5f6368';
        ctx.fillRect(ex - 0.5, sentTop + 5, 1, sentHeight - 10);
        break;
      case 'frame_dropped':
        ctx.fillStyle = '#d93025';
        ctx.fillRect(ex - 1, sentTop + 2, 2, sentHeight - 4);
        hoverTargets.push({x: ex, y: sentTop + 11, label: 'frame dropped'});
        break;
      // One bar per chunk of server audio, when it arrived. The server sends
      // faster than real time, and audio discarded on barge-in is still
      // drawn; the turns' Reply buttons and the WAV export play what was
      // kept.
      case 'output_level': {
        const h = Math.min(1, Math.sqrt(event.value) * MIC_LEVEL_SCALE) *
            (outHeight - 4);
        ctx.fillStyle = '#e8710a';
        ctx.fillRect(
            ex, outTop + outHeight - 2 - Math.max(1, h), outBarWidth,
            Math.max(1, h));
        break;
      }
      case 'server_frame': {
        const kind = event.label.split(':')[0] || 'other';
        const cy = framesTop + framesHeight / 2;
        const size = kind === 'journal' ? 3 : 5;
        ctx.fillStyle = FRAME_COLORS[kind] || FRAME_COLORS['other']!;
        ctx.beginPath();
        ctx.moveTo(ex, cy - size);
        ctx.lineTo(ex + size, cy);
        ctx.lineTo(ex, cy + size);
        ctx.lineTo(ex - size, cy);
        ctx.fill();
        // A transcript's frame is explained by its transcript event.
        if (kind !== 'transcript') {
          hoverTargets.push({
            x: ex,
            y: cy,
            label: `${formatClock(event.tMs)} ${event.label}`
          });
        }
        break;
      }
      case 'context_sent':
        ctx.fillStyle = CONTEXT_SENT_COLOR;
        ctx.fillRect(ex - 0.5, framesTop + 2, 1, framesHeight - 4);
        hoverTargets.push({
          x: ex,
          y: framesTop + framesHeight / 2,
          label: `${formatClock(event.tMs)} context sent: ${event.label}`,
        });
        break;
      case 'transcript_in':
      case 'transcript_out':
        hoverTargets.push({
          x: ex,
          y: framesTop + framesHeight / 2,
          label: `${event.kind === 'transcript_in' ? 'You' : 'TTC'}: ` +
              event.label,
        });
        break;
      default:
        break;
    }
  }
}

// Draws each tool call as a bar from the request to the result, with the
// effect at the end.
function drawToolCalls() {
  const toolsTop = laneTop('tools');
  const toolsHeight = lane('tools').height;
  for (const call of state.toolCalls.values()) {
    const start = toMs(call.receivedTime);
    const running = call.status === ToolStatus.kPending ||
        call.status === ToolStatus.kRunning;
    // A call cut off by the end of the session never finished; it ends where
    // the session ended.
    const end =
        call.finishedTime !== null ? toMs(call.finishedTime) : sessionNowMs();
    if (end < viewStart - 1000 || start > state.viewEndMs + 1000) {
      continue;
    }
    const x0 = timeToX(start);
    const x1 = Math.max(x0 + 3, timeToX(end));
    const top = toolsTop + 6;
    const barHeight = toolsHeight - 12;
    ctx.fillStyle = TOOL_STATUS_COLORS[call.status];
    ctx.globalAlpha = running ? 0.5 : 0.85;
    ctx.fillRect(x0, top, x1 - x0, barHeight);
    ctx.globalAlpha = 1;
    if (call.effect === ToolEffect.kNoEffect) {
      ctx.strokeStyle = '#d93025';
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(x1 + 2, top);
      ctx.lineTo(x1 + 2 + barHeight, top + barHeight);
      ctx.moveTo(x1 + 2 + barHeight, top);
      ctx.lineTo(x1 + 2, top + barHeight);
      ctx.stroke();
      ctx.lineWidth = 1;
    }
    if (x1 - x0 > 40) {
      ctx.fillStyle = 'white';
      ctx.fillText(call.name, x0 + 3, top + barHeight / 2);
    }
    hoverTargets.push({
      x: x0,
      xEnd: x1,
      y: toolsTop + toolsHeight / 2,
      label: `#${call.id} ${call.name}: ${TOOL_STATUS_NAME[call.status]}` +
          (call.resultCode && call.resultCode !== 'kOk' ?
               ` (${call.resultCode})` :
               '') +
          `, effect ${toolEffectText(call.effect)}` +
          (call.effectDetail ? ` (${call.effectDetail})` : ''),
    });
  }
}

// Draws the actor journal entries as ticks under the tool bars.
function drawActorSteps() {
  const toolsTop = laneTop('tools');
  const toolsHeight = lane('tools').height;
  for (const event of state.events) {
    if (event.kind !== 'actor' || !isVisible(event.tMs)) {
      continue;
    }
    const ex = timeToX(event.tMs);
    ctx.fillStyle = event.value ? '#d93025' : '#5f6368';
    ctx.fillRect(ex - 0.5, toolsTop + toolsHeight - 6, 1, 5);
    hoverTargets.push({
      x: ex,
      y: toolsTop + toolsHeight - 3,
      label: `${formatClock(event.tMs)} actor: ${event.label}`,
    });
  }
}

// Draws the problems as they were raised.
function drawIssues() {
  const issuesTop = laneTop('issues');
  const issuesHeight = lane('issues').height;
  for (const event of state.events) {
    if (event.kind !== 'issue' || !isVisible(event.tMs)) {
      continue;
    }
    const ex = timeToX(event.tMs);
    const cy = issuesTop + issuesHeight / 2;
    const severity = issueSeverity(event);
    ctx.fillStyle = SEVERITY_COLORS[severity] || '#80868b';
    ctx.beginPath();
    ctx.arc(ex, cy, 5, 0, 2 * Math.PI);
    ctx.fill();
    hoverTargets.push(
        {x: ex, y: cy, label: `${formatClock(event.tMs)} ${event.label}`});
  }
}

// Draws the events that are full-height markers, down to `plotHeight`.
function drawMarkers(plotHeight: number) {
  for (const event of state.events) {
    const color = MARKER_COLORS[event.kind];
    if (!color || !isVisible(event.tMs)) {
      continue;
    }
    const ex = timeToX(event.tMs);
    ctx.strokeStyle = color;
    ctx.setLineDash(event.kind === 'turn_complete' ? [2, 3] : [5, 3]);
    ctx.beginPath();
    ctx.moveTo(ex, 0);
    ctx.lineTo(ex, plotHeight);
    ctx.stroke();
    ctx.setLineDash([]);
    hoverTargets.push({
      x: ex,
      y: null,
      label: `${formatClock(event.tMs)} ${event.kind.replaceAll('_', ' ')}` +
          (event.label ? `: ${event.label}` : ''),
    });
  }
}

// Draws the time axis: grid lines down to `plotHeight`, and the times below
// them.
function drawTimeAxis(plotHeight: number) {
  const step = niceStep(state.viewSpanMs / 8);
  ctx.fillStyle = '#5f6368';
  ctx.strokeStyle = '#e8eaed';
  ctx.textBaseline = 'top';
  for (let t = Math.max(0, Math.ceil(viewStart / step) * step);
       t <= state.viewEndMs; t += step) {
    const ex = timeToX(t);
    ctx.beginPath();
    ctx.moveTo(ex, 0);
    ctx.lineTo(ex, plotHeight);
    ctx.stroke();
    ctx.fillText(formatClock(t), ex + 2, plotHeight + 4);
  }
}

export function drawTimeline() {
  const {width, height} = resizeCanvas();
  hoverTargets = [];

  if (state.live) {
    state.viewEndMs = Math.max(state.viewSpanMs, sessionNowMs());
  } else {
    clampView();
  }
  viewStart = state.viewEndMs - state.viewSpanMs;
  drawLaneLabels();
  plotWidth = Math.max(1, width - plotLeft);

  // Everything else stays inside the plot, never over the labels.
  ctx.save();
  ctx.beginPath();
  ctx.rect(plotLeft, 0, plotWidth, height);
  ctx.clip();
  drawLaneBackgrounds();
  drawSpeechRegions();
  drawMutedRegions();
  drawEventMarks();
  drawToolCalls();
  drawActorSteps();
  drawIssues();
  const plotHeight = height - AXIS_HEIGHT;
  drawMarkers(plotHeight);
  drawTimeAxis(plotHeight);
  ctx.restore();
  updateControls();
}

function updateTooltip(e: MouseEvent) {
  const rect = canvas.getBoundingClientRect();
  const mx = e.clientX - rect.left;
  const my = e.clientY - rect.top;
  let best: HoverTarget|null = null;
  let bestDistance = 8;
  for (const target of hoverTargets) {
    const xEnd = target.xEnd ?? target.x;
    if (xEnd < plotLeft) {
      continue;
    }
    // How far the pointer is from the target, sideways. A target in another
    // lane is out of reach, and a full-height one yields to a target in the
    // pointer's lane at the same place.
    const dx = Math.max(Math.max(target.x, plotLeft) - mx, mx - xEnd, 0);
    const dy = target.y === null ? 0.5 : Math.abs(target.y - my) > 30 ? 100 : 0;
    const distance = dx + dy;
    if (distance < bestDistance) {
      best = target;
      bestDistance = distance;
    }
  }
  const tooltip = $('tooltip');
  if (!best) {
    tooltip.hidden = true;
    return;
  }
  tooltip.hidden = false;
  tooltip.textContent = best.label;
  const card = canvas.parentElement!.getBoundingClientRect();
  // Kept inside the card. Measured at the left edge, where it has room.
  tooltip.style.left = '0';
  const maxLeft = card.width - tooltip.offsetWidth - 8;
  tooltip.style.left =
      `${Math.max(0, Math.min(e.clientX - card.left + 12, maxLeft))}px`;
  tooltip.style.top = `${e.clientY - card.top + 14}px`;
}

// Wires up drag to pan (mouse, pen or touch), hover, click-to-play, the zoom
// and pan buttons and the scrollbar. The mouse wheel is left to scroll the
// page.
export function initTimeline() {
  canvas = $<HTMLCanvasElement>('timeline');
  ctx = canvas.getContext('2d')!;

  canvas.addEventListener('pointerdown', (e: PointerEvent) => {
    if (e.button !== 0) {
      return;
    }
    drag = {
      pointerId: e.pointerId,
      startX: e.clientX,
      startEnd: state.viewEndMs,
      moved: false,
    };
    canvas.setPointerCapture(e.pointerId);
    canvas.style.cursor = 'grabbing';
  });

  canvas.addEventListener('pointermove', (e: PointerEvent) => {
    if (drag && e.pointerId === drag.pointerId) {
      const rect = canvas.getBoundingClientRect();
      const dx = e.clientX - drag.startX;
      if (Math.abs(dx) > 3) {
        drag.moved = true;
        setLive(false);
      }
      if (drag.moved) {
        state.viewEndMs = drag.startEnd -
            dx / Math.max(1, rect.width - plotLeft) * state.viewSpanMs;
        clampView();
        markTimelineDirty();
      }
      return;
    }
    if (e.pointerType === 'mouse') {
      updateTooltip(e);
    }
  });

  const endDrag = (e: PointerEvent, cancelled: boolean) => {
    if (!drag || e.pointerId !== drag.pointerId) {
      return;
    }
    const moved = drag.moved;
    const wasClick = !moved && !cancelled;
    drag = null;
    canvas.style.cursor = 'grab';
    // A click leaves a paused timeline paused.
    if (moved) {
      maybeResumeLive();
    }
    if (!wasClick) {
      return;
    }
    const rect = canvas.getBoundingClientRect();
    const y = e.clientY - rect.top;
    const micTop = laneTop('mic');
    if (y >= micTop && y < micTop + lane('mic').height &&
        e.clientX - rect.left > plotLeft) {
      const t = Math.max(0, timeAtX(e.clientX));
      playRange(AudioStream.kInput, {startMs: t, endMs: t + CLICK_PLAY_MS});
    }
  };
  canvas.addEventListener('pointerup', (e: PointerEvent) => endDrag(e, false));
  canvas.addEventListener(
      'pointercancel', (e: PointerEvent) => endDrag(e, true));

  canvas.addEventListener('pointerleave', () => {
    $('tooltip').hidden = true;
  });

  $('zoom-in').addEventListener('click', () => zoomBy(1 / ZOOM_STEP));
  $('zoom-out').addEventListener('click', () => zoomBy(ZOOM_STEP));
  $('pan-left').addEventListener('click', () => panBy(-PAN_STEP));
  $('pan-right').addEventListener('click', () => panBy(PAN_STEP));
  $('zoom-fit').addEventListener('click', () => fitAll());
  initScrollbar();

  window.addEventListener('resize', () => {
    markTimelineDirty();
  });
  updateControls();
}

// The scrollbar under the plot: drag the thumb, click or tap the track to page,
// or use the arrow, Page Up/Down, Home and End keys.
function initScrollbar() {
  const track = $('timeline-scrollbar');
  const thumb = $('timeline-thumb');
  let thumbDrag: {pointerId: number, startX: number, startMs: number}|null =
      null;

  thumb.addEventListener('pointerdown', (e: PointerEvent) => {
    if (e.button !== 0) {
      return;
    }
    e.stopPropagation();
    thumbDrag = {
      pointerId: e.pointerId,
      startX: e.clientX,
      startMs: state.viewEndMs - state.viewSpanMs,
    };
    thumb.setPointerCapture(e.pointerId);
    thumb.classList.add('dragging');
  });
  thumb.addEventListener('pointermove', (e: PointerEvent) => {
    if (!thumbDrag || e.pointerId !== thumbDrag.pointerId) {
      return;
    }
    const dx = e.clientX - thumbDrag.startX;
    const {travel} = thumbGeometry();
    scrollViewTo(
        thumbDrag.startMs +
        dx / Math.max(1, travel) * (totalMs() - state.viewSpanMs));
  });
  const endThumbDrag = (e: PointerEvent) => {
    if (thumbDrag && e.pointerId === thumbDrag.pointerId) {
      thumbDrag = null;
      thumb.classList.remove('dragging');
    }
  };
  thumb.addEventListener('pointerup', endThumbDrag);
  thumb.addEventListener('pointercancel', endThumbDrag);

  // Clicking the track pages towards the click, like a native scrollbar.
  track.addEventListener('pointerdown', (e: PointerEvent) => {
    if (e.button !== 0 || e.target !== track) {
      return;
    }
    const thumbRect = thumb.getBoundingClientRect();
    panBy(e.clientX < thumbRect.left ? -1 : 1);
  });

  track.addEventListener('keydown', (e: KeyboardEvent) => {
    switch (e.key) {
      case 'ArrowLeft':
        panBy(-0.1);
        break;
      case 'ArrowRight':
        panBy(0.1);
        break;
      case 'PageUp':
        panBy(-1);
        break;
      case 'PageDown':
        panBy(1);
        break;
      case 'Home':
        scrollViewTo(0);
        break;
      case 'End':
        scrollViewTo(totalMs());
        break;
      default:
        return;
    }
    e.preventDefault();
  });
}
