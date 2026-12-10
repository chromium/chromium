// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../controls/settings_toggle_button.js';
import '../settings_page/settings_subpage.js';

import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';
import {getCss as getSettingsSharedCss} from '../settings_shared_lit.css.js';

import type {AgentsBrowserProxy} from './agents_browser_proxy.js';
import {AgentsBrowserProxyImpl} from './agents_browser_proxy.js';
import {getHtml} from './agents_page.html.js';

const SettingsAgentsPageElementBase =
    SettingsViewMixinLit(WebUiListenerMixinLit(CrLitElement));

export class SettingsAgentsPageElement extends SettingsAgentsPageElementBase {
  static get is() {
    return 'settings-agents-page';
  }

  static override get styles() {
    return getSettingsSharedCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      autoApprovePermissions_: {type: Boolean},
    };
  }

  protected accessor autoApprovePermissions_: boolean = false;

  private browserProxy_: AgentsBrowserProxy =
      AgentsBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    this.addWebUiListener(
        'agents-auto-approve-permissions-changed',
        (enabled: boolean) => this.onAutoApprovePermissionsUpdated_(enabled));
    this.browserProxy_.getAutoApprovePermissions().then(
        enabled => this.onAutoApprovePermissionsUpdated_(enabled));
  }

  private onAutoApprovePermissionsUpdated_(enabled: boolean) {
    this.autoApprovePermissions_ = enabled;
  }

  protected onAutoApprovePermissionsChange_(e: CustomEvent<boolean>) {
    this.autoApprovePermissions_ = e.detail;
    this.browserProxy_.setAutoApprovePermissions(e.detail);
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-agents-page': SettingsAgentsPageElement;
  }
}

customElements.define(SettingsAgentsPageElement.is, SettingsAgentsPageElement);
