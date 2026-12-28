// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';
import './icons.html.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import {assert, assertNotReached, assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory, ConversationStatus} from './agents_flyout.mojom-webui.js';
import type {Agent} from './agents_flyout.mojom-webui.js';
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
      conversations_: {type: Array},
      hasLoaded_: {type: Boolean},
    };
  }

  protected accessor conversations_: FlyoutConversation[] = [];
  private accessor hasLoaded_: boolean = false;

  private eventTracker_: EventTracker = new EventTracker();
  private onAgentsChangedListenerId_: number|null = null;
  // Incremented for each fetch so that a superseded fetch is ignored.
  private fetchRequestId_: number = 0;
  // Incremented for each pushed update, so that a fetch reply that may be older
  // than the latest update does not replace it.
  private agentsChangedCount_: number = 0;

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
        this.fetchConversations_();
      }
    });
    // Keep the list up to date while the flyout is open.
    this.onAgentsChangedListenerId_ =
        browserProxyFactory.getInstance()
            .callbackRouter.onAgentsChanged.addListener(
                (agents: Agent[]) => this.onAgentsChanged_(agents));
    this.fetchConversations_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    assert(this.onAgentsChangedListenerId_ !== null);
    browserProxyFactory.getInstance().callbackRouter.removeListener(
        this.onAgentsChangedListenerId_);
    this.onAgentsChangedListenerId_ = null;
  }

  private async fetchConversations_() {
    const requestId = ++this.fetchRequestId_;
    const agentsChangedCount = this.agentsChangedCount_;
    const handler = browserProxyFactory.getInstance().handler;
    const {agents} = await handler.getAgents();
    if (requestId !== this.fetchRequestId_ || !this.isConnected) {
      return;
    }
    if (agentsChangedCount === this.agentsChangedCount_) {
      this.setAgents_(agents);
    }
    await this.updateComplete;
    if (requestId !== this.fetchRequestId_ || !this.isConnected) {
      return;
    }
    handler.showUI();
  }

  private onAgentsChanged_(agents: Agent[]) {
    ++this.agentsChangedCount_;
    this.setAgents_(agents);
  }

  private setAgents_(agents: Agent[]) {
    // The embedder selects an agent with the `extension_id` query parameter.
    // Without it, the flyout shows the conversations of all agents.
    const extensionId =
        new URLSearchParams(window.location.search).get('extension_id');
    this.conversations_ = getFlyoutConversations(
        extensionId === null ?
            agents :
            agents.filter(agent => agent.extensionId === extensionId));
    this.hasLoaded_ = true;
  }

  protected shouldShowEmptyState_(): boolean {
    return this.hasLoaded_ && this.conversations_.length === 0;
  }

  protected onConversationClick_(e: Event) {
    const item = this.conversations_[this.getIndex_(e)];
    assert(item);
    const handler = browserProxyFactory.getInstance().handler;
    if (item.isNotification) {
      handler.clickNotification(item.extensionId, item.conversation.id);
    } else {
      handler.openConversation(item.extensionId, item.conversation.id);
    }
  }

  // Returns the index of the clicked list item, from its `data-index`.
  private getIndex_(e: Event): number {
    return Number((e.currentTarget as HTMLElement).dataset['index']);
  }

  protected getAgentIconSrc_(extensionId: string): string {
    return `chrome://extension-icon/${extensionId}/24/1`;
  }

  protected getAgentIconSrcSet_(extensionId: string): string {
    return `${this.getAgentIconSrc_(extensionId)} 1x, ` +
        `chrome://extension-icon/${extensionId}/48/1 2x`;
  }

  protected getStatusClass_(status: ConversationStatus): string {
    switch (status) {
      case ConversationStatus.kOngoing:
        return 'ongoing';
      case ConversationStatus.kNeedsHumanInput:
      case ConversationStatus.kFailed:
        return 'needs-human-input';
      case ConversationStatus.kFinished:
        return 'finished';
      default:
        assertNotReachedCase(status);
    }
  }

  protected getStatusLabel_(status: ConversationStatus): string {
    switch (status) {
      case ConversationStatus.kOngoing:
        return loadTimeData.getString('statusOngoing');
      case ConversationStatus.kNeedsHumanInput:
      case ConversationStatus.kFailed:
        return loadTimeData.getString('statusNeedsHumanInput');
      case ConversationStatus.kFinished:
        return loadTimeData.getString('statusFinished');
      default:
        assertNotReachedCase(status);
    }
  }

  // Returns the icon of `status`. Ongoing conversations show a spinner
  // instead.
  protected getStatusIcon_(status: ConversationStatus): string {
    switch (status) {
      case ConversationStatus.kOngoing:
        assertNotReached();
      case ConversationStatus.kNeedsHumanInput:
      case ConversationStatus.kFailed:
        return 'cr:error-filled';
      case ConversationStatus.kFinished:
        return 'agents-flyout:check-circle-filled';
      default:
        assertNotReachedCase(status);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'agents-flyout-app': AgentsFlyoutAppElement;
  }
}

customElements.define(AgentsFlyoutAppElement.is, AgentsFlyoutAppElement);
