// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import type {Agent} from './agents_flyout.mojom-webui.js';
import {browserProxyFactory, ConversationStatus} from './agents_flyout.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {getFlyoutConversations} from './conversation_utils.js';
import type {FlyoutConversation} from './conversation_utils.js';

export class AgentsFlyoutAppElement extends CrLitElement {
  static get is() {
    return 'agents-flyout-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      agent_: {type: Object},
      conversations_: {type: Array},
    };
  }

  protected accessor agent_: Agent|null = null;
  protected accessor conversations_: FlyoutConversation[] = [];

  private eventTracker_: EventTracker = new EventTracker();
  // Incremented for each fetch so that a superseded fetch is ignored.
  private fetchRequestId_: number = 0;

  constructor() {
    super();
    // Keep the theme colors up to date while the flyout is open or cached.
    ColorChangeUpdater.forDocument().start();
  }

  override connectedCallback() {
    super.connectedCallback();
    // The embedder may keep this page alive while its bubble is closed and
    // reshow it later without reloading. Refresh the data and ask to be shown
    // again whenever the page becomes visible.
    this.eventTracker_.add(document, 'visibilitychange', () => {
      if (document.visibilityState === 'visible') {
        this.fetchAgent_();
      }
    });
    this.fetchAgent_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
  }

  private async fetchAgent_() {
    const requestId = ++this.fetchRequestId_;
    const handler = browserProxyFactory.getInstance().handler;
    const {agents} = await handler.getAgents();
    if (requestId !== this.fetchRequestId_ || !this.isConnected) {
      return;
    }
    // The embedder selects an agent with the `extension_id` query parameter.
    // Without it, the flyout shows the conversations of all agents.
    const extensionId =
        new URLSearchParams(window.location.search).get('extension_id');
    this.agent_ = extensionId === null ?
        null :
        (agents.find(agent => agent.extensionId === extensionId) ?? null);
    this.conversations_ = getFlyoutConversations(
        extensionId === null ? agents : (this.agent_ ? [this.agent_] : []));
    await this.updateComplete;
    if (requestId !== this.fetchRequestId_ || !this.isConnected) {
      return;
    }
    handler.showUI();
  }

  protected onNewConversationClick_() {
    if (this.agent_) {
      browserProxyFactory.getInstance().handler.newConversation(
          this.agent_.extensionId);
    }
  }

  protected onChatAboutTabClick_() {
    if (this.agent_) {
      browserProxyFactory.getInstance().handler.chatAboutTab(
          this.agent_.extensionId);
    }
  }

  protected onConversationClick_(e: Event) {
    const item = this.conversations_[this.getIndex_(e)];
    assert(item);
    browserProxyFactory.getInstance().handler.openConversation(
        item.extensionId, item.conversation.id);
  }

  protected onShortcutClick_(e: Event) {
    const shortcut = this.agent_?.shortcuts[this.getIndex_(e)];
    if (this.agent_ && shortcut) {
      browserProxyFactory.getInstance().handler.openShortcut(
          this.agent_.extensionId, shortcut.id);
    }
  }

  // Returns the index of the clicked list item, from its `data-index`.
  private getIndex_(e: Event): number {
    return Number((e.currentTarget as HTMLElement).dataset['index']);
  }

  protected getStatusClass_(status: ConversationStatus): string {
    switch (status) {
      case ConversationStatus.kOngoing:
        return 'ongoing';
      case ConversationStatus.kNeedsHumanInput:
        return 'needs-human-input';
      case ConversationStatus.kFinished:
        return 'finished';
      case ConversationStatus.kFailed:
        return 'failed';
      default:
        assertNotReachedCase(status);
    }
  }

  protected getStatusLabel_(status: ConversationStatus): string {
    switch (status) {
      case ConversationStatus.kOngoing:
        return loadTimeData.getString('statusOngoing');
      case ConversationStatus.kNeedsHumanInput:
        return loadTimeData.getString('statusNeedsHumanInput');
      case ConversationStatus.kFinished:
        return loadTimeData.getString('statusFinished');
      case ConversationStatus.kFailed:
        return loadTimeData.getString('statusFailed');
      default:
        assertNotReachedCase(status);
    }
  }

  // Returns whether `date` should be shown. The browser leaves a conversation's
  // last activity time unset if it is null or infinite. A finite base::Time can
  // still be outside the range of a JS Date, in which case it decodes to an
  // invalid Date.
  protected hasDate_(date: Date|null): date is Date {
    return !!date && !Number.isNaN(date.getTime());
  }

  protected formatDate_(date: Date): string {
    if (date.toDateString() === new Date().toDateString()) {
      return date.toLocaleTimeString(
          undefined, {hour: 'numeric', minute: '2-digit'});
    }
    return date.toLocaleDateString(undefined, {month: 'short', day: 'numeric'});
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'agents-flyout-app': AgentsFlyoutAppElement;
  }
}

customElements.define(AgentsFlyoutAppElement.is, AgentsFlyoutAppElement);
