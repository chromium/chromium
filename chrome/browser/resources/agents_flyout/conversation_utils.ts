// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assertNotReachedCase} from '//resources/js/assert.js';

import type {Agent, Conversation} from './agents_flyout.mojom-webui.js';
import {ConversationStatus} from './agents_flyout.mojom-webui.js';

// A conversation or delivered notification shown in the flyout, with the agent
// that owns it.
export interface FlyoutConversation {
  extensionId: string;
  conversation: Omit<Conversation, 'status'>&{status: ConversationStatus|null};
  formattedTime: string|null;
  isNotification: boolean;
}

// Returns whether the flyout shows `conversation`. Finished and failed
// conversations are only shown until the user has seen them.
function isShown(conversation: Conversation): boolean {
  switch (conversation.status) {
    case ConversationStatus.kNeedsHumanInput:
    case ConversationStatus.kOngoing:
      return true;
    case ConversationStatus.kFinished:
    case ConversationStatus.kFailed:
      return conversation.unseen;
    default:
      assertNotReachedCase(conversation.status);
  }
}

// Returns the time of `date` for sorting, with missing and invalid dates
// sorted after all valid dates.
function getSortTime(date: Date|null): number {
  const time = date ? date.getTime() : NaN;
  return Number.isNaN(time) ? -Infinity : time;
}

function compareConversations(
    a: FlyoutConversation, b: FlyoutConversation): number {
  const timeA = getSortTime(a.conversation.lastActivityTime);
  const timeB = getSortTime(b.conversation.lastActivityTime);
  if (timeA === timeB) {
    return 0;
  }
  return timeA > timeB ? -1 : 1;
}

// Returns the shown conversations and delivered notifications of `agents`,
// most recently updated first.
export function getFlyoutConversations(
    agents: Agent[], now: Date = new Date()): FlyoutConversation[] {
  return agents
      .flatMap(agent => {
        const conversations: FlyoutConversation[] =
            agent.conversations.filter(isShown).map(conversation => {
              return {
                extensionId: agent.extensionId,
                conversation,
                formattedTime: formatConversationTime(
                    conversation.lastActivityTime, conversation.status, now),
                isNotification: false,
              };
            });
        const notifications: FlyoutConversation[] =
            agent.notifications.map(notification => {
              return {
                extensionId: agent.extensionId,
                conversation: {
                  id: notification.id,
                  lastActivityTime: notification.timestamp,
                  title: notification.title,
                  subtitle: notification.body,
                  status: notification.status,
                  unseen: true,
                },
                formattedTime: formatConversationTime(
                    notification.timestamp, notification.status, now),
                isNotification: true,
              };
            });
        return [...conversations, ...notifications];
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
// conversation is ongoing, and for missing, invalid, and future dates.
export function formatConversationTime(
    date: Date|null, status: ConversationStatus|null,
    now: Date = new Date()): string|null {
  if (status === ConversationStatus.kOngoing || !date ||
      Number.isNaN(date.getTime()) || date.getTime() > now.getTime()) {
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
