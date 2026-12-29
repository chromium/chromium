// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_input/cr_input.js';
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import '../controls/settings_toggle_button.js';
import '../icons.html.js';
import '../settings_page/settings_subpage.js';

import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Origin} from 'chrome://resources/mojo/url/mojom/origin.mojom-webui.js';

import type {AgentInfo} from '../agents.mojom-webui.js';
import {browserProxyFactory as agentsBrowserProxyFactory} from '../agents.mojom-webui.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './agents_page.css.js';
import {getHtml} from './agents_page.html.js';

function originToText(origin: Origin): string {
  if (origin.nonceIfOpaque || !origin.scheme || !origin.host) {
    return '';
  }
  try {
    const url = new URL(`${origin.scheme}://${origin.host}`);
    if (origin.port !== 0) {
      url.port = String(origin.port);
    }
    return url.origin;
  } catch {
    return '';
  }
}

const SettingsAgentsPageElementBase =
    SettingsViewMixinLit(I18nMixinLit(CrLitElement));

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
      alwaysAllowedOrigins_: {type: Array},
      alwaysDisallowedOrigins_: {type: Array},
      allowedOriginInput_: {type: String},
      disallowedOriginInput_: {type: String},
      allowedOriginInvalid_: {type: Boolean},
      disallowedOriginInvalid_: {type: Boolean},
    };
  }

  protected accessor agents_: AgentInfo[]|null = null;
  protected accessor alwaysAllowedOrigins_: Origin[]|null = null;
  protected accessor alwaysDisallowedOrigins_: Origin[]|null = null;
  protected accessor allowedOriginInput_: string = '';
  protected accessor disallowedOriginInput_: string = '';
  protected accessor allowedOriginInvalid_: boolean = false;
  protected accessor disallowedOriginInvalid_: boolean = false;

  private agentsBrowserProxy_ = agentsBrowserProxyFactory.getInstance();
  private onAgentsChangedListenerId_: number|null = null;
  private onOriginListsChangedListenerId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();

    this.onAgentsChangedListenerId_ =
        this.agentsBrowserProxy_.callbackRouter.onAgentsChanged.addListener(
            () => {
              this.updateAgents_();
            });
    this.onOriginListsChangedListenerId_ =
        this.agentsBrowserProxy_.callbackRouter.onOriginListsChanged
            .addListener(() => {
              this.updateOriginLists_();
            });
    this.updateAgents_();
    this.updateOriginLists_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    if (this.onAgentsChangedListenerId_ !== null) {
      this.agentsBrowserProxy_.callbackRouter.removeListener(
          this.onAgentsChangedListenerId_);
      this.onAgentsChangedListenerId_ = null;
    }
    if (this.onOriginListsChangedListenerId_ !== null) {
      this.agentsBrowserProxy_.callbackRouter.removeListener(
          this.onOriginListsChangedListenerId_);
      this.onOriginListsChangedListenerId_ = null;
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

  private updateOriginLists_() {
    this.agentsBrowserProxy_.handler.getOriginLists().then(({lists}) => {
      this.alwaysAllowedOrigins_ = lists.alwaysAllowed;
      this.alwaysDisallowedOrigins_ = lists.alwaysDisallowed;
    });
  }

  protected formatOrigin_(origin: Origin): string {
    return originToText(origin);
  }

  protected onAgentRowClick_(e: Event) {
    const id = (e.currentTarget as HTMLElement).dataset['agentId'];
    assert(id);
    OpenWindowProxyImpl.getInstance().openUrl(
        `chrome://extensions/?id=${encodeURIComponent(id)}`);
  }

  protected onPinToggleChange_(e: CustomEvent<boolean>) {
    const id = (e.currentTarget as HTMLElement).dataset['agentId'];
    assert(id);
    void this.agentsBrowserProxy_.handler.setAgentPinned(id, e.detail);
  }

  protected onTabAccessToggleChange_(e: CustomEvent<boolean>) {
    const id = (e.currentTarget as HTMLElement).dataset['agentId'];
    assert(id);
    void this.agentsBrowserProxy_.handler.setTabAccessAllowed(id, e.detail);
  }

  protected onAllowedOriginValueChanged_(e: CustomEvent<{value: string}>) {
    this.allowedOriginInput_ = e.detail.value;
    this.allowedOriginInvalid_ = false;
  }

  protected onAllowedOriginKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter') {
      void this.onAddAlwaysAllowedClick_();
    }
  }

  protected async onAddAlwaysAllowedClick_() {
    const value = this.allowedOriginInput_.trim();
    if (!value) {
      return;
    }
    const {success} =
        await this.agentsBrowserProxy_.handler.addAlwaysAllowedOrigin(value);
    if (success) {
      this.allowedOriginInput_ = '';
      this.allowedOriginInvalid_ = false;
    } else {
      this.allowedOriginInvalid_ = true;
    }
  }

  protected onRemoveAlwaysAllowedClick_(e: Event) {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const origin = this.alwaysAllowedOrigins_?.[index];
    assert(origin);
    void this.agentsBrowserProxy_.handler.removeAlwaysAllowedOrigin(origin);
  }

  protected onDisallowedOriginValueChanged_(e: CustomEvent<{value: string}>) {
    this.disallowedOriginInput_ = e.detail.value;
    this.disallowedOriginInvalid_ = false;
  }

  protected onDisallowedOriginKeydown_(e: KeyboardEvent) {
    if (e.key === 'Enter') {
      void this.onAddAlwaysDisallowedClick_();
    }
  }

  protected async onAddAlwaysDisallowedClick_() {
    const value = this.disallowedOriginInput_.trim();
    if (!value) {
      return;
    }
    const {success} =
        await this.agentsBrowserProxy_.handler.addAlwaysDisallowedOrigin(value);
    if (success) {
      this.disallowedOriginInput_ = '';
      this.disallowedOriginInvalid_ = false;
    } else {
      this.disallowedOriginInvalid_ = true;
    }
  }

  protected onRemoveAlwaysDisallowedClick_(e: Event) {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const origin = this.alwaysDisallowedOrigins_?.[index];
    assert(origin);
    void this.agentsBrowserProxy_.handler.removeAlwaysDisallowedOrigin(origin);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-agents-page': SettingsAgentsPageElement;
  }
}

customElements.define(SettingsAgentsPageElement.is, SettingsAgentsPageElement);
