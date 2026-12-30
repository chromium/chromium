// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import '../controls/settings_toggle_button.js';
import '../icons.html.js';
import '../settings_page/settings_subpage.js';
import '../simple_confirmation_dialog.js';
import './on_device_ai_page_entry.js';

import {PrefService} from '/shared/settings/prefs2/pref_service.js';
import type {CrCollapseElement} from 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import type {CrExpandButtonElement} from 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsToggleButtonElement} from '../controls/settings_toggle_button.js';
import {loadTimeData} from '../i18n_setup.js';
import type {MetricsBrowserProxy} from '../metrics_browser_proxy.js';
import {AiPageOnDeviceAiTurnOffDialogAction, MetricsBrowserProxyImpl} from '../metrics_browser_proxy.js';
import type {Route} from '../router.js';
import {Router} from '../router.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import type {OnDeviceAiBrowserProxy, OnDeviceAiCapability, OnDeviceAiEnabled} from './on_device_ai_browser_proxy.js';
import {OnDeviceAiBrowserProxyImpl, OnDeviceModelStatus} from './on_device_ai_browser_proxy.js';
import {getCss} from './on_device_ai_page.css.js';
import {getHtml} from './on_device_ai_page.html.js';

const ON_DEVICE_AI_PREF_KEY = 'synthetic.settings.on_device_ai_enabled';

export interface SettingsOnDeviceAiPageElement {
  $: {
    feedback: CrIconButtonElement,
    infoCollapse: CrCollapseElement,
    infoExpand: CrExpandButtonElement,
    onDeviceAiToggle: SettingsToggleButtonElement,
    toast: CrToastElement,
  };
}

const SettingsOnDeviceAiPageElementBase =
    WebUiListenerMixinLit(SettingsViewMixinLit(I18nMixinLit(CrLitElement)));

export class SettingsOnDeviceAiPageElement extends
    SettingsOnDeviceAiPageElementBase {
  static get is() {
    return 'settings-on-device-ai-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      capabilities_: {type: Array},
      infoExpanded_: {type: Boolean},
      matchingCapabilities_: {type: Array},
      searchTerm_: {type: String},
      showTurnOffDialog_: {type: Boolean},
      toastLabel_: {type: String},
    };
  }

  protected accessor capabilities_: OnDeviceAiCapability[] = [];
  protected accessor infoExpanded_: boolean = true;
  // The models in `capabilities_` that match `searchTerm_`.
  protected accessor matchingCapabilities_: OnDeviceAiCapability[] = [];
  private accessor searchTerm_: string = '';
  protected accessor showTurnOffDialog_: boolean = false;
  protected accessor toastLabel_: string = '';

  protected readonly settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';
  private capabilitiesRequestId_: number = 0;
  private metricsBrowserProxy_: MetricsBrowserProxy =
      MetricsBrowserProxyImpl.getInstance();
  private onDeviceAiBrowserProxy_: OnDeviceAiBrowserProxy =
      OnDeviceAiBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    this.addWebUiListener(
        'on-device-ai-enabled-changed',
        (onDeviceAiEnabled: OnDeviceAiEnabled) => {
          this.setOnDeviceAiPref_(onDeviceAiEnabled);
          this.refreshCapabilities_();
        });
    Promise
        .all([
          this.onDeviceAiBrowserProxy_.getOnDeviceAiEnabled(),
          PrefService.getInstance().whenInitialized(),
        ])
        .then(
            ([onDeviceAiEnabled]) =>
                this.setOnDeviceAiPref_(onDeviceAiEnabled));

    this.refreshCapabilities_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('capabilities_') ||
        changedPrivateProperties.has('searchTerm_')) {
      this.matchingCapabilities_ = this.computeMatchingCapabilities_();
    }
  }

  // SettingsViewMixinLit implementation.
  override currentRouteChanged(newRoute: Route, oldRoute?: Route) {
    super.currentRouteChanged(newRoute, oldRoute);

    if (oldRoute !== undefined &&
        newRoute === Router.getInstance().getRoutes().ON_DEVICE_AI) {
      this.refreshCapabilities_();
    }
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }

  protected onSendFeedbackClick_() {
    this.onDeviceAiBrowserProxy_.openFeedbackDialog();
  }

  protected onSearchTermChanged_(e: CustomEvent<{value: string}>) {
    this.searchTerm_ = e.detail.value;
  }

  protected onInfoExpandClick_() {
    this.infoExpanded_ = !this.infoExpanded_;
  }

  protected onInfoExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    this.infoExpanded_ = e.detail.value;
  }

  protected onOnDeviceAiSubLabelLinkClicked_() {
    OpenWindowProxyImpl.getInstance().openUrl(
        loadTimeData.getString('onDeviceAiLearnMoreUrl'));
  }

  protected onOnDeviceAiSettingsBooleanControlChange_(e: Event) {
    const toggle = e.target as SettingsToggleButtonElement;
    if (toggle.checked) {
      // Turning on does not need confirmation.
      this.applyToggleValue_(toggle);
      return;
    }

    // Turning off removes downloaded models, so ask the user to confirm first.
    // The toggle stays visually off until the dialog is resolved.
    this.metricsBrowserProxy_.recordAiPageOnDeviceAiTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.INITIATED);
    this.showTurnOffDialog_ = true;
  }

  protected onTurnOffDialogClose_() {
    const dialog =
        this.shadowRoot.querySelector('settings-simple-confirmation-dialog');
    assert(dialog);
    if (dialog.wasConfirmed()) {
      this.metricsBrowserProxy_.recordAiPageOnDeviceAiTurnOffDialogAction(
          AiPageOnDeviceAiTurnOffDialogAction.CONFIRMED);
      this.applyToggleValue_(this.$.onDeviceAiToggle);
    } else {
      this.metricsBrowserProxy_.recordAiPageOnDeviceAiTurnOffDialogAction(
          AiPageOnDeviceAiTurnOffDialogAction.CANCELLED);
      this.$.onDeviceAiToggle.resetToPrefValue();
    }

    this.showTurnOffDialog_ = false;
    focusWithoutInk(this.$.onDeviceAiToggle);
  }

  // Commits the toggle's current `checked` state to the synthetic pref and to
  // the browser.
  private applyToggleValue_(toggle: SettingsToggleButtonElement) {
    toggle.sendPrefChange();
    this.onDeviceAiBrowserProxy_.setOnDeviceAiEnabled(toggle.checked);
  }

  protected async onEntryDeleteClick_(e: CustomEvent<number>) {
    e.stopPropagation();
    // Look up the model now, since it is no longer in `capabilities_` once the
    // browser has deleted it.
    const deletedIndex =
        this.matchingCapabilities_.findIndex(item => item.id === e.detail);
    const capability = this.matchingCapabilities_[deletedIndex];
    assert(capability);
    const deletedEntry = e.currentTarget as HTMLElement;
    // Track this request so earlier refreshes cannot overwrite the
    // post-deletion list, and a stale deletion response cannot overwrite a
    // newer refresh or deletion.
    const requestId = ++this.capabilitiesRequestId_;
    const capabilities =
        await this.onDeviceAiBrowserProxy_.deleteOnDeviceAiCapability(e.detail);
    const shouldRestoreFocus = this.shadowRoot.activeElement === deletedEntry;
    if (requestId === this.capabilitiesRequestId_) {
      this.updateCapabilities_(capabilities);
    }
    this.toastLabel_ =
        this.i18n('onDeviceAiModelRemovedToastLabel', capability.categoryTitle);
    this.$.toast.show();

    if (shouldRestoreFocus) {
      await this.updateComplete;
      if (!deletedEntry.isConnected) {
        const entries = this.shadowRoot.querySelectorAll<HTMLElement>(
            'settings-on-device-ai-page-entry');
        const nextEntry = entries.length > 0 ?
            entries[Math.min(deletedIndex, entries.length - 1)] :
            this.$.onDeviceAiToggle;
        assert(nextEntry);
        focusWithoutInk(nextEntry);
      }
    }
  }

  private refreshCapabilities_() {
    const requestId = ++this.capabilitiesRequestId_;
    this.onDeviceAiBrowserProxy_.getOnDeviceAiCapabilities().then(
        capabilities => {
          if (requestId === this.capabilitiesRequestId_) {
            this.updateCapabilities_(capabilities);
          }
        });
  }

  private updateCapabilities_(capabilities: OnDeviceAiCapability[]) {
    this.capabilities_ = capabilities.filter(item => {
      return item.status === OnDeviceModelStatus.READY ||
          item.status === OnDeviceModelStatus.DOWNLOADING ||
          item.status === OnDeviceModelStatus.UPDATING;
    });
  }

  private computeMatchingCapabilities_(): OnDeviceAiCapability[] {
    const searchTerm = this.searchTerm_.trim().toLowerCase();
    return this.capabilities_.filter(item => {
      return [item.categoryTitle, item.description, item.modelName].some(
          text => text.toLowerCase().includes(searchTerm));
    });
  }

  private setOnDeviceAiPref_(onDeviceAiEnabled: OnDeviceAiEnabled) {
    const pref: chrome.settingsPrivate.PrefObject<boolean> = {
      key: ON_DEVICE_AI_PREF_KEY,
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: onDeviceAiEnabled.enabled,
    };

    if (!onDeviceAiEnabled.allowedByPolicy) {
      pref.enforcement = chrome.settingsPrivate.Enforcement.ENFORCED;
      pref.controlledBy = chrome.settingsPrivate.ControlledBy.USER_POLICY;
      pref.value = false;
    }

    PrefService.getInstance().setSyntheticPref(pref);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-on-device-ai-page': SettingsOnDeviceAiPageElement;
  }
}

customElements.define(
    SettingsOnDeviceAiPageElement.is, SettingsOnDeviceAiPageElement);
