// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Small DOM and formatting helpers for chrome://ttc-internals.

import {getRequiredElement} from '//resources/js/util.js';
import type {TimeDelta} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {ToolEffect, ToolStatus, TurnStatus} from './ttc_debug.mojom-webui.js';

// The record's names for turn states, used as labels and in class names.
export const TURN_STATUS_NAME: Record<TurnStatus, string> = {
  [TurnStatus.kOpen]: 'open',
  [TurnStatus.kOk]: 'ok',
  [TurnStatus.kNoAudio]: 'no_audio',
  [TurnStatus.kInterrupted]: 'interrupted',
  [TurnStatus.kNoResponse]: 'no_response',
};
// The same for tool call states and effects.
export const TOOL_STATUS_NAME: Record<ToolStatus, string> = {
  [ToolStatus.kPending]: 'pending',
  [ToolStatus.kRunning]: 'running',
  [ToolStatus.kOk]: 'ok',
  [ToolStatus.kError]: 'error',
  [ToolStatus.kRejected]: 'rejected',
  [ToolStatus.kInterrupted]: 'interrupted',
};
export const TOOL_EFFECT_NAME: Record<ToolEffect, string> = {
  [ToolEffect.kNotChecked]: 'not_checked',
  [ToolEffect.kChecking]: 'checking',
  [ToolEffect.kVerified]: 'verified',
  [ToolEffect.kNoEffect]: 'no_effect',
};

// The name of `effect` as words, e.g. "no effect".
export function toolEffectText(effect: ToolEffect): string {
  return TOOL_EFFECT_NAME[effect].replaceAll('_', ' ');
}

type Child = Node|string|null|undefined;

interface ElementProps {
  className?: string;
  title?: string;
  disabled?: boolean;
  open?: boolean;
  colSpan?: number;
  onclick?: () => void;
  // Set as attributes, e.g. 'data-id'.
  attributes?: Record<string, string>;
}

// Creates an element with `props` and text or node `children`. Never parses
// HTML.
export function el<K extends keyof HTMLElementTagNameMap>(
    tag: K, props: ElementProps = {},
    ...children: Child[]): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  if (props.className !== undefined) {
    node.className = props.className;
  }
  if (props.title !== undefined) {
    node.title = props.title;
  }
  if (props.disabled !== undefined && node instanceof HTMLButtonElement) {
    node.disabled = props.disabled;
  }
  if (props.open !== undefined && node instanceof HTMLDetailsElement) {
    node.open = props.open;
  }
  if (props.colSpan !== undefined && node instanceof HTMLTableCellElement) {
    node.colSpan = props.colSpan;
  }
  if (props.onclick) {
    node.addEventListener('click', props.onclick);
  }
  for (const [name, value] of Object.entries(props.attributes || {})) {
    node.setAttribute(name, value);
  }
  node.append(...children.filter(
      (child): child is Node|string => child !== null && child !== undefined));
  return node;
}

// Short alias, as the page looks up elements by id in many places.
export const $ = getRequiredElement;

export function num(value: bigint|number): number {
  return typeof value === 'bigint' ? Number(value) : value;
}

export function formatMs(ms: number|null|undefined): string {
  if (ms === null || ms === undefined) {
    return '—';
  }
  return ms >= 1000 ? `${(ms / 1000).toFixed(2)} s` : `${Math.round(ms)} ms`;
}

export function formatClock(ms: number): string {
  const totalSeconds = Math.max(0, ms) / 1000;
  const minutes = Math.floor(totalSeconds / 60);
  const seconds = (totalSeconds % 60).toFixed(1).padStart(4, '0');
  return `${minutes}:${seconds}`;
}

// `time` in milliseconds.
export function toMs(time: TimeDelta): number {
  return Number(time.microseconds) / 1000;
}

// Briefly highlights `node`.
export function flash(node: HTMLElement) {
  node.classList.remove('flash');
  // Restart the animation.
  void node.offsetWidth;
  node.classList.add('flash');
}

// A two-column key/value table, skipping empty values.
export function kvTable(
    rows: Array<[string, string | number | null | undefined]>):
    HTMLTableElement {
  return el(
      'table', {className: 'kv'},
      ...rows
          .filter(
              ([, value]) =>
                  value !== '' && value !== undefined && value !== null)
          .map(
              ([key, value]) => el(
                  'tr', {}, el('td', {}, key), el('td', {}, String(value)))));
}

export function prettyJson(text: string): string {
  if (!text) {
    return '';
  }
  try {
    return JSON.stringify(JSON.parse(text), null, 2);
  } catch {
    return text;
  }
}

export function download(blob: Blob, filename: string) {
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = filename;
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
}

// Rejection handler for promises that nothing awaits.
export function logError(error: unknown) {
  console.error(error);
}
