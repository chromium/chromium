// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import '../controls/settings_toggle_button.js';
import '../icons.html.js';
import '../settings_page/settings_subpage.js';

import {assert} from 'chrome://resources/js/assert.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AgentInfo} from '../agents.mojom-webui.js';
import {browserProxyFactory as agentsBrowserProxyFactory} from '../agents.mojom-webui.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './agents_page.css.js';
import {getHtml} from './agents_page.html.js';

const SettingsAgentsPageElementBase = SettingsViewMixinLit(CrLitElement);

export class SettingsAgentsPageElement extends SettingsAgentsPageElementBase {
  static get is() {
    return 'settings-agents-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      agents_: {type: Array},
    };
  }

  protected accessor agents_: AgentInfo[]|null = null;

  private agentsBrowserProxy_ = agentsBrowserProxyFactory.getInstance();
  private onAgentsChangedListenerId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();

    this.onAgentsChangedListenerId_ =
        this.agentsBrowserProxy_.callbackRouter.onAgentsChanged.addListener(
            () => {
              this.updateAgents_();
            });
    this.updateAgents_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    if (this.onAgentsChangedListenerId_ !== null) {
      this.agentsBrowserProxy_.callbackRouter.removeListener(
          this.onAgentsChangedListenerId_);
      this.onAgentsChangedListenerId_ = null;
    }
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }

  private updateAgents_() {
    this.agentsBrowserProxy_.handler.getAgents().then(({agents}) => {
      this.agents_ = agents;
    });
  }

  protected onAgentRowClick_(e: Event) {
    const id = (e.currentTarget as HTMLElement).dataset['agentId'];
    assert(id);
    OpenWindowProxyImpl.getInstance().openUrl(
        `chrome://extensions/?id=${encodeURIComponent(id)}`);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-agents-page': SettingsAgentsPageElement;
  }
}

customElements.define(SettingsAgentsPageElement.is, SettingsAgentsPageElement);
