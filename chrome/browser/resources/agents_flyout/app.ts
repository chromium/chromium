// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import type {Agent} from './agents_flyout.mojom-webui.js';
import {browserProxyFactory, ConversationStatus} from './agents_flyout.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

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
    };
  }

  protected accessor agent_: Agent|null = null;

  constructor() {
    super();
    // Keep the theme colors up to date while the flyout is open or cached.
    ColorChangeUpdater.forDocument().start();
  }

  override connectedCallback() {
    super.connectedCallback();
    this.fetchAgent_();
  }

  private async fetchAgent_() {
    const {agents} =
        await browserProxyFactory.getInstance().handler.getAgents();
    // TODO(erikchen): Show the agent whose toolbar button opened the flyout.
    this.agent_ = agents[0] ?? null;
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

  // Returns whether `date` should be shown. The browser leaves the date unset
  // if the agent didn't provide a valid one. A finite base::Time can still be
  // outside the range of a JS Date, in which case it decodes to an invalid
  // Date.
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
