// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import '../icons.html.js';
import '../privacy_icons.html.js';
// <if expr="_google_chrome">
import '../controls/settings_toggle_button.js';
import '../internal/icons.html.js';
// </if>
import '../settings_page/settings_section.js';

// <if expr="_google_chrome">
import {PrefService} from '/shared/settings/prefs2/pref_service.js';
// </if>
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert, assertNotReached} from 'chrome://resources/js/assert.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

// <if expr="_google_chrome">
import type {SettingsToggleButtonElement} from '../controls/settings_toggle_button.js';
// </if>
import {loadTimeData} from '../i18n_setup.js';
import type {MetricsBrowserProxy} from '../metrics_browser_proxy.js';
import {AiPageInteractions, MetricsBrowserProxyImpl} from '../metrics_browser_proxy.js';
import {AiSettingsSection, routes} from '../route.js';
import {Router} from '../router.js';
import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';

import {getCss} from './ai_page.css.js';
import {getHtml} from './ai_page.html.js';
import {openGoogleSearchAiModeWorkspaceUrl} from './ai_workspace_util.js';
import {AiPageActions} from './constants.js';
// <if expr="_google_chrome">
import type {OnDeviceAiBrowserProxy, OnDeviceAiEnabled} from './on_device_ai_browser_proxy.js';
import {OnDeviceAiBrowserProxyImpl} from './on_device_ai_browser_proxy.js';

const ON_DEVICE_AI_PREF_KEY = 'synthetic.settings.on_device_ai_enabled';
// </if>

const SettingsAiPageElementBase =
    WebUiListenerMixinLit(SettingsViewMixinLit(CrLitElement));

export class SettingsAiPageElement extends SettingsAiPageElementBase {
  static get is() {
    return 'settings-ai-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected readonly settingsRefresh2026Enabled_: boolean =
      loadTimeData.getString('settingsRefresh2026') !== '';
  protected readonly showComposeControl_: boolean =
      loadTimeData.getBoolean('showComposeControl');
  protected readonly showPasswordChangeControl_: boolean =
      loadTimeData.getBoolean('showPasswordChangeControl');
  protected readonly showAiSuggestionsControl_: boolean =
      loadTimeData.getBoolean('showAiSuggestionsControl');
  protected readonly showInlineCueMenuControl_: boolean =
      loadTimeData.getBoolean('showInlineCueMenuControl');
  protected readonly showSkillsSettingPage_: boolean =
      loadTimeData.getBoolean('showSkillsSettingPage');
  protected readonly showIndigoControl_: boolean =
      loadTimeData.getBoolean('showIndigoControl');
  protected readonly showGoogleSearchAiModeWorkspaceControl_: boolean =
      loadTimeData.getBoolean('showGoogleSearchAiModeWorkspaceControl');
  protected readonly showDictationPage_: boolean =
      loadTimeData.getBoolean('showDictationPage');
  protected readonly showVoiceFeaturesPage_: boolean =
      loadTimeData.getBoolean('showVoiceFeaturesPage');
  protected readonly showAgentsSettings_: boolean =
      loadTimeData.getBoolean('showAgentsSettings');
  // <if expr="_google_chrome">
  protected readonly showOnDeviceAiAdvancedSettings_: boolean =
      loadTimeData.getBoolean('showOnDeviceAiAdvancedSettings');
  // </if>

  private readonly aiSettingsSection_: AiSettingsSection =
      loadTimeData.getString('aiSettingsSection') as AiSettingsSection;
  private shouldRecordMetrics_: boolean = true;
  private metricsBrowserProxy_: MetricsBrowserProxy =
      MetricsBrowserProxyImpl.getInstance();
  // <if expr="_google_chrome">
  private onDeviceAiBrowserProxy_: OnDeviceAiBrowserProxy =
      OnDeviceAiBrowserProxyImpl.getInstance();
  // </if>

  override connectedCallback() {
    super.connectedCallback();
    this.maybeLogVisibilityMetrics_();
    // <if expr="_google_chrome">
    const setOnDeviceAiPref = (onDeviceAiEnabled: OnDeviceAiEnabled) =>
        this.setOnDeviceAiPref_(onDeviceAiEnabled);
    this.addWebUiListener('on-device-ai-enabled-changed', setOnDeviceAiPref);
    Promise
        .all([
          this.onDeviceAiBrowserProxy_.getOnDeviceAiEnabled(),
          PrefService.getInstance().whenInitialized(),
        ])
        .then(([onDeviceAiEnabled]) => setOnDeviceAiPref(onDeviceAiEnabled));
    // </if>
  }

  private maybeLogVisibilityMetrics_() {
    // Only record metrics when the user first navigates to the main AI page.
    if (!this.shouldRecordMetrics_ ||
        Router.getInstance().getCurrentRoute() !== routes.AI) {
      return;
    }
    this.shouldRecordMetrics_ = false;

    this.metricsBrowserProxy_.recordBooleanHistogram(
        'Settings.AiPage.ElementVisibility.Compose', this.showComposeControl_);
    this.metricsBrowserProxy_.recordBooleanHistogram(
        'Settings.AiPage.ElementVisibility.PasswordChange',
        this.showPasswordChangeControl_);
    this.metricsBrowserProxy_.recordBooleanHistogram(
        'Settings.AiPage.ElementVisibility.AiSuggestions',
        this.showAiSuggestionsControl_);
    this.metricsBrowserProxy_.recordBooleanHistogram(
        'Settings.AiPage.ElementVisibility.Indigo', this.showIndigoControl_);
    this.metricsBrowserProxy_.recordBooleanHistogram(
        'Settings.AiPage.ElementVisibility.GoogleSearchAiModeWorkspace',
        this.showGoogleSearchAiModeWorkspaceControl_);
  }

  protected shouldShowInlineCueMenuInAiPage_(): boolean {
    return !this.settingsRefresh2026Enabled_ ||
        this.aiSettingsSection_ !== AiSettingsSection.GEMINI;
  }

  protected getFeaturesSectionTitle_(): string {
    return loadTimeData.getString(
        this.settingsRefresh2026Enabled_ ? 'aiFeaturesSectionTitle' :
                                           'aiPageTitle');
  }

  protected shouldShowFeaturesSection_(): boolean {
    if (!this.settingsRefresh2026Enabled_) {
      return true;
    }
    return this.showPasswordChangeControl_ || this.showComposeControl_ ||
        this.showAiSuggestionsControl_ ||
        (this.showInlineCueMenuControl_ &&
         this.shouldShowInlineCueMenuInAiPage_()) ||
        this.showSkillsSettingPage_ || this.showDictationPage_ ||
        this.showVoiceFeaturesPage_ || this.showAgentsSettings_ ||
        this.showIndigoControl_;
  }

  protected onComposeRowClick_() {
    this.recordInteractionMetrics_(
        AiPageInteractions.COMPOSE_CLICK,
        'Settings.AiPage.ComposeEntryPointClick');

    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().OFFER_WRITING_HELP);
  }

  protected onPasswordChangeRowClick_() {
    this.recordInteractionMetrics_(
        AiPageInteractions.PASSWORD_CHANGE_CLICK,
        'Settings.AiPage.PasswordChangeEntryPointClick');

    OpenWindowProxyImpl.getInstance().openUrl(
        loadTimeData.getString('passwordChangeSettingsUrl'));
  }

  protected onAiSuggestionsRowClick_() {
    this.recordInteractionMetrics_(
        AiPageInteractions.AI_SUGGESTIONS_CLICK,
        'Settings.AiPage.AiSuggestionsEntryPointClick');

    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().AI_SUGGESTIONS);
  }

  protected onInlineCueMenuRowClick_() {
    assert(this.shouldShowInlineCueMenuInAiPage_());
    this.recordInteractionMetrics_(
        AiPageInteractions.INLINE_CUE_MENU_CLICK,
        AiPageActions.INLINE_CUE_MENU_CLICK);

    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().INLINE_CUE_MENU);
  }

  protected onSkillsRowClick_() {
    this.recordInteractionMetrics_(
        AiPageInteractions.SKILLS_CLICK,
        'Settings.AiPage.SkillsEntryPointClick');

    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().SKILLS);
  }

  protected onDictationRowClick_() {
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().DICTATION);
  }

  protected onAgentsRowClick_() {
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().AI_AGENTS);
  }

  protected onVoiceFeaturesRowClick_() {
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().VOICE_FEATURES);
  }

  protected getIndigoStartIcon_(): string {
    // <if expr="not _google_chrome">
    return 'settings20:button-magic';
    // </if>
    // <if expr="_google_chrome">
    return 'settings-internal:face-retouch';
    // </if>
  }

  protected onIndigoRowClick_() {
    this.recordInteractionMetrics_(
        AiPageInteractions.INDIGO_CLICK,
        'Settings.AiPage.IndigoEntryPointClick');

    OpenWindowProxyImpl.getInstance().openUrl(
        loadTimeData.getString('indigoSavedUrl'));
  }

  protected onGoogleSearchAiModeWorkspaceRowClick_() {
    assert(!this.settingsRefresh2026Enabled_);
    openGoogleSearchAiModeWorkspaceUrl();
  }

  private recordInteractionMetrics_(
      interaction: AiPageInteractions, action: string) {
    this.metricsBrowserProxy_.recordAiPageInteractions(interaction);
    this.metricsBrowserProxy_.recordAction(action);
  }

  // <if expr="_google_chrome">
  protected getOnDeviceAiSectionTitle_(): string {
    // When the subpage is available, the row inside the card is already
    // labeled "On-device AI", so use a different title for the card itself.
    return loadTimeData.getString(
        this.showOnDeviceAiAdvancedSettings_ ? 'onDeviceAiSectionTitle' :
                                               'onDeviceAiEnabledLabel');
  }

  protected getOnDeviceAiToggleLabel_(): string {
    return loadTimeData.getString(
        this.settingsRefresh2026Enabled_ ? 'onDeviceAiModelsToggleLabel' :
                                           'onDeviceAiEnabledLabel');
  }

  protected onOnDeviceAiRowClick_() {
    this.recordInteractionMetrics_(
        AiPageInteractions.ON_DEVICE_AI_CLICK,
        'Settings.AiPage.OnDeviceAiEntryPointClick');

    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().ON_DEVICE_AI);
  }

  protected onOnDeviceAiSubLabelLinkClicked_() {
    OpenWindowProxyImpl.getInstance().openUrl(
        loadTimeData.getString('onDeviceAiLearnMoreUrl'));
  }

  protected onOnDeviceAiSendFeedback_(e: Event) {
    assert(!this.settingsRefresh2026Enabled_);
    e.stopPropagation();
    this.onDeviceAiBrowserProxy_.openFeedbackDialog();
  }

  protected onOnDeviceAiSettingsBooleanControlChange_(e: Event) {
    const enabled = (e.target as SettingsToggleButtonElement).checked;
    this.onDeviceAiBrowserProxy_.setOnDeviceAiEnabled(enabled);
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
  // </if>

  // SettingsViewMixinLit implementation.
  override getFocusConfig() {
    const map = new Map();

    if (routes.OFFER_WRITING_HELP) {
      map.set(routes.OFFER_WRITING_HELP.path, '#composeRowV2');
    }

    if (routes.AI_SUGGESTIONS) {
      map.set(routes.AI_SUGGESTIONS.path, '#aiSuggestionsRow');
    }

    if (this.shouldShowInlineCueMenuInAiPage_() && routes.INLINE_CUE_MENU) {
      map.set(routes.INLINE_CUE_MENU.path, '#inlineCueMenuRow');
    }

    if (routes.SKILLS) {
      map.set(routes.SKILLS.path, '#skillsRow');
    }

    if (routes.DICTATION) {
      map.set(routes.DICTATION.path, '#dictationRow');
    }

    if (routes.AI_AGENTS) {
      map.set(routes.AI_AGENTS.path, '#agentsRow');
    }

    if (routes.VOICE_FEATURES) {
      map.set(routes.VOICE_FEATURES.path, '#voiceFeaturesRow');
    }

    // <if expr="_google_chrome">
    if (routes.ON_DEVICE_AI) {
      map.set(routes.ON_DEVICE_AI.path, '#onDeviceAiRow');
    }
    // </if>

    return map;
  }

  // SettingsViewMixinLit implementation.
  override getAssociatedControlFor(childViewId: string): HTMLElement {
    const ids = [
      'agents',
      'compose',
      'dictation',
      'voiceFeatures',
      'aiSuggestions',
      'inlineCueMenu',
      'skills',
      // <if expr="_google_chrome">
      'onDeviceAi',
      // </if>
    ];
    assert(ids.includes(childViewId));

    let triggerId: string|null = null;
    switch (childViewId) {
      case 'agents':
        assert(this.showAgentsSettings_);
        triggerId = 'agentsRow';
        break;
      case 'compose':
        assert(this.showComposeControl_);
        triggerId = 'composeRowV2';
        break;
      case 'aiSuggestions':
        assert(this.showAiSuggestionsControl_);
        triggerId = 'aiSuggestionsRow';
        break;
      case 'inlineCueMenu':
        assert(
            this.shouldShowInlineCueMenuInAiPage_() &&
            this.showInlineCueMenuControl_);
        triggerId = 'inlineCueMenuRow';
        break;
      case 'skills':
        assert(this.showSkillsSettingPage_);
        triggerId = 'skillsRow';
        break;
      case 'dictation':
        assert(this.showDictationPage_);
        triggerId = 'dictationRow';
        break;
      case 'voiceFeatures':
        assert(this.showVoiceFeaturesPage_);
        triggerId = 'voiceFeaturesRow';
        break;
      // <if expr="_google_chrome">
      case 'onDeviceAi':
        assert(this.showOnDeviceAiAdvancedSettings_);
        triggerId = 'onDeviceAiRow';
        break;
      // </if>
      default:
        assertNotReached();
    }

    assert(triggerId);

    const control = this.shadowRoot.querySelector<HTMLElement>(`#${triggerId}`);
    assert(
        control,
        `Failed to find associated control for child '${childViewId}'`);
    return control;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-ai-page': SettingsAiPageElement;
  }
}

customElements.define(SettingsAiPageElement.is, SettingsAiPageElement);
