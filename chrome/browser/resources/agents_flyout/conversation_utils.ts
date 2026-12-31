// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Agent, Notification} from './agents_flyout.mojom-webui.js';
import {ConversationStatus} from './agents_flyout.mojom-webui.js';

// A delivered notification shown in the flyout, with the agent that owns it.
export interface FlyoutConversation {
  extensionId: string;
  notification: Notification;
  formattedTime: string|null;
}

// Returns the time of `date` for sorting, with invalid dates sorted after all
// valid dates.
function getSortTime(date: Date): number {
  const time = date.getTime();
  return Number.isNaN(time) ? -Infinity : time;
}

function compareConversations(
    a: FlyoutConversation, b: FlyoutConversation): number {
  const timeA = getSortTime(a.notification.timestamp);
  const timeB = getSortTime(b.notification.timestamp);
  if (timeA === timeB) {
    return 0;
  }
  return timeA > timeB ? -1 : 1;
}

// Returns the delivered notifications of `agents`, most recently updated first.
export function getFlyoutConversations(
    agents: Agent[], now: Date = new Date()): FlyoutConversation[] {
  return agents
      .flatMap(agent => {
        return agent.notifications.map(notification => {
          return {
            extensionId: agent.extensionId,
            notification,
            formattedTime: formatConversationTime(
                notification.timestamp, notification.status, now),
          };
        });
      })
      .sort(compareConversations);
}

const relativeTimeFormat =
    new Intl.RelativeTimeFormat(undefined, {style: 'narrow'});
const timeFormat =
    new Intl.DateTimeFormat(undefined, {hour: 'numeric', minute: '2-digit'});
const dateFormat =
    new Intl.DateTimeFormat(undefined, {month: 'short', day: 'numeric'});

// Returns when `date` was, as minutes ago within the last hour, the time of
// day earlier today, or the day before that. Returns null while the
// conversation is ongoing, and for invalid and future dates.
export function formatConversationTime(
    date: Date, status: ConversationStatus|null,
    now: Date = new Date()): string|null {
  if (status === ConversationStatus.kOngoing || Number.isNaN(date.getTime()) ||
      date.getTime() > now.getTime()) {
    return null;
  }
  const diffMs = now.getTime() - date.getTime();
  if (diffMs < 60 * 60 * 1000) {
    const minutes = Math.max(1, Math.floor(diffMs / (60 * 1000)));
    return relativeTimeFormat.format(-minutes, 'minute');
  }
  if (date.toDateString() === now.toDateString()) {
    return timeFormat.format(date);
  }
  return dateFormat.format(date);
}
