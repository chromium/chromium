// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'protocol-handlers' is the element for showing the
 * protocol handlers category under Site Settings.
 */

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
import '../controls/collapse_radio_button.js';
import '../privacy_icons.html.js';
import '../settings_page/settings_subpage.js';
import '../site_favicon.js';

import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './protocol_handlers.css.js';
import {getHtml} from './protocol_handlers.html.js';
import {SiteSettingsMixinLit} from './site_settings_mixin_lit.js';

export interface HandlerEntry {
  host: string;
  is_default: boolean;
  protocol: string;
  protocol_display_name: string;
  spec: string;
}

export interface ProtocolEntry {
  handlers: HandlerEntry[];
  protocol: string;
  protocol_display_name: string;
}

export interface AppHandlerEntry {
  host: string;
  protocol: string;
  protocol_display_name: string;
  spec: string;
  app_id: string;
  app_name?: string;
}

export interface AppProtocolEntry {
  handlers: AppHandlerEntry[];
  protocol: string;
  protocol_display_name: string;
}

export interface ProtocolHandlersElement {
  $: {
    defaultButton: HTMLButtonElement,
  };
}

const ProtocolHandlersElementBase = SettingsViewMixinLit(
    WebUiListenerMixinLit(SiteSettingsMixinLit(CrLitElement)));

export class ProtocolHandlersElement extends ProtocolHandlersElementBase {
  static get is() {
    return 'protocol-handlers';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * Array of protocols and their handlers.
       */
      protocols_: {type: Array},

      /**
       * Array of allowed app protocols and their handlers.
       */
      appAllowedProtocols_: {type: Array},

      /**
       * Array of disallowed app protocols and their handlers.
       */
      appDisallowedProtocols_: {type: Array},

      /**
       * The targeted object for menu operations.
       */
      actionMenuModel_: {type: Object},

      /**
       * Array of ignored (blocked) protocols.
       */
      ignoredProtocols_: {type: Array},

      handlersEnabled_: {type: Boolean},
    };
  }

  protected accessor protocols_: ProtocolEntry[] = [];
  protected accessor appAllowedProtocols_: AppProtocolEntry[] = [];
  protected accessor appDisallowedProtocols_: AppProtocolEntry[] = [];
  protected accessor actionMenuModel_: HandlerEntry|null = null;
  protected accessor ignoredProtocols_: HandlerEntry[] = [];
  private accessor handlersEnabled_: boolean = false;

  protected readonly isGuest_: boolean = loadTimeData.getBoolean('isGuest');

  override connectedCallback() {
    super.connectedCallback();

    this.addWebUiListener(
        'setHandlersEnabled',
        (enabled: boolean) => this.setHandlersEnabled_(enabled));
    this.addWebUiListener(
        'setProtocolHandlers',
        (protocols: ProtocolEntry[]) => this.setProtocolHandlers_(protocols));
    this.addWebUiListener(
        'setIgnoredProtocolHandlers',
        (ignoredProtocols: HandlerEntry[]) =>
            this.setIgnoredProtocolHandlers_(ignoredProtocols));
    this.browserProxy.observeProtocolHandlers();

    // Web App Observer
    this.addWebUiListener(
        'setAppAllowedProtocolHandlers',
        (protocols: AppProtocolEntry[]) =>
            this.setAppAllowedProtocolHandlers_(protocols));
    this.addWebUiListener(
        'setAppDisallowedProtocolHandlers',
        (protocols: AppProtocolEntry[]) =>
            this.setAppDisallowedProtocolHandlers_(protocols));
    this.browserProxy.observeAppProtocolHandlers();
  }

  /**
   * Updates the main toggle to set it enabled/disabled.
   * @param enabled The state to set.
   */
  private setHandlersEnabled_(enabled: boolean) {
    this.handlersEnabled_ = enabled;
  }

  /**
   * Updates the list of protocol handlers.
   * @param protocols The new protocol handler list.
   */
  private setProtocolHandlers_(protocols: ProtocolEntry[]) {
    this.protocols_ = protocols;
  }

  /**
   * Updates the list of ignored protocol handlers.
   * @param ignoredProtocols The new (ignored) protocol handler list.
   */
  private setIgnoredProtocolHandlers_(ignoredProtocols: HandlerEntry[]) {
    this.ignoredProtocols_ = ignoredProtocols;
  }

  /**
   * Updates the list of allowed app protocol handlers.
   * @param appAllowedProtocols The new allowed app protocol handler list.
   */
  private setAppAllowedProtocolHandlers_(appAllowedProtocols:
                                             AppProtocolEntry[]) {
    this.appAllowedProtocols_ = appAllowedProtocols;
  }

  /**
   * Updates the list of disallowed app protocol handlers.
   * @param appDisallowedProtocols The new disallowed app protocol
   *     handler list.
   */
  private setAppDisallowedProtocolHandlers_(appDisallowedProtocols:
                                                AppProtocolEntry[]) {
    this.appDisallowedProtocols_ = appDisallowedProtocols;
  }

  /**
   * Determines if the app header should be shown.
   */
  protected shouldShowAppsProtocolHandlersTitle_(): boolean {
    return this.appAllowedProtocols_.length > 0 ||
        this.appDisallowedProtocols_.length > 0;
  }

  /**
   * Closes action menu and resets action menu model
   */
  private closeActionMenu_() {
    this.shadowRoot.querySelector('cr-action-menu')!.close();
    this.actionMenuModel_ = null;
  }

  protected getSelectedValue_(): string {
    return this.handlersEnabled_.toString();
  }

  /**
   * A handler when the radio group selection changes.
   */
  protected onRadioGroupSelectedChanged_(e: CustomEvent<{value: string}>) {
    const enabled = e.detail.value === 'true';
    if (enabled === this.handlersEnabled_) {
      return;
    }
    this.handlersEnabled_ = enabled;
    this.browserProxy.setProtocolHandlerDefault(this.handlersEnabled_);
  }

  /**
   * The handler for when "Set Default" is selected in the action menu.
   */
  protected onDefaultClick_() {
    assert(this.actionMenuModel_);
    this.browserProxy.setProtocolDefault(
        this.actionMenuModel_.protocol, this.actionMenuModel_.spec);
    this.closeActionMenu_();
  }

  /**
   * The handler for when "Remove" is selected in the action menu.
   */
  protected onRemoveClick_() {
    assert(this.actionMenuModel_);
    this.browserProxy.removeProtocolHandler(
        this.actionMenuModel_.protocol, this.actionMenuModel_.spec);
    this.closeActionMenu_();
  }

  /**
   * Handler for removing web app protocol handlers that were allowed.
   */
  protected onRemoveAppAllowedHandlerButtonClick_(event: Event) {
    const target = event.currentTarget as HTMLElement;
    const protocolIndex = Number(target.dataset['protocolIndex']);
    const handlerIndex = Number(target.dataset['handlerIndex']);
    const protocol = this.appAllowedProtocols_[protocolIndex];
    assert(protocol);
    const item = protocol.handlers[handlerIndex];
    assert(item);
    this.browserProxy.removeAppAllowedHandler(
        item.protocol, item.spec, item.app_id);
  }

  /**
   * Handler for removing web app protocol handlers that were disallowed.
   */
  protected onRemoveAppDisallowedHandlerButtonClick_(event: Event) {
    const target = event.currentTarget as HTMLElement;
    const protocolIndex = Number(target.dataset['protocolIndex']);
    const handlerIndex = Number(target.dataset['handlerIndex']);
    const protocol = this.appDisallowedProtocols_[protocolIndex];
    assert(protocol);
    const item = protocol.handlers[handlerIndex];
    assert(item);
    this.browserProxy.removeAppDisallowedHandler(
        item.protocol, item.spec, item.app_id);
  }

  /**
   * Handler for removing handlers that were blocked
   */
  protected onRemoveIgnoredClick_(event: Event) {
    const index = Number((event.currentTarget as HTMLElement).dataset['index']);
    const item = this.ignoredProtocols_[index];
    assert(item);
    this.browserProxy.removeProtocolHandler(item.protocol, item.spec);
  }

  /**
   * A handler to show the action menu next to the clicked menu button.
   */
  protected async onShowMenuClick_(event: Event) {
    const target = event.currentTarget as HTMLElement;
    const protocolIndex = Number(target.dataset['protocolIndex']);
    const handlerIndex = Number(target.dataset['handlerIndex']);
    const protocol = this.protocols_[protocolIndex];
    assert(protocol);
    const item = protocol.handlers[handlerIndex];
    assert(item);
    this.actionMenuModel_ = item;
    await this.updateComplete;
    this.shadowRoot.querySelector('cr-action-menu')!.showAt(target);
  }

  protected getNameCssClass_(item: AppHandlerEntry): string {
    return item.app_name ? '' : 'url-directionality';
  }

  protected getNameText_(item: AppHandlerEntry): string {
    return item.app_name || item.host;
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'protocol-handlers': ProtocolHandlersElement;
  }
}

customElements.define(ProtocolHandlersElement.is, ProtocolHandlersElement);
