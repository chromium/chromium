// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The canvas timeline of chrome://ttc-internals.

import {markTimelineDirty, sessionNowMs, state} from './state.js';
import {$, formatClock} from './util.js';

interface Lane {
  id: string;
  label: string;
  height: number;
}

const LANES: Lane[] = [
  {id: 'mic', label: 'Mic level', height: 70},
  {id: 'sent', label: 'Sent', height: 22},
  {id: 'frames', label: 'Server frames', height: 40},
  // Server audio as it arrived, not as it played: see drawEventMarks().
  {id: 'out', label: 'Audio received', height: 70},
];
// Space between the lane labels and the plot.
const LABEL_PADDING = 16;
const AXIS_HEIGHT = 20;
const MIC_LEVEL_SCALE = 1.6;
// How often the browser reports the mic level, and so how wide a bar of the
// mic lane is: TtcDebugSession::kChunkDuration.
const MIC_LEVEL_INTERVAL_MS = 40;
// How wide a bar of the audio received lane is, as session time.
const OUTPUT_BAR_MS = 50;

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

let canvas: HTMLCanvasElement;
let ctx: CanvasRenderingContext2D;
// Where the plot is on the canvas, right of the lane labels, and the session
// time at its left edge. Set on each draw.
let plotLeft = 96;
let plotWidth = 1;
let viewStart = 0;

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

export function setLive(live: boolean) {
  state.live = live;
  const toggle = $('live-toggle');
  toggle.textContent = live ? 'Pause' : 'Live';
  toggle.title = live ? 'Stop following the present' : 'Follow the present';
  markTimelineDirty();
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
        break;
      }
      case 'context_sent':
        ctx.fillStyle = CONTEXT_SENT_COLOR;
        ctx.fillRect(ex - 0.5, framesTop + 2, 1, framesHeight - 4);
        break;
      default:
        break;
    }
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

  if (state.live) {
    state.viewEndMs = Math.max(state.viewSpanMs, sessionNowMs());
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
  const plotHeight = height - AXIS_HEIGHT;
  drawTimeAxis(plotHeight);
  ctx.restore();
}

export function initTimeline() {
  canvas = $<HTMLCanvasElement>('timeline');
  ctx = canvas.getContext('2d')!;

  window.addEventListener('resize', () => {
    markTimelineDirty();
  });
}
