// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assertNotReachedCase} from '//resources/js/assert.js';

import {Lifecycle, SurfaceType, UserRequestKind} from './actor_task.mojom-webui.js';
import type {Task} from './actor_task.mojom-webui.js';

// Mojo mojo_base.mojom.JSTime encodes a null base::Time() as the Windows
// epoch.
const WINDOWS_EPOCH_MS = Date.UTC(1601, 0, 1);

export type StatusTone =
    'active'|'attention'|'paused'|'success'|'error'|'neutral';

export interface LifecycleMeta {
  active: boolean;
  tone: StatusTone;
  label: string;
  activityHeading: string;
  activityIcon: string;
}

export interface FormattedWorklogEntry {
  isoTime: string;
  formattedTime: string;
  text: string;
}

export const LIFECYCLE_META: Record<Lifecycle, LifecycleMeta> = {
  [Lifecycle.kStarting]: {
    active: true,
    tone: 'active',
    label: 'Starting',
    activityHeading: 'Task starting',
    activityIcon: '',
  },
  [Lifecycle.kRunning]: {
    active: true,
    tone: 'active',
    label: 'Running',
    activityHeading: 'Task running',
    activityIcon: '',
  },
  [Lifecycle.kPaused]: {
    active: true,
    tone: 'paused',
    label: 'Paused',
    activityHeading: 'Task paused',
    activityIcon: '',
  },
  [Lifecycle.kNeedsUser]: {
    active: true,
    tone: 'attention',
    label: 'Needs you',
    activityHeading: 'Waiting for you',
    activityIcon: 'tasks-viewer:hourglass',
  },
  [Lifecycle.kUserInControl]: {
    active: true,
    tone: 'paused',
    label: 'User in control',
    activityHeading: 'You are in control',
    activityIcon: '',
  },
  [Lifecycle.kSucceeded]: {
    active: false,
    tone: 'success',
    label: 'Done',
    activityHeading: 'Task done',
    activityIcon: 'cr:check-circle',
  },
  [Lifecycle.kFailed]: {
    active: false,
    tone: 'error',
    label: 'Failed',
    activityHeading: 'Task failed',
    activityIcon: 'cr:error',
  },
  [Lifecycle.kCancelled]: {
    active: false,
    tone: 'neutral',
    label: 'Cancelled',
    activityHeading: 'Task cancelled',
    activityIcon: '',
  },
};

function isSameLocalDay(a: Date, b: Date): boolean {
  return a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() &&
      a.getDate() === b.getDate();
}

function isValidTime(time: Date): boolean {
  const ms = time.getTime();
  return Number.isFinite(ms) && ms > WINDOWS_EPOCH_MS;
}

export function getTaskTitle(task: Task): string {
  return task.title.trim() || 'Untitled task';
}

export function getTaskSummary(task: Task): string {
  const message = task.userRequest?.message.trim();
  if (message) {
    return message;
  }
  const lastEntry = task.worklog.at(-1)?.text.trim();
  if (lastEntry) {
    return lastEntry;
  }
  if (task.userRequest) {
    return `User request (${formatUserRequestKind(task.userRequest.kind)})`;
  }
  return task.phase?.trim() || task.outcomeCode?.trim() || '';
}

export function canOpenInTab(task: Task): boolean {
  if (task.surfaceType === SurfaceType.kTab) {
    return true;
  }
  return task.surfaceType === SurfaceType.kHeadless &&
      LIFECYCLE_META[task.lifecycle].active;
}

export function formatSurfaceType(surfaceType: SurfaceType): string {
  switch (surfaceType) {
    case SurfaceType.kNone:
      return 'None';
    case SurfaceType.kTab:
      return 'Tab';
    case SurfaceType.kHeadless:
      return 'Headless';
    default:
      assertNotReachedCase(surfaceType);
  }
}

export function formatUserRequestKind(kind: UserRequestKind): string {
  switch (kind) {
    case UserRequestKind.kConfirmation:
      return 'Confirmation';
    case UserRequestKind.kReply:
      return 'Reply';
    case UserRequestKind.kActOnPage:
      return 'Act on page';
    case UserRequestKind.kSignIn:
      return 'Sign in';
    case UserRequestKind.kOther:
      return 'Other';
    default:
      assertNotReachedCase(kind);
  }
}

export function formatIsoTime(time: Date): string {
  return isValidTime(time) ? time.toISOString() : '';
}

export function formatStartTime(time: Date): string {
  if (!isValidTime(time)) {
    return 'N/A';
  }
  const now = new Date(Date.now());
  const yesterday =
      new Date(now.getFullYear(), now.getMonth(), now.getDate() - 1);
  const dayPrefix = isSameLocalDay(time, now) ? 'Today' :
      isSameLocalDay(time, yesterday)         ? 'Yesterday' :
                                                '';
  if (dayPrefix) {
    const clock = time.toLocaleTimeString(
        undefined, {hour: 'numeric', minute: '2-digit'});
    return `${dayPrefix}, ${clock}`;
  }
  return time.toLocaleString(undefined, {
    month: 'short',
    day: 'numeric',
    year: time.getFullYear() === now.getFullYear() ? undefined : 'numeric',
    hour: 'numeric',
    minute: '2-digit',
  });
}

export function formatEntryTime(time: Date): string {
  if (!isValidTime(time)) {
    return 'N/A';
  }
  return time.toLocaleTimeString(
      undefined, {hour: 'numeric', minute: '2-digit', second: '2-digit'});
}

// |normalizedQuery| must be trimmed and lowercased.
export function matchesTaskSearch(
    task: Task, normalizedQuery: string): boolean {
  const fields = [
    getTaskTitle(task),
    task.callerId,
    `#${task.id}`,
    LIFECYCLE_META[task.lifecycle].label,
    formatSurfaceType(task.surfaceType),
    task.phase ?? '',
    task.outcomeCode ?? '',
    task.userRequest ? `${formatUserRequestKind(task.userRequest.kind)} ${
                           task.userRequest.message}` :
                       '',
  ];
  if (fields.some(value => value.toLowerCase().includes(normalizedQuery))) {
    return true;
  }
  return task.worklog.some(
      entry => entry.text.toLowerCase().includes(normalizedQuery));
}
