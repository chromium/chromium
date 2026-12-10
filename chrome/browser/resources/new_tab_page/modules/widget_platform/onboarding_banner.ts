// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';

import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import type {PresetDetails, WidgetPlatformState} from '../../widget_platform.mojom-webui.js';

import {getCss} from './onboarding_banner.css.js';
import {getHtml} from './onboarding_banner.html.js';
import {WidgetPlatformProxy} from './widget_platform_proxy.js';

interface UndoToastData {
  undo: () => void;
  expectedActivePresetId: string;
  expectedPreviewing: boolean;
}

export interface OnboardingBannerElement {
  $: {
    undoToast: CrToastElement,
  };
}

const OnboardingBannerElementBase = I18nMixinLit(CrLitElement);

/**
 * Banner that introduces the widget platform presets to users starting on the
 * default preset and lets them try, keep, or disable the onboarding preview.
 * The host stays mounted while hidden (`shown_ = false`) so its undo toast
 * survives after keeping or disabling the preview; the banner DOM itself is
 * only rendered while `shown_` is true.
 */
export class OnboardingBannerElement extends OnboardingBannerElementBase {
  static get is() {
    return 'ntp-onboarding-banner';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      focusMode: {type: Boolean},
      shown_: {
        type: Boolean,
        reflect: true,
        attribute: 'shown',
      },
      presets_: {type: Array},
      activePresetId_: {type: String},
      previewing_: {type: Boolean},
      undoToastMessage_: {type: String},
    };
  }

  accessor focusMode: boolean = false;
  protected accessor shown_: boolean = false;
  // Presets from the browser; the banner places the default preset last.
  private accessor presets_: PresetDetails[]|null = null;
  // Null or empty is treated as the default preset.
  private accessor activePresetId_: string|null = null;
  // Current browser onboarding preview state.
  private accessor previewing_: boolean|null = null;
  protected accessor undoToastMessage_: string = '';

  // ID of the preset users start on. Empty or unknown falls back to the first
  // preset.
  private readonly defaultPresetId_: string =
      loadTimeData.getString('widgetPlatformDefaultPresetId');
  private removeStateListener_: (() => void)|null = null;
  private removePresetDetailsListener_: (() => void)|null = null;
  private lastNotifiedShown_: boolean|null = null;
  private undoData_: UndoToastData|null = null;
  private impressionRecorded_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    const proxy = WidgetPlatformProxy.getInstance();
    this.removeStateListener_ =
        proxy.addStateListener((state: WidgetPlatformState) => {
          this.activePresetId_ = state.activePresetId;
          this.previewing_ = state.previewing;
        });
    this.removePresetDetailsListener_ =
        proxy.addPresetDetailsListener((presets: PresetDetails[]) => {
          this.presets_ = presets;
        });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.removePresetDetailsListener_?.();
    this.removePresetDetailsListener_ = null;
    this.removeStateListener_?.();
    this.removeStateListener_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    this.shown_ = Boolean(this.previewing_) && !this.focusMode &&
        (this.presets_?.length ?? 0) > 1;
    if ((changedPrivateProperties.has('activePresetId_') ||
         changedPrivateProperties.has('previewing_')) &&
        this.undoData_ && !this.matchesExpectedState_(this.undoData_)) {
      this.undoData_ = null;
      this.undoToastMessage_ = '';
      this.$.undoToast.hide();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (!this.impressionRecorded_ && this.shown_) {
      this.impressionRecorded_ = true;
      WidgetPlatformProxy.getInstance().handler.recordOnboardingImpression();
    }
    const loaded = this.previewing_ !== null &&
        (!this.previewing_ || this.presets_ !== null);
    if (loaded && this.shown_ !== this.lastNotifiedShown_) {
      this.lastNotifiedShown_ = this.shown_;
      this.fire('onboarding-state-changed', {shown: this.shown_});
    }
  }

  protected getOrderedPresets_(): PresetDetails[] {
    const defaultPreset = this.getDefaultPreset_();
    return defaultPreset ?
        [
          ...(this.presets_ ?? []).filter(preset => preset !== defaultPreset),
          defaultPreset,
        ] :
        [];
  }

  // IDs that match none of the presets are treated like null.
  private getDefaultPreset_(): PresetDetails|undefined {
    return this.presets_?.find(preset => preset.id === this.defaultPresetId_) ??
        this.presets_?.[0];
  }

  private getActivePreset_(): PresetDetails|undefined {
    return this.presets_?.find(preset => preset.id === this.activePresetId_) ??
        this.getDefaultPreset_();
  }

  // Since the banner is only shown when starting from the default preset, any
  // other active preset is a trial.
  private getTrialPreset_(): PresetDetails|undefined {
    const activePreset = this.getActivePreset_();
    return activePreset === this.getDefaultPreset_() ? undefined : activePreset;
  }

  // The preset the primary button offers to try: the first one that is not the
  // default preset.
  private getSuggestedPreset_(): PresetDetails|undefined {
    const defaultPreset = this.getDefaultPreset_();
    return this.presets_?.find(preset => preset !== defaultPreset);
  }

  protected isActivePreset_(preset: PresetDetails): boolean {
    return preset === this.getActivePreset_();
  }

  protected getPresetDescription_(preset: PresetDetails): string {
    return this.isActivePreset_(preset) ?
        this.i18n('widgetPlatformOnboardingCurrentPreset') :
        preset.description;
  }

  protected getPrimaryButtonText_(): string {
    const trialPreset = this.getTrialPreset_();
    if (trialPreset) {
      return this.i18n(
          'widgetPlatformOnboardingKeepPresetButton', trialPreset.label);
    }
    const suggestedPreset = this.getSuggestedPreset_();
    assert(suggestedPreset);
    return this.i18n(
        'widgetPlatformOnboardingTryPresetButton', suggestedPreset.label);
  }

  protected getSecondaryButtonText_(): string {
    if (!this.getTrialPreset_()) {
      return this.i18n('widgetPlatformOnboardingDisableButton');
    }
    const defaultPreset = this.getDefaultPreset_();
    assert(defaultPreset);
    return this.i18n(
        'widgetPlatformOnboardingSwitchBackButton', defaultPreset.label);
  }

  private matchesExpectedState_(data: UndoToastData): boolean {
    return data.expectedActivePresetId === (this.activePresetId_ ?? '') &&
        data.expectedPreviewing === this.previewing_;
  }

  private showUndoToast_(
      message: string, undo: () => void, expectedActivePresetId: string,
      expectedPreviewing: boolean) {
    this.undoData_ = {
      undo,
      expectedActivePresetId,
      expectedPreviewing,
    };
    this.undoToastMessage_ = message;
    this.$.undoToast.show();
  }

  private switchPreset_(targetPreset: PresetDetails) {
    const activePreset = this.getActivePreset_();
    assert(activePreset);
    const previousPresetId = activePreset.id;
    WidgetPlatformProxy.getInstance().handler.setActiveWidgetPreset(
        targetPreset.id, /*previewing=*/ true);
    this.showUndoToast_(
        this.i18n('widgetPlatformOnboardingSwitchedToast', targetPreset.label),
        () => {
          WidgetPlatformProxy.getInstance().handler.setActiveWidgetPreset(
              previousPresetId, /*previewing=*/ true);
        },
        targetPreset.id, /*expectedPreviewing=*/ true);
  }

  private finishPreview_(toastMessage: string) {
    const activePreset = this.getActivePreset_();
    assert(activePreset);
    const currentPresetId = activePreset.id;
    WidgetPlatformProxy.getInstance().handler.setActiveWidgetPreset(
        currentPresetId, /*previewing=*/ false);
    this.showUndoToast_(toastMessage, () => {
      WidgetPlatformProxy.getInstance().handler.setActiveWidgetPreset(
          currentPresetId, /*previewing=*/ true);
    }, currentPresetId, /*expectedPreviewing=*/ false);
  }

  protected onPrimaryButtonClick_() {
    const trialPreset = this.getTrialPreset_();
    if (trialPreset) {
      this.finishPreview_(
          this.i18n('widgetPlatformOnboardingKeptToast', trialPreset.label));
      return;
    }
    const suggestedPreset = this.getSuggestedPreset_();
    assert(suggestedPreset);
    this.switchPreset_(suggestedPreset);
  }

  protected onSecondaryButtonClick_() {
    if (this.getTrialPreset_()) {
      const defaultPreset = this.getDefaultPreset_();
      assert(defaultPreset);
      this.switchPreset_(defaultPreset);
      return;
    }
    this.finishPreview_(this.i18n('widgetPlatformOnboardingDismissedToast'));
  }

  protected onCloseButtonClick_() {
    this.finishPreview_(this.i18n('widgetPlatformOnboardingDismissedToast'));
  }

  protected onPresetClick_(e: Event) {
    const presetId = (e.currentTarget as HTMLElement).dataset['presetId'];
    const preset = this.presets_?.find(p => p.id === presetId);
    assert(preset);
    // The card of the active preset is shown as disabled.
    if (preset !== this.getActivePreset_()) {
      this.switchPreset_(preset);
    }
  }

  protected onUndoButtonClick_() {
    if (!this.undoData_) {
      return;
    }
    const undo = this.undoData_.undo;
    this.undoData_ = null;
    this.undoToastMessage_ = '';
    this.$.undoToast.hide();
    undo();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-onboarding-banner': OnboardingBannerElement;
  }
}

customElements.define(OnboardingBannerElement.is, OnboardingBannerElement);
