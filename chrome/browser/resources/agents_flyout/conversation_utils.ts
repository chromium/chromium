// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assertNotReachedCase} from '//resources/js/assert.js';

import type {Agent, Conversation} from './agents_flyout.mojom-webui.js';
import {ConversationStatus} from './agents_flyout.mojom-webui.js';

// A conversation shown in the flyout, with the agent that owns it.
export interface FlyoutConversation {
  extensionId: string;
  conversation: Conversation;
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

// Returns the shown conversations of `agents`, most recently updated first.
export function getFlyoutConversations(agents: Agent[]): FlyoutConversation[] {
  return agents
      .flatMap(agent => {
        return agent.conversations.map(
            conversation => ({extensionId: agent.extensionId, conversation}));
      })
      .filter(item => isShown(item.conversation))
      .sort(compareConversations);
}
