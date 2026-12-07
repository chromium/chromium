// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit} from '../../i18n_setup.js';

import {getCss} from './onboarding_banner.css.js';
import {getHtml} from './onboarding_banner.html.js';

export interface OnboardingPresetClickDetail {
  presetId: string;
}

// A preset the banner can show. Its label and description are localized.
export interface OnboardingPreset {
  id: string;
  label: string;
  description: string;
  thumbnailUrl: string;
}

export interface OnboardingBannerElement {
  $: {
    presets: HTMLElement,
    secondaryButton: CrButtonElement,
  };
}

const OnboardingBannerElementBase = I18nMixinLit(CrLitElement);

/**
 * Banner that introduces the widget platform presets to users starting on the
 * default preset and lets them try other presets. It holds no state of its own:
 * it renders the preset state it is given and fires an event for each choice
 * the user makes, leaving it to its parent to hide the banner or apply that
 * choice:
 *   - 'preset-click': the user picked a preset to switch to.
 *   - 'keep-click': the user wants to keep the preset they are trying.
 *   - 'switch-back-click': the user wants to go back to the default preset.
 *   - 'disable-click': the user wants to keep the page as it is, be it on the
 *     default preset or on one they are trying.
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
      presets: {type: Array},
      activePresetId: {type: String},
      defaultPresetId: {type: String},
    };
  }

  // The presets the user can choose from, in the order they are shown in.
  accessor presets: OnboardingPreset[] = [];
  // Null is treated as the default preset.
  accessor activePresetId: string|null = null;
  // ID of the preset users start on. Null is treated as the first preset.
  accessor defaultPresetId: string|null = null;

  // IDs that match none of the presets are treated like null.
  private getDefaultPreset_(): OnboardingPreset|undefined {
    return this.presets.find(preset => preset.id === this.defaultPresetId) ??
        this.presets[0];
  }

  private getActivePreset_(): OnboardingPreset|undefined {
    return this.presets.find(preset => preset.id === this.activePresetId) ??
        this.getDefaultPreset_();
  }

  // Since the banner is only shown when starting from the default preset, any
  // other active preset is a trial.
  private getTrialPreset_(): OnboardingPreset|undefined {
    const activePreset = this.getActivePreset_();
    return activePreset === this.getDefaultPreset_() ? undefined : activePreset;
  }

  // The preset the primary button offers to try: the first one that is not the
  // default preset.
  private getSuggestedPreset_(): OnboardingPreset|undefined {
    const defaultPreset = this.getDefaultPreset_();
    return this.presets.find(preset => preset !== defaultPreset);
  }

  protected isActivePreset_(preset: OnboardingPreset): boolean {
    return preset === this.getActivePreset_();
  }

  protected getPresetDescription_(preset: OnboardingPreset): string {
    return this.isActivePreset_(preset) ?
        this.i18n('widgetPlatformOnboardingCurrentPreset') :
        preset.description;
  }

  protected showPrimaryButton_(): boolean {
    return !!this.getSuggestedPreset_();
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

  protected onPrimaryButtonClick_() {
    if (this.getTrialPreset_()) {
      this.fire('keep-click');
      return;
    }
    const suggestedPreset = this.getSuggestedPreset_();
    assert(suggestedPreset);
    this.firePresetClick_(suggestedPreset.id);
  }

  protected onSecondaryButtonClick_() {
    this.fire(this.getTrialPreset_() ? 'switch-back-click' : 'disable-click');
  }

  protected onCloseButtonClick_() {
    this.fire('disable-click');
  }

  protected onPresetClick_(e: Event) {
    const presetId = (e.currentTarget as HTMLElement).dataset['presetId'];
    assert(presetId);
    // The card of the active preset is shown as disabled.
    if (presetId !== this.getActivePreset_()?.id) {
      this.firePresetClick_(presetId);
    }
  }

  private firePresetClick_(presetId: string) {
    this.fire<OnboardingPresetClickDetail>('preset-click', {presetId});
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-onboarding-banner': OnboardingBannerElement;
  }
}

customElements.define(OnboardingBannerElement.is, OnboardingBannerElement);
