// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_checkbox/cr_checkbox.js';
import '//resources/cr_elements/cr_tabs/cr_tabs.js';

import type {CrCheckboxElement} from '//resources/cr_elements/cr_checkbox/cr_checkbox.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {             //
  ActuationTarget,   //
  FeatureMode,       //
  FormFactor,        //
  FreOverride,       //
  InvocationSource,  //
  Platform,          //
} from '../glic_enums.mojom-webui.js';
import {                            //
  ActuationEligibility,             //
  browserProxyFactory,              //
  FreCompletionWaitMode,            //
  GlicExperimentalTriggeringState,  //
  GlicProviderType,                 //
  GuestUrlPreset,                   //
} from '../glic_internals.mojom-webui.js';
import type {                                   //
             BrowserProxy,                      //
             InternalsDataPayload,              //
             TriggerInvokeFromInternalsOptions, //
} from '../glic_internals.mojom-webui.js';
import {GlicFeature} from '../glic_provider_feature.mojom-webui.js';

import {getCss} from './glic_internals_app.css.js';
import {getHtml} from './glic_internals_app.html.js';

const TAB_GENERAL = 0;
const TAB_DEBUG = 1;
const DEFAULT_TAB_HASH = '#general';

export interface UiLocaleComboOption {
  code: string;
  display: string;
  label?: string;
  isCustom?: boolean;
}

const TAB_HASH_MAP: Record<number, string> = {
  [TAB_GENERAL]: DEFAULT_TAB_HASH,
  [TAB_DEBUG]: '#debug',
};

const GUEST_URL_PRESET_OPTIONS: Array<{value: GuestUrlPreset, label: string}> =
    [
      {value: GuestUrlPreset.kDefault, label: 'Default'},
      {value: GuestUrlPreset.kAutopush, label: 'Autopush'},
      {value: GuestUrlPreset.kStaging, label: 'Staging'},
      {value: GuestUrlPreset.kPreprod, label: 'Preprod'},
      {value: GuestUrlPreset.kProd, label: 'Prod'},
    ];

const GUEST_URL_PRESET_JSON_KEYS =
    new Set(['autopush', 'staging', 'preprod', 'prod']);

function getEnumEntries<E extends Record<string, unknown>>(enumObj: E):
    Array<{name: string, value: number}> {
  return Object.entries(enumObj)
      .filter(
          ([key]) =>
              isNaN(Number(key)) && key !== 'MIN_VALUE' && key !== 'MAX_VALUE')
      .map(([name, value]) => ({name, value: Number(value)}));
}

export class GlicInternalsAppElement extends CrLitElement {
  static get is() {
    return 'glic-internals-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      data_: {type: Object},
      invokePrompts_: {type: Array},
      invokeAutoSubmit_: {type: Boolean},
      invokeFreOverride_: {type: Number},
      invokeFeatureMode_: {type: Number},
      invokeInvocationSource_: {type: Number},
      invokeWaitForPanelOpen_: {type: Boolean},
      invokeFocusOnShow_: {type: Boolean},
      invokeTimeoutMs_: {type: String},
      invokeLogs_: {type: Array},
      invokeSurfaceType_: {type: String},
      invokeZssOverride_: {type: Boolean},
      invokeZssAdditionalContent_: {type: String},
      invokeOpenInForeground_: {type: Boolean},
      invokeActuationTarget_: {type: Number},
      invokeHeadlessActuation_: {type: Boolean},
      actuationTargetEnumValues_: {type: Array},
      invokeShowPanel_: {type: Boolean},
      invokePayloadUniversalCartMetadata_: {type: String},
      invokeFreCompletionWaitMode_: {type: Number},
      freCompletionWaitModeEnumValues_: {type: Array},
      invokeTakeScreenshot_: {type: Boolean},
      invokeSupersedeIfInProgress_: {type: Boolean},
      invokePublicKey_: {type: String},
      invokeAuthSecret_: {type: String},

      selectedTabIndex_: {type: Number},
      invokeConversationType_: {type: String},
      invokeConversationId_: {type: String},
      invokeSpecificTabIndex_: {type: Number},
      invokeSpecificTabsToShareIndices_: {type: Array},
      availableTabs_: {type: Array},
      tabNames_: {type: Array},
      featureModeEnumValues_: {type: Array},
      copyButtonText_: {type: String},
      uiLocaleQuery_: {type: String},
      uiLocaleDropdownOpen_: {type: Boolean},
      uiLocaleActiveIndex_: {type: Number},
      uiLocaleError_: {type: Boolean},
      uiLocaleReloadWarningShown_: {type: Boolean},
      autopushGuestUrlInput_: {type: String},
      stagingGuestUrlInput_: {type: String},
      preprodGuestUrlInput_: {type: String},
      prodGuestUrlInput_: {type: String},
      guestUrlPresetError_: {type: Boolean},
      guestUrlPresetRestartDismissed_: {type: Boolean},
      updatePresetsJsonDialogOpen_: {type: Boolean},
      presetsJsonInput_: {type: String},
      presetsJsonError_: {type: String},
      copyPresetsJsonButtonText_: {type: String},
    };
  }

  protected accessor copyButtonText_: string = 'Copy Diagnostics';
  protected accessor uiLocaleQuery_: string = '';
  protected accessor uiLocaleDropdownOpen_: boolean = false;
  protected accessor uiLocaleActiveIndex_: number = 0;
  protected accessor uiLocaleError_: boolean = false;
  protected accessor uiLocaleReloadWarningShown_: boolean = false;
  protected accessor autopushGuestUrlInput_: string = '';
  protected accessor stagingGuestUrlInput_: string = '';
  protected accessor preprodGuestUrlInput_: string = '';
  protected accessor prodGuestUrlInput_: string = '';
  protected accessor guestUrlPresetError_: boolean = false;
  private accessor guestUrlPresetRestartDismissed_: boolean = false;
  protected accessor updatePresetsJsonDialogOpen_: boolean = false;
  protected accessor presetsJsonInput_: string = '';
  protected accessor presetsJsonError_: string = '';
  protected accessor copyPresetsJsonButtonText_: string = 'Copy JSON';
  private copyResetTimeoutId_: number|null = null;
  private copyPresetsJsonResetTimeoutId_: number|null = null;
  private eventTracker_: EventTracker = new EventTracker();
  private highlightTimeoutId_: number|null = null;
  private currentHighlightedElement_: HTMLElement|null = null;

  protected accessor data_: InternalsDataPayload|undefined;
  protected accessor invokePrompts_: string[] = [''];
  private accessor invokeAutoSubmit_: boolean = true;
  protected accessor invokeFreOverride_: FreOverride = FreOverride.kUnspecified;
  protected accessor invokeFeatureMode_: FeatureMode = FeatureMode.kUnspecified;
  protected accessor invokeInvocationSource_: InvocationSource =
      InvocationSource.kOsButton;
  protected accessor invokeWaitForPanelOpen_: boolean = false;
  protected accessor invokeFocusOnShow_: boolean = true;
  protected accessor invokeTimeoutMs_: string = '';
  protected accessor invokeLogs_: string[] = [];
  protected accessor invokeSurfaceType_: string = 'default';
  protected accessor invokeZssOverride_: boolean = false;
  protected accessor invokeZssAdditionalContent_: string = '';
  protected accessor invokeOpenInForeground_: boolean = true;
  protected accessor invokeActuationTarget_: ActuationTarget =
      ActuationTarget.kAgentDecides;
  protected accessor invokeHeadlessActuation_: boolean = false;
  protected accessor invokeShowPanel_: boolean = true;
  protected accessor invokePayloadUniversalCartMetadata_: string = '';
  protected accessor invokeFreCompletionWaitMode_: FreCompletionWaitMode =
      FreCompletionWaitMode.kDefault;
  private accessor invokeTakeScreenshot_: boolean = false;
  protected accessor invokeSupersedeIfInProgress_: boolean = false;
  protected accessor invokePublicKey_: string =
      'BFlvj1VrkwP8pxa1zSiJZzZ7yeMEO1DOPS' +
      'bNw6XV8NK3Xo++7ql9NTcxNaciYM2eQ/G1ebnwrtRrHyMXEDhN5ck=';
  protected accessor invokeAuthSecret_: string = 'aaaaaaaaaaaaaaaa';
  protected accessor invokeConversationType_: string = 'default';
  protected accessor invokeConversationId_: string = '';
  protected accessor invokeSpecificTabIndex_: number = 0;
  protected accessor invokeSpecificTabsToShareIndices_: number[] = [];
  protected accessor availableTabs_: string[] = [];

  protected accessor selectedTabIndex_: number = 0;
  protected accessor tabNames_: string[] = ['General', 'Debug Controls'];
  protected accessor featureModeEnumValues_:
      Array<{name: string, value: number}> = getEnumEntries(FeatureMode);
  protected accessor actuationTargetEnumValues_:
      Array<{name: string, value: number}> = getEnumEntries(ActuationTarget);
  protected accessor freCompletionWaitModeEnumValues_:
      Array<{name: string, value: number}> =
          getEnumEntries(FreCompletionWaitMode);



  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();

  override connectedCallback() {
    super.connectedCallback();
    this.eventTracker_.add(window, 'hashchange', () => this.onHashChanged_());
    this.fetchInternalsData_(
        /*preserveDirtyPresetInputs=*/ false, /*scrollToHash=*/ true);
    this.refreshOpenTabs_();
    this.onHashChanged_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    if (this.copyResetTimeoutId_ !== null) {
      window.clearTimeout(this.copyResetTimeoutId_);
      this.copyResetTimeoutId_ = null;
    }
    if (this.copyPresetsJsonResetTimeoutId_ !== null) {
      window.clearTimeout(this.copyPresetsJsonResetTimeoutId_);
      this.copyPresetsJsonResetTimeoutId_ = null;
    }
    if (this.highlightTimeoutId_ !== null) {
      window.clearTimeout(this.highlightTimeoutId_);
      this.highlightTimeoutId_ = null;
    }
  }

  private fetchInternalsData_(
      preserveDirtyPresetInputs = false, scrollToHash = false): Promise<void> {
    return this.browserProxy_.handler.getInternalsDataPayload().then(
        async ({internalsData}: {internalsData: InternalsDataPayload}) => {
          const previousData = this.data_;
          this.data_ = internalsData;
          this.syncUiLocaleStateFromData_();
          this.syncGuestUrlPresetInputsFromData_(
              previousData, preserveDirtyPresetInputs);
          if (scrollToHash && window.location.hash) {
            await this.updateComplete;
            const {elementId} = this.resolveTargetHash_(window.location.hash);
            if (elementId) {
              this.scrollToElement_(elementId);
            }
          }
        });
  }

  private syncGuestUrlPresetInputsFromData_(
      previousData: InternalsDataPayload|undefined, preserveDirty: boolean) {
    const config = this.data_?.config;
    if (!config) {
      return;
    }
    const prevConfig = previousData?.config;
    if (!preserveDirty || !prevConfig ||
        this.autopushGuestUrlInput_ === prevConfig.autopushGuestUrl) {
      this.autopushGuestUrlInput_ = config.autopushGuestUrl;
    }
    if (!preserveDirty || !prevConfig ||
        this.stagingGuestUrlInput_ === prevConfig.stagingGuestUrl) {
      this.stagingGuestUrlInput_ = config.stagingGuestUrl;
    }
    if (!preserveDirty || !prevConfig ||
        this.preprodGuestUrlInput_ === prevConfig.preprodGuestUrl) {
      this.preprodGuestUrlInput_ = config.preprodGuestUrl;
    }
    if (!preserveDirty || !prevConfig ||
        this.prodGuestUrlInput_ === prevConfig.prodGuestUrl) {
      this.prodGuestUrlInput_ = config.prodGuestUrl;
    }
    if (!preserveDirty) {
      this.guestUrlPresetError_ = false;
    }
  }

  private formatUiLocaleOverride_(code: string): string {
    if (!code) {
      return '';
    }
    const match =
        this.data_?.config?.availableUiLocales?.find(opt => opt.code === code);
    return match ? `${match.label} (${match.code})` : code;
  }

  private syncUiLocaleStateFromData_() {
    this.uiLocaleError_ = false;
    const currentOverride = this.data_?.config?.uiLocaleOverride ?? '';
    this.uiLocaleQuery_ = this.formatUiLocaleOverride_(currentOverride);
  }

  protected hasUiLocaleOverride_(): boolean {
    return !!this.data_?.config?.uiLocaleOverride;
  }

  protected getDefaultUiLocaleLabel_(): string {
    const browserLocale = this.data_?.debugInfo?.locale;
    return browserLocale ? `Default (Chrome UI language: ${browserLocale})` :
                           'Default (Chrome UI language)';
  }

  protected getOverridingGuestUrlHl_(): string|null {
    return this.data_?.config?.guestUrlExplicitLocale || null;
  }

  protected getFilteredUiLocaleOptions_(): UiLocaleComboOption[] {
    const defaultOption: UiLocaleComboOption = {
      code: '',
      display: this.getDefaultUiLocaleLabel_(),
    };
    const presets: UiLocaleComboOption[] =
        (this.data_?.config?.availableUiLocales ?? []).map(opt => {
          return {
            code: opt.code,
            display: `${opt.label} (${opt.code})`,
            label: opt.label,
          };
        });
    const currentOverride = this.data_?.config?.uiLocaleOverride ?? '';
    const baseOptions: UiLocaleComboOption[] =
        currentOverride && !presets.some(opt => opt.code === currentOverride) ?
        [
          defaultOption,
          {
            code: currentOverride,
            display: `Custom locale (${currentOverride})`,
            isCustom: true,
          },
          ...presets,
        ] :
        [defaultOption, ...presets];
    if (!this.isUiLocaleInputDirty_()) {
      return baseOptions;
    }
    const trimmed = this.uiLocaleQuery_.trim();
    if (!trimmed) {
      return baseOptions;
    }
    const lower = trimmed.toLowerCase();
    const matches: UiLocaleComboOption[] = [];
    if (defaultOption.display.toLowerCase().includes(lower)) {
      matches.push(defaultOption);
    }
    for (const preset of presets) {
      if (preset.display.toLowerCase().includes(lower) ||
          preset.code.toLowerCase().includes(lower)) {
        matches.push(preset);
      }
    }
    const hasExactCode = matches.some(opt => opt.code.toLowerCase() === lower);
    if (!hasExactCode) {
      matches.push({
        code: trimmed,
        display: `Use custom locale code "${trimmed}"`,
        isCustom: true,
      });
    }
    return matches;
  }

  protected getActiveUiLocaleOptionId_(): string {
    if (!this.uiLocaleDropdownOpen_) {
      return '';
    }
    const options = this.getFilteredUiLocaleOptions_();
    if (this.uiLocaleActiveIndex_ < 0 ||
        this.uiLocaleActiveIndex_ >= options.length) {
      return '';
    }
    return `uiLocaleOption-${this.uiLocaleActiveIndex_}`;
  }

  protected isUiLocaleOptionSelected_(code: string): boolean {
    return (this.data_?.config?.uiLocaleOverride ?? '') === code;
  }

  protected isUiLocaleInputDirty_(): boolean {
    const currentOverride = this.data_?.config?.uiLocaleOverride ?? '';
    return this.uiLocaleQuery_.trim() !==
        this.formatUiLocaleOverride_(currentOverride);
  }

  private resolveTypedUiLocale_(): string {
    const trimmed = this.uiLocaleQuery_.trim();
    if (!trimmed || trimmed === this.getDefaultUiLocaleLabel_()) {
      return '';
    }
    const lower = trimmed.toLowerCase();
    for (const opt of this.data_?.config?.availableUiLocales ?? []) {
      const formatted = `${opt.label} (${opt.code})`.toLowerCase();
      if (lower === formatted || lower === opt.code.toLowerCase() ||
          lower === opt.label.toLowerCase()) {
        return opt.code;
      }
    }
    return trimmed;
  }

  private computeDefaultUiLocaleActiveIndex_(options: UiLocaleComboOption[]):
      number {
    if (!this.isUiLocaleInputDirty_()) {
      const currentOverride = this.data_?.config?.uiLocaleOverride ?? '';
      const idx = options.findIndex(opt => opt.code === currentOverride);
      return idx >= 0 ? idx : 0;
    }
    const lower = this.uiLocaleQuery_.trim().toLowerCase();
    if (!lower) {
      return 0;
    }
    const exactIdx = options.findIndex(opt => {
      return !opt.isCustom &&
          (opt.code.toLowerCase() === lower ||
           opt.label?.toLowerCase() === lower ||
           opt.display.toLowerCase() === lower);
    });
    return exactIdx >= 0 ? exactIdx : 0;
  }

  private async openUiLocaleDropdown_() {
    this.uiLocaleDropdownOpen_ = true;
    const options = this.getFilteredUiLocaleOptions_();
    this.uiLocaleActiveIndex_ =
        this.computeDefaultUiLocaleActiveIndex_(options);
    await this.scrollActiveUiLocaleOptionIntoView_();
  }

  private async scrollActiveUiLocaleOptionIntoView_() {
    await this.updateComplete;
    const id = this.getActiveUiLocaleOptionId_();
    if (!id) {
      return;
    }
    const el = this.shadowRoot?.getElementById(id);
    el?.scrollIntoView({block: 'nearest'});
  }

  protected onUiLocaleInputFocus_(e: Event) {
    // Do not open the listbox on bare `focus`: refocusing the internals tab
    // from another surface (such as the Glic side panel) restores focus to the
    // last-focused element before dispatching the click, which would pop the
    // listbox over controls below `#uiLocaleInput`.
    if (!this.isUiLocaleInputDirty_()) {
      (e.target as HTMLInputElement).select();
    }
  }

  protected onUiLocaleInputClick_(e: Event) {
    if (!this.uiLocaleDropdownOpen_) {
      if (!this.isUiLocaleInputDirty_()) {
        (e.target as HTMLInputElement).select();
      }
      this.openUiLocaleDropdown_();
    }
  }

  protected onUiLocaleInputBlur_() {
    this.uiLocaleDropdownOpen_ = false;
  }

  protected onUiLocaleInput_(e: Event) {
    this.uiLocaleQuery_ = (e.target as HTMLInputElement).value;
    this.uiLocaleDropdownOpen_ = true;
    const options = this.getFilteredUiLocaleOptions_();
    this.uiLocaleActiveIndex_ =
        this.computeDefaultUiLocaleActiveIndex_(options);
    this.uiLocaleError_ = false;
    void this.scrollActiveUiLocaleOptionIntoView_();
  }

  protected async onUiLocaleKeydown_(e: KeyboardEvent) {
    const options = this.getFilteredUiLocaleOptions_();
    if (e.key === 'ArrowDown') {
      e.preventDefault();
      if (!this.uiLocaleDropdownOpen_) {
        await this.openUiLocaleDropdown_();
        return;
      }
      if (options.length > 0) {
        this.uiLocaleActiveIndex_ =
            (this.uiLocaleActiveIndex_ + 1) % options.length;
        await this.scrollActiveUiLocaleOptionIntoView_();
      }
      return;
    }
    if (e.key === 'ArrowUp') {
      e.preventDefault();
      if (!this.uiLocaleDropdownOpen_) {
        await this.openUiLocaleDropdown_();
        return;
      }
      if (options.length > 0) {
        this.uiLocaleActiveIndex_ =
            (this.uiLocaleActiveIndex_ - 1 + options.length) % options.length;
        await this.scrollActiveUiLocaleOptionIntoView_();
      }
      return;
    }
    if (e.key === 'Escape') {
      if (this.uiLocaleDropdownOpen_) {
        e.preventDefault();
        this.uiLocaleDropdownOpen_ = false;
        this.syncUiLocaleStateFromData_();
      }
      return;
    }
    if (e.key === 'Enter') {
      e.preventDefault();
      let codeToApply: string;
      if (this.uiLocaleDropdownOpen_ && this.uiLocaleActiveIndex_ >= 0 &&
          this.uiLocaleActiveIndex_ < options.length) {
        codeToApply = options[this.uiLocaleActiveIndex_]!.code;
      } else {
        codeToApply = this.resolveTypedUiLocale_();
      }
      this.uiLocaleDropdownOpen_ = false;
      await this.applyUiLocaleOverride_(codeToApply);
    }
  }

  protected onUiLocaleToggleMousedown_(e: MouseEvent) {
    e.preventDefault();
  }

  protected onUiLocaleToggleClick_() {
    if (this.uiLocaleDropdownOpen_) {
      this.uiLocaleDropdownOpen_ = false;
      return;
    }
    const input =
        this.shadowRoot?.querySelector<HTMLInputElement>('#uiLocaleInput');
    input?.focus();
    this.openUiLocaleDropdown_();
  }

  protected onUiLocaleOptionMousedown_(e: MouseEvent) {
    e.preventDefault();
  }

  protected async onUiLocaleOptionClick_(e: MouseEvent) {
    const code = (e.currentTarget as HTMLElement).dataset['code'] ?? '';
    this.uiLocaleDropdownOpen_ = false;
    this.shadowRoot?.querySelector<HTMLInputElement>('#uiLocaleInput')?.blur();
    await this.applyUiLocaleOverride_(code);
  }

  protected async onApplyUiLocaleClick_() {
    this.uiLocaleDropdownOpen_ = false;
    await this.applyUiLocaleOverride_(this.resolveTypedUiLocale_());
  }

  protected async onResetUiLocaleClick_() {
    this.uiLocaleDropdownOpen_ = false;
    this.uiLocaleError_ = false;
    await this.applyUiLocaleOverride_('');
  }

  protected onDismissUiLocaleReloadClick_() {
    this.uiLocaleReloadWarningShown_ = false;
  }

  private async applyUiLocaleOverride_(locale: string) {
    const previousOverride = this.data_?.config?.uiLocaleOverride ?? '';
    const {success} =
        await this.browserProxy_.handler.setUiLocaleOverride(locale);
    if (!success) {
      this.uiLocaleError_ = true;
      return;
    }
    this.uiLocaleError_ = false;
    await this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
    if ((this.data_?.config?.uiLocaleOverride ?? '') !== previousOverride) {
      this.uiLocaleReloadWarningShown_ = true;
    }
  }

  protected onShowErrorAllowedChange(e: Event) {
    const allowed = (e.target as HTMLInputElement).checked;
    this.data_!.showErrorAllowed = allowed;
    this.browserProxy_.handler.setShowErrorAllowed(allowed);
  }

  protected onExperimentalOptInClick_() {
    this.browserProxy_.handler.showExperimentalOptIn();
  }

  protected isAllConsentMet_(): boolean {
    if (!this.data_?.enablement) {
      return false;
    }
    return this.data_.enablement.glicExperimentalTriggeringState ===
        GlicExperimentalTriggeringState.kReady &&
        this.data_.enablement.freIsConsented &&
        this.data_.enablement.actuationIsConsented;
  }

  protected onGlicConsentChange_(e: CustomEvent<{value: boolean}>) {
    if (!(e.target as HTMLInputElement).checked) {
      this.browserProxy_.handler.revokeGlicConsent();
      this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
    }
  }

  protected onActuationConsentChange_(e: CustomEvent<{value: boolean}>) {
    if (!(e.target as HTMLInputElement).checked) {
      this.browserProxy_.handler.revokeActuationConsent();
      this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
    }
  }

  protected onExperimentalConsentChange_(e: CustomEvent<{value: boolean}>) {
    if (!(e.target as HTMLInputElement).checked) {
      this.browserProxy_.handler.revokeExperimentalTriggeringConsent();
      this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
    }
  }

  protected onHotkeyGlobalScopeMigratedChange_(
      e: CustomEvent<{value: boolean}>) {
    const checked = (e.target as CrCheckboxElement).checked;
    if (this.data_) {
      this.data_.hotkeyGlobalScopeMigratedV2 = checked;
    }
    this.browserProxy_.handler.setHotkeyGlobalScopeMigratedV2(checked);
    this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
  }

  protected getGuestUrlPresetOptions_():
      Array<{value: GuestUrlPreset, label: string}> {
    return GUEST_URL_PRESET_OPTIONS;
  }

  private getGuestUrlPresetLabel_(preset: GuestUrlPreset): string {
    return GUEST_URL_PRESET_OPTIONS.find(opt => opt.value === preset)?.label ??
        'Default';
  }

  protected getActiveGuestUrlPresetLabel_(): string {
    return this.getGuestUrlPresetLabel_(
        this.data_?.config?.guestUrlPreset ?? GuestUrlPreset.kDefault);
  }

  private getSavedGuestUrlForPreset_(preset: GuestUrlPreset): string {
    const config = this.data_?.config;
    if (!config) {
      return '';
    }
    switch (preset) {
      case GuestUrlPreset.kAutopush:
        return config.autopushGuestUrl;
      case GuestUrlPreset.kStaging:
        return config.stagingGuestUrl;
      case GuestUrlPreset.kPreprod:
        return config.preprodGuestUrl;
      case GuestUrlPreset.kProd:
        return config.prodGuestUrl;
      case GuestUrlPreset.kDefault:
        return '';
      default:
        assertNotReachedCase(preset);
    }
  }

  private isValidGuestUrlPreset_(url: string): boolean {
    const parsed = URL.parse(url);
    return parsed !== null &&
        (parsed.protocol === 'http:' || parsed.protocol === 'https:');
  }

  protected isGuestUrlOverriddenByCommandLine_(): boolean {
    return this.supportsGuestUrlPresets_() &&
        Boolean(this.data_?.config?.guestUrlOverriddenByCommandLine);
  }

  protected getActiveGuestUrlPresetStatusNote_(): string {
    if (!this.supportsGuestUrlPresets_()) {
      return '';
    }
    if (this.isGuestUrlOverriddenByCommandLine_()) {
      return '(overridden by --glic-guest-url)';
    }
    if (this.getInvalidSelectedGuestUrlPresetLabel_()) {
      return this.data_?.config?.guestUrlRestartRequired ?
          '(invalid URL; will use Default after restart)' :
          '(invalid URL; using Default)';
    }
    if (this.data_?.config?.guestUrlRestartRequired) {
      return '(restart required)';
    }
    return '';
  }

  protected getInvalidSelectedGuestUrlPresetLabel_(): string|null {
    if (!this.supportsGuestUrlPresets_() ||
        this.isGuestUrlOverriddenByCommandLine_()) {
      return null;
    }
    const preset =
        this.data_?.config?.guestUrlPreset ?? GuestUrlPreset.kDefault;
    if (preset === GuestUrlPreset.kDefault) {
      return null;
    }
    const savedUrl = this.getSavedGuestUrlForPreset_(preset);
    if (!savedUrl || !this.isValidGuestUrlPreset_(savedUrl)) {
      return this.getGuestUrlPresetLabel_(preset);
    }
    return null;
  }

  protected shouldShowGuestUrlPresetRestartBanner_(): boolean {
    return Boolean(this.data_?.config?.guestUrlRestartRequired) &&
        !this.guestUrlPresetRestartDismissed_;
  }

  protected async onGuestUrlPresetChange_(e: Event) {
    const preset =
        Number((e.target as HTMLSelectElement).value) as GuestUrlPreset;
    await this.browserProxy_.handler.setGuestUrlPreset(preset);
    await this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
    this.guestUrlPresetRestartDismissed_ = false;
  }

  protected onRestartBrowserClick_() {
    this.browserProxy_.handler.restartBrowser();
  }

  protected onDismissGuestUrlPresetRestartClick_() {
    this.guestUrlPresetRestartDismissed_ = true;
    this.shadowRoot.querySelector<HTMLSelectElement>('#guestUrlPresetSelect')
        ?.focus();
  }

  protected onAutopushInput_(e: Event) {
    this.autopushGuestUrlInput_ = (e.target as HTMLInputElement).value;
    this.guestUrlPresetError_ = false;
  }

  protected onStagingInput_(e: Event) {
    this.stagingGuestUrlInput_ = (e.target as HTMLInputElement).value;
    this.guestUrlPresetError_ = false;
  }

  protected onPreprodInput_(e: Event) {
    this.preprodGuestUrlInput_ = (e.target as HTMLInputElement).value;
    this.guestUrlPresetError_ = false;
  }

  protected onProdInput_(e: Event) {
    this.prodGuestUrlInput_ = (e.target as HTMLInputElement).value;
    this.guestUrlPresetError_ = false;
  }

  protected async onSavePresetsClick_() {
    const autopush = this.autopushGuestUrlInput_.trim();
    const staging = this.stagingGuestUrlInput_.trim();
    const preprod = this.preprodGuestUrlInput_.trim();
    const prod = this.prodGuestUrlInput_.trim();

    // Validate non-empty HTTP/HTTPS URLs; empty strings clear unused preset
    // slots.
    for (const url of [autopush, staging, preprod, prod]) {
      if (url && !this.isValidGuestUrlPreset_(url)) {
        console.error('Invalid URL: no-op');
        this.guestUrlPresetError_ = true;
        return;
      }
    }
    this.guestUrlPresetError_ = false;
    await this.browserProxy_.handler.setGuestUrlPresets(
        autopush, staging, preprod, prod);
    await this.fetchInternalsData_();
    this.guestUrlPresetRestartDismissed_ = false;
  }

  private getCurrentPresetsJson_(): string {
    const config = this.data_?.config;
    return JSON.stringify(
        {
          autopush: config?.autopushGuestUrl ?? '',
          staging: config?.stagingGuestUrl ?? '',
          preprod: config?.preprodGuestUrl ?? '',
          prod: config?.prodGuestUrl ?? '',
        },
        null, 2);
  }

  protected async onOpenUpdatePresetsJsonClick_() {
    this.presetsJsonInput_ = this.getCurrentPresetsJson_();
    this.presetsJsonError_ = '';
    this.copyPresetsJsonButtonText_ = 'Copy JSON';
    this.updatePresetsJsonDialogOpen_ = true;
    await this.updateComplete;
    const dialog = this.shadowRoot.querySelector<HTMLDialogElement>(
        '#updatePresetsJsonDialog');
    if (this.updatePresetsJsonDialogOpen_ && dialog && !dialog.open) {
      dialog.showModal();
    }
  }

  private closeUpdatePresetsJsonDialog_() {
    const dialog = this.shadowRoot.querySelector<HTMLDialogElement>(
        '#updatePresetsJsonDialog');
    if (dialog?.open) {
      dialog.close();
    }
    this.updatePresetsJsonDialogOpen_ = false;
    this.presetsJsonError_ = '';
    if (this.copyPresetsJsonResetTimeoutId_ !== null) {
      window.clearTimeout(this.copyPresetsJsonResetTimeoutId_);
      this.copyPresetsJsonResetTimeoutId_ = null;
    }
    this.copyPresetsJsonButtonText_ = 'Copy JSON';
  }

  protected onUpdatePresetsJsonDialogClose_(e: Event) {
    if (e.target !==
        this.shadowRoot.querySelector('#updatePresetsJsonDialog')) {
      return;
    }
    this.closeUpdatePresetsJsonDialog_();
  }

  protected onCancelPresetsJsonClick_() {
    this.closeUpdatePresetsJsonDialog_();
  }

  protected onPresetsJsonInput_(e: Event) {
    this.presetsJsonInput_ = (e.target as HTMLTextAreaElement).value;
    this.presetsJsonError_ = '';
  }

  protected async onCopyPresetsJsonClick_() {
    try {
      await navigator.clipboard.writeText(this.presetsJsonInput_);
      if (!this.isConnected) {
        return;
      }
      if (this.copyPresetsJsonResetTimeoutId_ !== null) {
        window.clearTimeout(this.copyPresetsJsonResetTimeoutId_);
      }
      this.copyPresetsJsonButtonText_ = 'Copied!';
      this.copyPresetsJsonResetTimeoutId_ = window.setTimeout(() => {
        this.copyPresetsJsonButtonText_ = 'Copy JSON';
        this.copyPresetsJsonResetTimeoutId_ = null;
      }, 2000);
    } catch (err) {
      console.error('Failed to copy presets JSON to clipboard:', err);
    }
  }

  protected async onApplyPresetsJsonClick_() {
    const raw = this.presetsJsonInput_.trim();
    let autopush = '';
    let staging = '';
    let preprod = '';
    let prod = '';

    if (raw !== '') {
      let parsed: unknown;
      try {
        parsed = JSON.parse(raw);
      } catch {
        this.presetsJsonError_ =
            'Invalid JSON: paste a JSON object with preset keys, or leave ' +
            'empty to clear all presets.';
        return;
      }

      if (parsed !== '') {
        if (typeof parsed !== 'object' || parsed === null ||
            Array.isArray(parsed)) {
          this.presetsJsonError_ =
              'JSON root must be an object (e.g. {"autopush": "https://..."})' +
              ', or leave empty to clear all presets.';
          return;
        }

        const entries = Object.entries(parsed as Record<string, unknown>);
        if (entries.length > 0) {
          const updates: Partial<Record<string, string>> = {};
          for (const [key, value] of entries) {
            if (!GUEST_URL_PRESET_JSON_KEYS.has(key)) {
              this.presetsJsonError_ = `Unknown preset key "${key}". ` +
                  'Allowed keys: autopush, staging, preprod, prod.';
              return;
            }
            if (typeof value !== 'string') {
              this.presetsJsonError_ =
                  `Value for "${key}" must be a string (use "" to clear).`;
              return;
            }
            const trimmed = value.trim();
            if (trimmed && !this.isValidGuestUrlPreset_(trimmed)) {
              this.presetsJsonError_ =
                  `Invalid URL for "${key}" (must be empty or an http/https ` +
                  'URL).';
              return;
            }
            updates[key] = trimmed;
          }

          const config = this.data_?.config;
          autopush =
              updates['autopush'] ?? (config?.autopushGuestUrl ?? '').trim();
          staging =
              updates['staging'] ?? (config?.stagingGuestUrl ?? '').trim();
          preprod =
              updates['preprod'] ?? (config?.preprodGuestUrl ?? '').trim();
          prod = updates['prod'] ?? (config?.prodGuestUrl ?? '').trim();

          const mergedEntries: Array<[string, string]> = [
            ['autopush', autopush],
            ['staging', staging],
            ['preprod', preprod],
            ['prod', prod],
          ];
          for (const [key, url] of mergedEntries) {
            if (url && !this.isValidGuestUrlPreset_(url)) {
              this.presetsJsonError_ = `Existing "${key}" preset has an ` +
                  `invalid URL; include "${key}" in the JSON to update or ` +
                  'clear it (must be empty or an http/https URL).';
              return;
            }
          }
        }
      }
    }

    this.presetsJsonError_ = '';
    this.guestUrlPresetError_ = false;
    await this.browserProxy_.handler.setGuestUrlPresets(
        autopush, staging, preprod, prod);
    await this.fetchInternalsData_();
    this.guestUrlPresetRestartDismissed_ = false;
    this.presetsJsonInput_ = '';
    this.closeUpdatePresetsJsonDialog_();
  }

  protected onGuestUrlQueryParamsInputChange(e: Event) {
    this.data_!.config.guestUrlQueryParams =
        (e.target as HTMLInputElement).value;
  }

  protected onSaveGuestUrlQueryParamsClick_() {
    this.browserProxy_.handler.setGuestUrlQueryParams(
        this.data_!.config.guestUrlQueryParams);
    this.fetchInternalsData_(/*preserveDirtyPresetInputs=*/ true);
  }

  protected onWebContinuityInputChange(e: Event) {
    this.data_!.config.webContinuityOriginatingHostUrl =
        (e.target as HTMLInputElement).value;
  }

  protected onSaveWebContinuityPresetClick_() {
    const errorMsg = this.shadowRoot.querySelector<HTMLDivElement>(
        '#webContinuityInputErrorMsg');
    const url = this.data_!.config.webContinuityOriginatingHostUrl;

    // Validate the URL. If we don't validate here, IPC will kill this
    // renderer on invalid URLs.
    if (url && URL.parse(url) === null) {
      console.error('Invalid URL: no-op');
      errorMsg!.classList.remove('hiddenElement');
      return;
    }
    errorMsg!.classList.add('hiddenElement');
    this.browserProxy_.handler.setWebContinuityOriginatingHostUrlPreset(url);
  }

  protected getActuationEligibilityString_(eligibility: ActuationEligibility):
      string {
    switch (eligibility) {
      case ActuationEligibility.kEligible:
        return 'Eligible';
      case ActuationEligibility.kMissingAccountCapability:
        return 'Missing account capability';
      case ActuationEligibility.kMissingChromeBenefits:
        return 'Missing Chrome benefits';
      case ActuationEligibility.kDisabledByPolicy:
        return 'Disabled by policy';
      case ActuationEligibility.kPlatformUnsupported:
        return 'Platform unsupported';
      case ActuationEligibility.kEnterpriseWithoutManagement:
        return 'Enterprise account without management. Default pref disabled.';
      case ActuationEligibility.kProviderUnsupported:
        return 'Not supported';
      default:
        assertNotReachedCase(eligibility);
    }
  }

  protected getExperimentalTriggeringStateString_(
      state: GlicExperimentalTriggeringState): string {
    return GlicExperimentalTriggeringState[state] || 'Unknown';
  }

  // Returns the badge class for `eligibility`. A provider that doesn't support
  // actuation is neutral, like the other unsupported sub-features.
  protected getActuationEligibilityBadgeClass_(
      eligibility: ActuationEligibility): string {
    if (eligibility === ActuationEligibility.kEligible) {
      return 'badge-success';
    }
    if (eligibility === ActuationEligibility.kProviderUnsupported) {
      return 'badge-neutral';
    }
    return 'badge-error';
  }

  protected computeOverallStatus_(): {enabled: boolean, reason?: string} {
    if (!this.data_ || !this.data_.enablement) {
      return {enabled: false, reason: 'Loading or unavailable'};
    }
    const e = this.data_.enablement;
    if (!e.featureEnabled) {
      return {enabled: false, reason: 'Disabled by Chrome feature flag'};
    }
    if (!e.isRegularProfile) {
      return {
        enabled: false,
        reason: 'Not a regular user profile (e.g. Incognito or Guest)',
      };
    }
    if (!e.allowedByCountryFilter) {
      return {enabled: false, reason: 'Blocked by country filter'};
    }
    if (!e.allowedByLocaleFilter) {
      return {enabled: false, reason: 'Blocked by UI locale filter'};
    }
    if (!e.allowedByChromePolicy) {
      return {enabled: false, reason: 'Disabled by enterprise Chrome policy'};
    }
    if (!e.allowedByRemoteAdmin) {
      return {enabled: false, reason: 'Disabled by server-side admin policy'};
    }
    if (!e.allowedByRemoteOther) {
      return {enabled: false, reason: 'Disabled by server-side configuration'};
    }
    if (!e.isRolledOut) {
      return {enabled: false, reason: 'Profile not in rollout group'};
    }
    if (!e.primaryAccountIsCapable) {
      return {
        enabled: false,
        reason: 'Primary account lacks Gemini capabilities',
      };
    }
    if (!e.primaryAccountIsFullySignedIn) {
      return {enabled: false, reason: 'Primary account not fully signed in'};
    }
    if (!e.freIsConsented) {
      return {
        enabled: false,
        reason: 'First Run Experience (FRE) consent not completed',
      };
    }
    return {enabled: true};
  }

  protected onRefreshClick_() {
    this.fetchInternalsData_();
    this.refreshOpenTabs_();
  }

  private getChromeVersion_(): string {
    if (loadTimeData.isInitialized()) {
      try {
        const browserVersion = loadTimeData.getString('browserVersion');
        if (browserVersion) {
          return browserVersion;
        }
      } catch {
        // Fall back below if key is not found.
      }
      try {
        const version = loadTimeData.getString('version');
        if (version) {
          const modifier = loadTimeData.getString('version_modifier');
          const arch = loadTimeData.getString('version_processor_variation');
          return [version, modifier, arch].filter(Boolean).join(' ');
        }
      } catch {
        // Fall back below.
      }
    }
    const match = navigator.userAgent.match(/Chrome\/([0-9.]+)/);
    return match?.[1] ?? 'Unknown';
  }

  private getDiagnosticsMarkdown_(): string {
    if (!this.data_) {
      return '# Glic Internals Diagnostics\n\nNo diagnostics data available.';
    }

    const lines: string[] = [];
    const overall = this.computeOverallStatus_();

    lines.push('# Glic Internals Diagnostics');
    lines.push('');
    lines.push(`- **Timestamp:** ${new Date().toISOString()}`);
    lines.push(`- **Chrome Version:** ${this.getChromeVersion_()}`);
    if (loadTimeData.isInitialized()) {
      try {
        const revision = loadTimeData.getString('cl');
        if (revision) {
          lines.push(`- **Revision:** ${revision}`);
        }
      } catch {
        // Ignore if key is not present.
      }
    }
    lines.push(`- **Overall Status:** ${
        overall.enabled ? 'Eligible & Enabled' : 'Blocked / Ineligible'}`);
    if (!overall.enabled && overall.reason) {
      lines.push(`- **Blocking Reason:** ${overall.reason}`);
    }
    if (this.data_.debugInfo) {
      lines.push(`- **Platform:** ${
          this.getPlatformString_(this.data_.debugInfo.platform)}`);
      lines.push(`- **Form Factor:** ${
          this.getFormFactorString_(this.data_.debugInfo.formFactor)}`);
    }
    lines.push(`- **User Agent:** ${navigator.userAgent}`);
    lines.push('');

    const generalContents = this.shadowRoot?.querySelector('#general-contents');
    if (generalContents) {
      const cards = generalContents.querySelectorAll('.card');
      for (const card of cards) {
        const headerEl = card.querySelector('.card-header');
        const headerText = headerEl?.textContent?.trim();
        const table = card.querySelector('table');
        if (!table) {
          continue;
        }
        const tableMd = this.tableToMarkdown_(table);
        if (!tableMd) {
          continue;
        }
        if (headerText) {
          lines.push(`## ${headerText}`);
          lines.push('');
        }
        lines.push(tableMd);
        lines.push('');
      }
    }

    return lines.join('\n');
  }

  private cleanTableCellText_(text: string): string {
    return text.replace(/\s+/g, ' ').replace(/\|/g, '\\|').trim();
  }

  private tableToMarkdown_(table: HTMLTableElement): string {
    const headerCells = Array.from(table.querySelectorAll('thead th'));
    if (headerCells.length === 0) {
      return '';
    }

    const headers =
        headerCells.map(th => this.cleanTableCellText_(th.textContent ?? ''));
    const lines: string[] = [
      `| ${headers.join(' | ')} |`,
      `| ${headers.map(() => ':---').join(' | ')} |`,
    ];

    const rowElements = Array.from(table.querySelectorAll('tbody tr'));
    for (const row of rowElements) {
      const cells =
          Array.from(row.querySelectorAll('td'))
              .map(td => this.cleanTableCellText_(td.textContent ?? ''));
      if (cells.length === 0) {
        continue;
      }
      while (cells.length < headers.length) {
        cells.push('');
      }
      lines.push(`| ${cells.join(' | ')} |`);
    }

    return lines.join('\n');
  }

  protected async onCopyDiagnosticsClick_() {
    await this.updateComplete;
    const text = this.getDiagnosticsMarkdown_();
    try {
      await navigator.clipboard.writeText(text);
      if (this.copyResetTimeoutId_ !== null) {
        window.clearTimeout(this.copyResetTimeoutId_);
      }
      this.copyButtonText_ = 'Copied!';
      this.copyResetTimeoutId_ = window.setTimeout(() => {
        this.copyButtonText_ = 'Copy Diagnostics';
        this.copyResetTimeoutId_ = null;
      }, 2000);
    } catch (err) {
      console.error('Failed to copy diagnostics to clipboard:', err);
    }
  }

  protected isExperimentalOptInConsentMet_(): boolean {
    return this.data_?.enablement?.glicExperimentalTriggeringState ===
        GlicExperimentalTriggeringState.kReady;
  }

  protected getTableData_():
      Array<{label: string, value: boolean, skipped?: boolean}> {
    if (!this.data_ || !this.data_.enablement) {
      return [];
    }

    // The Gemini account eligibility checks are skipped for some providers
    // (e.g. Gemini Enterprise), and then read as passed.
    const skipped = !this.data_.enablement.geminiAccountEligibilityChecked;
    return [
      {
        label: 'Enabled by Chrome Flags',
        value: this.data_.enablement.featureEnabled,
      },
      {
        label: 'Regular profile',
        value: this.data_.enablement.isRegularProfile,
      },
      {
        label: 'Pref or flag based rollout (flag or pref) applies',
        value: this.data_.enablement.isRolledOut,
        skipped,
      },
      {
        label: 'Account exists and has the Gemini in Chrome capability',
        value: this.data_.enablement.primaryAccountIsCapable,
        skipped,
      },
      {
        label: 'Account exists and is fully signed-in',
        value: this.data_.enablement.primaryAccountIsFullySignedIn,
        skipped,
      },
      {
        label:
            'Chrome Enterprise policy allows this feature (or doesn\'t apply)',
        value: this.data_.enablement.allowedByChromePolicy,
        skipped,
      },
      {
        label: 'Server side admin allows this feature',
        value: this.data_.enablement.allowedByRemoteAdmin,
        skipped,
      },
      {
        label: 'Server side allows this feature (Not admin policy)',
        value: this.data_.enablement.allowedByRemoteOther,
        skipped,
      },
      {
        label: 'User did pass the FRE',
        value: this.data_.enablement.freIsConsented,
      },
      {
        label: 'User accepted actuation consent',
        value: this.data_.enablement.actuationIsConsented,
        skipped: !this.isActuationSupported_(),
      },
      {
        label: 'Passed country filter',
        value: this.data_.enablement.allowedByCountryFilter,
      },
      {
        label: 'Passed locale filter',
        value: this.data_.enablement.allowedByLocaleFilter,
      },
    ];
  }

  protected getInvocationSourceOptions_():
      Array<{name: string, value: number}> {
    return getEnumEntries(InvocationSource);
  }

  protected onInvokePromptInput_(e: Event) {
    const input = e.target as HTMLInputElement;
    const index = Number(input.dataset['index']);
    const newPrompts = [...this.invokePrompts_];
    newPrompts[index] = input.value;
    this.invokePrompts_ = newPrompts;
  }

  protected onAddPromptClick_() {
    this.invokePrompts_ = [...this.invokePrompts_, ''];
  }

  protected onRemovePromptClick_(e: Event) {
    if (this.invokePrompts_.length <= 1) {
      return;
    }
    const button = e.currentTarget as HTMLElement;
    const indexToRemove = Number(button.dataset['index']);
    this.invokePrompts_ =
        this.invokePrompts_.filter((_, index) => index !== indexToRemove);
  }

  protected onInvokeAutoSubmitChange_(e: Event) {
    this.invokeAutoSubmit_ = (e.target as HTMLInputElement).checked;
  }

  protected onInvokeFreOverrideChange_(e: Event) {
    this.invokeFreOverride_ = Number((e.target as HTMLSelectElement).value);
  }

  protected onInvokeFeatureModeChange_(e: Event) {
    this.invokeFeatureMode_ = Number((e.target as HTMLSelectElement).value);
  }

  protected onInvokeInvocationSourceChange_(e: Event) {
    this.invokeInvocationSource_ =
        Number((e.target as HTMLSelectElement).value);
  }
  protected onInvokeWaitForPanelOpenChange_(e: Event) {
    this.invokeWaitForPanelOpen_ = (e.target as HTMLInputElement).checked;
  }
  protected onInvokeFocusOnShowChange_(e: Event) {
    this.invokeFocusOnShow_ = (e.target as HTMLInputElement).checked;
  }
  protected onInvokeTimeoutMsInput_(e: Event) {
    this.invokeTimeoutMs_ = (e.target as HTMLInputElement).value;
  }

  protected onInvokeConversationTypeChange_(e: Event) {
    this.invokeConversationType_ = (e.target as HTMLSelectElement).value;
  }

  protected onInvokeConversationIdInput_(e: Event) {
    this.invokeConversationId_ = (e.target as HTMLInputElement).value;
  }

  protected onPayloadUniversalCartMetadataInput_(e: Event) {
    this.invokePayloadUniversalCartMetadata_ =
        (e.target as HTMLInputElement).value;
  }

  protected async onInvokeSurfaceTypeChange_(e: Event) {
    this.invokeSurfaceType_ = (e.target as HTMLSelectElement).value;
    if (this.invokeSurfaceType_ === 'specificTab') {
      await this.refreshOpenTabs_();
    }
  }

  private async refreshOpenTabs_() {
    const {tabTitles} = await this.browserProxy_.handler.getOpenTabs();
    this.availableTabs_ = tabTitles;
    this.invokeSpecificTabIndex_ = 0;
  }

  protected onRefreshTabsClick_() {
    this.refreshOpenTabs_();
  }

  protected onInvokeSpecificTabIndexChange_(e: Event) {
    this.invokeSpecificTabIndex_ =
        Number((e.target as HTMLSelectElement).value);
  }

  protected onInvokeSpecificTabsToShareIndexChange_(e: Event) {
    const select = e.target as HTMLSelectElement;
    const indexInArray = Number(select.dataset['index']);
    const newIndices = [...this.invokeSpecificTabsToShareIndices_];
    newIndices[indexInArray] = Number(select.value);
    this.invokeSpecificTabsToShareIndices_ = newIndices;
  }

  protected onRemoveTabsToShareIndexClick_(e: Event) {
    const button = e.target as HTMLElement;
    const indexToRemove = Number(button.dataset['index']);
    this.invokeSpecificTabsToShareIndices_ =
        this.invokeSpecificTabsToShareIndices_.filter(
            (_, index) => index !== indexToRemove);
  }

  protected onAddTabsToShareIndexClick_() {
    this.invokeSpecificTabsToShareIndices_ =
        [...this.invokeSpecificTabsToShareIndices_, 0];
  }

  protected onInvokeZssOverrideChange_(e: Event) {
    this.invokeZssOverride_ = (e.target as HTMLInputElement).checked;
  }

  protected onInvokeZssAdditionalContentInput_(e: Event) {
    this.invokeZssAdditionalContent_ = (e.target as HTMLInputElement).value;
  }

  protected onInvokeOpenInForegroundChange(e: Event) {
    this.invokeOpenInForeground_ = (e.target as HTMLInputElement).checked;
  }

  protected onInvokeActuationTargetChange_(e: Event) {
    this.invokeActuationTarget_ = Number((e.target as HTMLSelectElement).value);
  }

  protected isTargetSurfaceSelected_(): boolean {
    return this.invokeActuationTarget_ === ActuationTarget.kTargetSurface;
  }

  protected onInvokeHeadlessActuationChange_(e: Event) {
    this.invokeHeadlessActuation_ = (e.target as HTMLInputElement).checked;
  }

  protected onInvokeShowPanelChange_(e: Event) {
    this.invokeShowPanel_ = (e.target as HTMLInputElement).checked;
  }
  protected onInvokeFreCompletionWaitModeChange_(e: Event) {
    this.invokeFreCompletionWaitMode_ =
        Number((e.target as HTMLSelectElement).value);
  }
  protected onInvokeTakeScreenshotChange_(e: Event) {
    this.invokeTakeScreenshot_ = (e.target as HTMLInputElement).checked;
  }
  protected onInvokeSupersedeIfInProgressChange_(e: Event) {
    this.invokeSupersedeIfInProgress_ = (e.target as HTMLInputElement).checked;
  }
  protected onInvokePublicKeyInput_(e: Event) {
    this.invokePublicKey_ = (e.target as HTMLInputElement).value;
  }
  protected onInvokeAuthSecretInput_(e: Event) {
    this.invokeAuthSecret_ = (e.target as HTMLInputElement).value;
  }
  // Builds the invoke options from the Debug Controls tab.
  private buildInvokeOptions_(): TriggerInvokeFromInternalsOptions {
    let surface: TriggerInvokeFromInternalsOptions['surface'];
    if (this.invokeSurfaceType_ === 'newTab') {
      surface = {newTab: {openInForeground: this.invokeOpenInForeground_}};
    } else {
      surface = {defaultSurface: {}};
    }

    let payload: TriggerInvokeFromInternalsOptions['payload'] = null;
    if (this.supportsClientInvoke_() &&
        this.invokeInvocationSource_ === InvocationSource.kUniversalCart) {
      const bytes = this.invokePayloadUniversalCartMetadata_ ?
          Array.from(
              atob(this.invokePayloadUniversalCartMetadata_),
              c => c.charCodeAt(0)) :
          [];
      payload = {
        universalCart: {
          serializedMetadata: bytes,
        },
      };
    }

    let conversationSelection:
        TriggerInvokeFromInternalsOptions['conversation'] = {
          defaultConversation: {},
        };
    if (this.invokeConversationType_ === 'new') {
      conversationSelection = {newConversation: {}};
    } else if (this.invokeConversationType_ === 'conversationId') {
      conversationSelection = {conversationId: this.invokeConversationId_};
    }

    return {
      invocationSource: this.invokeInvocationSource_,
      prompts: this.invokePrompts_.filter(prompt => prompt.length > 0),
      conversation: conversationSelection,
      featureMode: this.invokeFeatureMode_,
      disableZss: false,
      zssAdditionalContent: this.invokeZssOverride_ ?
          (this.invokeZssAdditionalContent_ || null) :
          null,
      skillId: null,
      errorMessage: null,
      timeout: this.invokeTimeoutMs_ ?
          {microseconds: BigInt(Number(this.invokeTimeoutMs_) * 1000)} :
          null,
      autoSubmit: this.autoSubmits_(),
      freOverride: this.invokeFreOverride_,
      waitForPanelOpen: this.invokeWaitForPanelOpen_,
      focusOnShow: this.invokeFocusOnShow_,
      freCompletionWaitMode: this.invokeFreCompletionWaitMode_,
      surface: surface,
      specificTabIndex: this.invokeSurfaceType_ === 'specificTab' ?
          this.invokeSpecificTabIndex_ :
          null,
      specificTabsToShareIndices:
          this.invokeSpecificTabsToShareIndices_.length > 0 ?
          this.invokeSpecificTabsToShareIndices_ :
          null,
      actuationTarget: this.invokeActuationTarget_,
      showPanel: this.autoSubmits_() ? this.invokeShowPanel_ : null,
      payload: payload,
      takeScreenshot: this.takesScreenshot_(),
      supersedeIfInProgress: this.invokeSupersedeIfInProgress_,
      headlessActuation: this.isTargetSurfaceSelected_() &&
          this.autoSubmits_() && this.invokeHeadlessActuation_,
      keyConfig: (this.invokePublicKey_ || this.invokeAuthSecret_) ? {
        publicKey: this.invokePublicKey_,
        authSecret: this.invokeAuthSecret_,
      } :
                                                                     null,
    };
  }

  protected async onTriggerInvokeClick_() {
    const options = this.buildInvokeOptions_();

    const invocationSourceMap =
        InvocationSource as unknown as Record<number, string>;
    const featureModeMap = FeatureMode as unknown as Record<number, string>;
    const freOverrideMap = FreOverride as unknown as Record<number, string>;
    const freCompletionWaitModeMap =
        FreCompletionWaitMode as unknown as Record<number, string>;
    const actuationTargetMap =
        ActuationTarget as unknown as Record<number, string>;

    const optionsString = JSON.stringify(options, (key, value) => {
      if (typeof value === 'bigint') {
        value = value.toString();
      }
      if (value === null || value === undefined) {
        return undefined;
      }
      if (Array.isArray(value) && value.length === 0) {
        return undefined;
      }
      if (key === 'conversation') {
        if (value.defaultConversation &&
            Object.keys(value.defaultConversation).length === 0) {
          return undefined;
        }
      }
      if (key === 'surface') {
        if (value.defaultSurface &&
            Object.keys(value.defaultSurface).length === 0) {
          return undefined;
        }
      }
      if (key === 'freOverride' && value === FreOverride.kUnspecified) {
        return undefined;
      }
      if (key === 'featureMode' && value === FeatureMode.kUnspecified) {
        return undefined;
      }
      if (key === 'actuationTarget' &&
          value === ActuationTarget.kAgentDecides) {
        return undefined;
      }
      if (key === 'disableZss' && value === false) {
        return undefined;
      }
      if (key === 'waitForPanelOpen' && value === false) {
        return undefined;
      }
      if (key === 'focusOnShow' && value === true) {
        return undefined;
      }

      if (key === 'invocationSource') {
        return `${value} (${invocationSourceMap[value as number]})`;
      }
      if (key === 'featureMode') {
        return `${value} (${featureModeMap[value as number]})`;
      }
      if (key === 'freOverride') {
        return `${value} (${freOverrideMap[value as number]})`;
      }
      if (key === 'freCompletionWaitMode') {
        return `${value} (${freCompletionWaitModeMap[value as number]})`;
      }
      if (key === 'actuationTarget') {
        return `${value} (${actuationTargetMap[value as number]})`;
      }
      return value;
    }, 2);

    this.invokeLogs_ = [
      `[${new Date().toLocaleTimeString()}] TRIGGERING INVOKE with options:\n${
          optionsString}`,
    ];
    console.info(this.invokeLogs_[0]);

    const {success, errorMessage} =
        await this.browserProxy_.handler.triggerInvokeFromInternalsAction(
            options);
    const timestamp = new Date().toLocaleTimeString();
    const logEntry =
        `[${timestamp}] ${success ? 'SUCCESS' : 'ERROR: ' + errorMessage}`;
    this.invokeLogs_ = [...this.invokeLogs_, logEntry];
    console.info(logEntry);
  }

  protected getPlatformString_(platform: Platform): string {
    switch (platform) {
      case Platform.kMacOS:
        return 'macOS';
      case Platform.kWindows:
        return 'Windows';
      case Platform.kLinux:
        return 'Linux';
      case Platform.kChromeOS:
        return 'ChromeOS';
      case Platform.kAndroid:
        return 'Android';
      case Platform.kUnknown:
        return 'Unknown';
      default:
        assertNotReachedCase(platform);
    }
  }

  protected getFormFactorString_(formFactor: FormFactor): string {
    switch (formFactor) {
      case FormFactor.kDesktop:
        return 'Desktop';
      case FormFactor.kPhone:
        return 'Phone';
      case FormFactor.kTablet:
        return 'Tablet';
      case FormFactor.kUnknown:
        return 'Unknown';
      default:
        assertNotReachedCase(formFactor);
    }
  }

  private isGeminiEnterprise_(): boolean {
    return this.data_?.provider === GlicProviderType.kGeminiEnterprise;
  }

  protected getProviderName_(): string {
    return this.isGeminiEnterprise_() ? 'Gemini Enterprise' : 'Gemini';
  }

  // Whether the profile's provider supports `feature`. False until the data
  // loads.
  protected supportsFeature_(feature: GlicFeature): boolean {
    return !!this.data_?.supportedFeatures.includes(feature);
  }

  // Whether the profile's provider supports actuation. False until the data
  // loads.
  protected isActuationSupported_(): boolean {
    return !!this.data_ &&
        this.data_.enablement.actuationEligibility !==
        ActuationEligibility.kProviderUnsupported;
  }

  // Whether to enable the client invoke controls (prompts, auto submit, feature
  // mode, FRE override, FRE completion wait mode, actuation target and the
  // Universal Cart payload). False until the data loads.
  // TODO(b/578011795): Enable them for Gemini Enterprise once its web client
  // handles invoke.
  protected supportsClientInvoke_(): boolean {
    return !!this.data_ && !this.isGeminiEnterprise_();
  }

  // While the auto submit control is disabled, invokes don't auto submit. Show
  // Panel and Use Headless Page follow this.
  protected autoSubmits_(): boolean {
    return this.supportsClientInvoke_() && this.invokeAutoSubmit_;
  }

  // Whether invokes take a test screenshot. Like `autoSubmits_()`, this ignores
  // the checkbox while it's disabled.
  protected takesScreenshot_(): boolean {
    return this.supportsFeature_(
               GlicFeature.kExperimentalTriggeringScreenshot) &&
        this.invokeTakeScreenshot_;
  }

  // Whether to enable the guest URL preset controls.
  protected supportsGuestUrlPresets_(): boolean {
    return this.supportsFeature_(GlicFeature.kGuestUrlPresetControls);
  }

  protected getDebugSettingsData_():
      Array<{label: string, value: string|boolean}> {
    if (!this.data_ || !this.data_.debugInfo) {
      return [];
    }

    const debugInfo = this.data_.debugInfo;
    const settings: Array<{label: string, value: string | boolean}> = [
      {
        label: 'GlicActor Feature Flag',
        value: debugInfo.glicActorFeatureEnabled,
      },
      {
        label: 'GlicRollout Feature Flag',
        value: debugInfo.glicRolloutFeatureEnabled,
      },
      {
        label: 'GlicTieredRollout Feature Flag',
        value: debugInfo.glicTieredRolloutFeatureEnabled,
      },
      {
        label: 'GlicTieredRolloutV2 Feature Flag',
        value: debugInfo.glicTieredRolloutV2FeatureEnabled,
      },
      {
        label: 'GlicSubscriptionBenefitsEligibility Feature Flag',
        value: debugInfo.glicSubscriptionBenefitsEligibilityFeatureEnabled,
      },
      {
        label: 'Platform',
        value: this.getPlatformString_(debugInfo.platform),
      },
      {
        label: 'Form Factor',
        value: this.getFormFactorString_(debugInfo.formFactor),
      },
      {
        label: 'Launcher Hotkey',
        value: debugInfo.hotkey || 'None',
      },
      {
        label: 'Locale',
        value: debugInfo.locale || 'None',
      },
      {
        label: 'Permanent Country Code',
        value: debugInfo.permanentCountryCode || 'None',
      },
      {
        label: 'Session Country Code',
        value: debugInfo.sessionCountryCode || 'None',
      },
      {
        label: 'System Requirement Met',
        value: debugInfo.systemRequirementMet,
      },
      {
        label: 'OS Version Supported',
        value: debugInfo.osVersionSupported,
      },
      {
        label: 'Anchor Entrypoint Override Active',
        value: debugInfo.anchorEntrypointOverrideActive,
      },
      {
        label: 'Primary Account Needs Signed In',
        value: debugInfo.primaryAccountNeedsSignedIn,
      },
      {
        label: 'Dogfood Client Status',
        value: debugInfo.dogfoodStatus,
      },
    ];

    if (debugInfo.booleanSettings) {
      for (const [key, val] of Object.entries(debugInfo.booleanSettings)) {
        settings.push({
          label: key,
          value: val,
        });
      }
    }

    return settings;
  }

  protected onSelectedTabIndexSelectedChanged_(
      e: CustomEvent<{value: number}>) {
    const newIndex = e.detail.value;
    if (this.selectedTabIndex_ === newIndex) {
      return;
    }
    this.selectedTabIndex_ = newIndex;
    const targetHash = TAB_HASH_MAP[newIndex] ?? DEFAULT_TAB_HASH;
    const currentHash = window.location.hash;
    if (currentHash !== targetHash &&
        !currentHash.startsWith(targetHash + '.')) {
      window.location.hash = targetHash;
    }
  }

  protected onTabsClick_(e: MouseEvent) {
    const tab = e.composedPath().find(el => {
      return el instanceof HTMLElement && el.classList.contains('tab');
    }) as HTMLElement |
        undefined;
    if (!tab || tab.dataset['index'] === undefined) {
      return;
    }
    const clickedIndex = Number(tab.dataset['index']);
    const targetHash = TAB_HASH_MAP[clickedIndex] ?? DEFAULT_TAB_HASH;
    if (window.location.hash !== targetHash) {
      window.location.hash = targetHash;
    }
  }

  protected onSectionLinkClick_(e: MouseEvent) {
    if (e.button !== 0 || e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) {
      return;
    }
    e.preventDefault();

    const anchor = (e.currentTarget as HTMLElement)
                       .closest<HTMLAnchorElement>('a.section-link');
    const targetHash = anchor?.getAttribute('href');
    if (!targetHash) {
      return;
    }

    if (window.location.hash !== targetHash) {
      window.location.hash = targetHash;
    } else {
      const id = targetHash.startsWith('#') ? targetHash.slice(1) : targetHash;
      this.scrollToElement_(id);
    }
  }

  private resolveTargetHash_(rawHash: string): {
    targetHash: string,
    tabIndex: number,
    elementId?: string,
  } {
    let hash = rawHash.trim().toLowerCase();
    if (!hash || hash === '#') {
      return {
        targetHash: DEFAULT_TAB_HASH,
        tabIndex: TAB_GENERAL,
      };
    }
    if (!hash.startsWith('#')) {
      hash = '#' + hash;
    }

    for (const [indexStr, tabHash] of Object.entries(TAB_HASH_MAP)) {
      const tabIndex = Number(indexStr);
      if (hash === tabHash) {
        return {targetHash: tabHash, tabIndex};
      }
      if (hash.startsWith(tabHash + '.')) {
        return {
          targetHash: hash,
          tabIndex,
          elementId: hash.slice(1),
        };
      }
    }

    return {
      targetHash: DEFAULT_TAB_HASH,
      tabIndex: TAB_GENERAL,
    };
  }

  private async onHashChanged_() {
    const {targetHash, tabIndex, elementId} =
        this.resolveTargetHash_(window.location.hash);

    if (this.selectedTabIndex_ !== tabIndex) {
      this.selectedTabIndex_ = tabIndex;
    }

    await this.updateComplete;

    if (elementId) {
      this.scrollToElement_(elementId);
    } else if (Object.values(TAB_HASH_MAP).includes(targetHash)) {
      window.scrollTo({top: 0, behavior: 'smooth'});
    }
  }

  private scrollToElement_(elementId: string) {
    if (!this.shadowRoot) {
      return;
    }

    const element = this.shadowRoot.getElementById(elementId);
    if (!element) {
      return;
    }

    element.scrollIntoView({behavior: 'smooth', block: 'start'});

    // Clear any pending highlight timeout and remove highlight from any
    // previously highlighted element.
    if (this.highlightTimeoutId_ !== null) {
      window.clearTimeout(this.highlightTimeoutId_);
      this.highlightTimeoutId_ = null;
    }
    if (this.currentHighlightedElement_) {
      this.currentHighlightedElement_.classList.remove('highlight-target');
    }

    // Trigger pulse animation. Removing and re-adding the class with a forced
    // reflow (by reading offsetWidth) restarts the CSS animation if the element
    // was already highlighted.
    element.classList.remove('highlight-target');
    void element.offsetWidth;
    element.classList.add('highlight-target');
    this.currentHighlightedElement_ = element;

    this.highlightTimeoutId_ = window.setTimeout(() => {
      element.classList.remove('highlight-target');
      if (this.currentHighlightedElement_ === element) {
        this.currentHighlightedElement_ = null;
      }
      this.highlightTimeoutId_ = null;
    }, 1500);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'glic-internals-app': GlicInternalsAppElement;
  }
}

customElements.define(GlicInternalsAppElement.is, GlicInternalsAppElement);
