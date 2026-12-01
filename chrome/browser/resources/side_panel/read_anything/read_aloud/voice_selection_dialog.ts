// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_dialog/cr_dialog.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_radio_group/cr_radio_group.js';
import '//resources/cr_elements/cr_radio_button/cr_radio_button.js';
import '../app/icons.html.js';

import type {CrDialogElement} from '//resources/cr_elements/cr_dialog/cr_dialog.js';
import type {CrRadioGroupElement} from '//resources/cr_elements/cr_radio_group/cr_radio_group.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement, nothing} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {ToolbarEvent} from '../content/read_anything_types.js';
import {spinnerDebounceTimeout} from '../shared/common.js';
import {isBackwardArrow, isForwardArrow, isHorizontalArrow} from '../shared/keyboard_util.js';

import type {AudioBrowserProxy} from './audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from './audio_browser_proxy.js';
import {areVoicesEqual} from './voice_language_conversions.js';
import type {NotificationType} from './voice_language_conversions.js';
import type {VoiceDropdownGroup, VoiceDropdownItem} from './voice_menu_display.js';
import {computeDownloadingMessages, computeErrorMessages, computeVoiceDropdown, getVoiceDisplayName, isVoicePreviewSpinning} from './voice_menu_display.js';
import type {VoiceNotificationListener} from './voice_notification_manager.js';
import {VoiceNotificationManager} from './voice_notification_manager.js';
import {getCss} from './voice_selection_dialog.css.js';
import {getHtml} from './voice_selection_dialog.html.js';

export interface VoiceSelectionDialogElement {
  $: {
    voiceSelectionDialog: CrDialogElement,
    voiceRadioGroup: CrRadioGroupElement,
  };
}

export class VoiceSelectionDialogElement extends CrLitElement implements
    VoiceNotificationListener {
  static get is() {
    return 'voice-selection-dialog';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      selectedVoice: {type: Object},
      availableVoices: {type: Array},
      enabledLangs: {type: Array},
      previewVoicePlaying: {type: Object},
      candidateVoice_: {type: Object},
      previewVoiceInitiated_: {type: Object},
      currentNotifications_: {type: Object},
      localeToDisplayName: {type: Object},
    };
  }

  accessor selectedVoice: SpeechSynthesisVoice|null = null;
  accessor localeToDisplayName: {[lang: string]: string} = {};
  accessor enabledLangs: string[] = [];
  accessor availableVoices: SpeechSynthesisVoice[] = [];
  accessor previewVoicePlaying: SpeechSynthesisVoice|null = null;

  protected accessor candidateVoice_: SpeechSynthesisVoice|null = null;
  private accessor previewVoiceInitiated_: SpeechSynthesisVoice|null = null;
  private accessor currentNotifications_:
      {[language: string]: NotificationType} = {};

  protected errorMessages_: string[] = [];
  protected downloadingMessages_: string[] = [];
  protected voiceGroups_: VoiceDropdownGroup[] = [];

  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();
  private notificationManager_: VoiceNotificationManager =
      VoiceNotificationManager.getInstance();

  private previewTimer_: number|null = null;
  private previewRequestId_: number = 0;
  private previewPendingVoice_: SpeechSynthesisVoice|null = null;
  private hasSelectedVoice_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    this.candidateVoice_ = this.selectedVoice;
    this.notificationManager_.addListener(this);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.stopActivePreview_();
    this.notificationManager_.removeListener(this);
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('selectedVoice')) {
      this.candidateVoice_ = this.selectedVoice;
    }

    if (changedProperties.has('previewVoicePlaying') &&
        (this.previewVoicePlaying !== this.previewVoiceInitiated_)) {
      if (this.previewVoicePlaying) {
        this.clearPreviewTimeout_();
      }
      this.previewVoiceInitiated_ = this.previewVoicePlaying;
    }

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('currentNotifications_')) {
      this.errorMessages_ = this.computeErrorMessages_();
      this.downloadingMessages_ = this.computeDownloadingMessages_();
    }

    if (changedProperties.has('selectedVoice') ||
        changedPrivateProperties.has('candidateVoice_') ||
        changedProperties.has('availableVoices') ||
        changedProperties.has('enabledLangs') ||
        changedProperties.has('localeToDisplayName') ||
        changedProperties.has('previewVoicePlaying') ||
        changedPrivateProperties.has('previewVoiceInitiated_')) {
      this.voiceGroups_ = this.computeVoiceDropdown_();
    }
  }

  notify(type: NotificationType, language?: string) {
    if (!language) {
      return;
    }
    this.currentNotifications_ = {
      ...this.currentNotifications_,
      [language]: type,
    };
  }

  close() {
    this.$.voiceSelectionDialog.close();
  }

  protected onCancelButtonClick_() {
    this.$.voiceSelectionDialog.cancel();
  }

  protected onDialogCancel_() {
    this.candidateVoice_ = this.selectedVoice;
    this.stopActivePreview_();
  }

  protected onDialogClose_() {
    this.onDialogCancel_();
    this.currentNotifications_ = {};
    this.fire('close');
  }

  protected onKeydown_(e: KeyboardEvent) {
    e.stopPropagation();
    if (e.key !== 'Tab' || e.ctrlKey || e.altKey || e.metaKey) {
      return;
    }

    const cancelButton =
        this.$.voiceSelectionDialog.querySelector<HTMLElement>('#cancelButton');
    const saveButton =
        this.$.voiceSelectionDialog.querySelector<HTMLElement>('#saveButton');
    if (!cancelButton || !saveButton) {
      return;
    }

    const firstFocusable =
        this.$.voiceSelectionDialog.querySelector<HTMLElement>(
            '#preview-icon[tabindex="0"]') ??
        cancelButton;
    const activeElement = this.shadowRoot.activeElement;
    const isPreviewFocused = activeElement?.id === 'preview-icon';

    if (e.shiftKey) {
      if (isPreviewFocused || activeElement === firstFocusable ||
          activeElement === this.$.voiceSelectionDialog) {
        e.preventDefault();
        saveButton.focus();
      }
    } else if (isPreviewFocused && activeElement !== firstFocusable) {
      e.preventDefault();
      (this.$.voiceRadioGroup.querySelector<HTMLElement>(
           'cr-radio-button[checked]') ??
       this.$.voiceRadioGroup.querySelector<HTMLElement>('cr-radio-button'))
          ?.focus();
    } else if (activeElement === saveButton) {
      e.preventDefault();
      firstFocusable.focus();
    }
  }

  private computeVoiceDropdown_(): VoiceDropdownGroup[] {
    const {groups, hasSelectedVoice} = computeVoiceDropdown({
      availableVoices: this.availableVoices,
      enabledLangs: this.enabledLangs,
      selectedVoice: this.candidateVoice_,
      previewVoicePlaying: this.previewVoicePlaying,
      previewVoiceInitiated: this.previewVoiceInitiated_,
      localeToDisplayName: this.localeToDisplayName,
    });
    this.hasSelectedVoice_ = hasSelectedVoice;
    return groups;
  }

  private computeErrorMessages_(): string[] {
    return computeErrorMessages(
        this.currentNotifications_, this.audioBrowserProxy_);
  }

  private computeDownloadingMessages_(): string[] {
    return computeDownloadingMessages(
        this.currentNotifications_, this.audioBrowserProxy_);
  }

  protected previewButtonTabIndex_(
      voiceItem: VoiceDropdownItem, isFirstVoice: boolean): number {
    // Allows keyboard users to preview the active/candidate voice without
    // cycling through 50 unselected buttons. If no candidate is selected in
    // the visible list, fallback to the first visible voice's preview button.
    return voiceItem.selected || (!this.hasSelectedVoice_ && isFirstVoice) ? 0 :
                                                                             -1;
  }

  protected onVoiceRowKeydown_(e: KeyboardEvent) {
    // Let tab and vertical arrow key events pass through since those events
    // don't affect navigation within a voice row.
    if (e.ctrlKey || e.altKey || e.metaKey || e.shiftKey ||
        !(e.target instanceof HTMLElement) || !isHorizontalArrow(e.key)) {
      return;
    }

    // Only handle key events from the row's focusable controls (preview icon
    // button or radio button).
    const isPreview = e.target.id === 'preview-icon';
    const isRadio = e.target.tagName === 'CR-RADIO-BUTTON';
    if (!isPreview && !isRadio) {
      return;
    }

    // Stop cr-radio-group from using horizontal arrows to cycle rows.
    e.preventDefault();
    e.stopPropagation();
    const row = e.currentTarget as HTMLElement;
    if (isPreview && isForwardArrow(e.key)) {
      // Return focus to this row's radio button so screen readers announce the
      // voice option. If focus started on an unselected row's preview button
      // (e.g. via mouse), stage that voice so radio selection and roving
      // tabindex stay in sync.
      const voice = this.getVoiceItemForPreview_(e.target)?.voice;
      if (voice) {
        this.stageCandidateVoice_(voice);
      }
      row.querySelector<HTMLElement>('cr-radio-button')?.focus();
    } else if (isRadio && isBackwardArrow(e.key)) {
      // Unselected preview buttons use tabindex="-1" to keep Tab concise, so
      // focus #preview-icon explicitly to let keyboard and screen-reader users
      // reach this voice's preview button and hear its voice-specific label.
      row.querySelector<HTMLElement>('#preview-icon')?.focus();
    }
  }

  private getVoiceItemForPreview_(previewButton: HTMLElement): VoiceDropdownItem
      |undefined {
    const groupIndex = Number(previewButton.dataset['groupIndex']);
    const voiceIndex = Number(previewButton.dataset['voiceIndex']);
    return this.voiceGroups_[groupIndex]?.voices[voiceIndex];
  }

  private stageCandidateVoice_(voice: SpeechSynthesisVoice) {
    if (!areVoicesEqual(this.candidateVoice_, voice)) {
      this.candidateVoice_ = voice;
      this.stopActivePreview_();
      this.fire(ToolbarEvent.CANDIDATE_VOICE, {candidateVoice: voice});
    }
  }

  protected onVoiceRadioGroupSelectedChanged_(e: CustomEvent<{value: string}>) {
    const selectedVoiceName = e.detail.value;
    if (!selectedVoiceName) {
      return;
    }
    for (const group of this.voiceGroups_) {
      const match = group.voices.find(v => v.voice.name === selectedVoiceName);
      if (match) {
        this.stageCandidateVoice_(match.voice);
        return;
      }
    }
  }

  protected onVoicePreviewClick_(e: Event) {
    e.stopImmediatePropagation();

    const voiceItem =
        this.getVoiceItemForPreview_(e.currentTarget as HTMLElement);
    if (!voiceItem) {
      return;
    }

    const clickedVoice = voiceItem.voice;
    const isPlaying = voiceItem.previewActuallyPlaying;
    const isInitiated = voiceItem.previewInitiated;
    const isPending = this.previewTimer_ !== null &&
        areVoicesEqual(this.previewPendingVoice_, clickedVoice);

    if (isPlaying || isInitiated || isPending) {
      this.stopActivePreview_();
      return;
    }

    this.clearPreviewTimeout_();

    this.previewPendingVoice_ = clickedVoice;
    const requestId = ++this.previewRequestId_;
    this.previewTimer_ = window.setTimeout(() => {
      if (this.previewRequestId_ === requestId) {
        this.previewVoiceInitiated_ = clickedVoice;
        this.previewTimer_ = null;
        this.previewPendingVoice_ = null;
      }
    }, spinnerDebounceTimeout);

    this.fire(ToolbarEvent.PLAY_PREVIEW, {previewVoice: clickedVoice});
  }

  private clearPreviewTimeout_() {
    if (this.previewTimer_ !== null) {
      window.clearTimeout(this.previewTimer_);
      this.previewTimer_ = null;
      this.previewPendingVoice_ = null;
    }
  }

  private stopActivePreview_() {
    const hasActivePreview = this.previewTimer_ !== null ||
        this.previewVoiceInitiated_ !== null ||
        this.previewVoicePlaying !== null;
    this.clearPreviewTimeout_();
    this.previewRequestId_++;
    this.previewVoiceInitiated_ = null;
    if (hasActivePreview) {
      this.fire(ToolbarEvent.PLAY_PREVIEW, {previewVoice: null});
    }
  }

  protected onSaveClick_() {
    if (this.candidateVoice_) {
      this.fire(ToolbarEvent.VOICE, {selectedVoice: this.candidateVoice_});
    }
    this.close();
  }

  protected previewLabel_(previewPlaying: boolean): string {
    return loadTimeData.getString(
        previewPlaying ? 'stopLabel' : 'previewTooltip');
  }

  protected previewAriaLabel_(voiceItem: VoiceDropdownItem): string {
    return voiceItem.previewInitiated ?
        loadTimeData.getString('stopLabel') :
        loadTimeData.getStringF(
            'previewVoiceLabel', this.voiceDisplayName_(voiceItem));
  }

  protected hideSpinner_(voiceDropdown: VoiceDropdownItem): boolean {
    return !isVoicePreviewSpinning(voiceDropdown);
  }

  protected voiceDisplayName_(voiceItem: VoiceDropdownItem): string {
    return getVoiceDisplayName(voiceItem);
  }

  protected voiceLang_(voiceItem: VoiceDropdownItem): string|typeof nothing {
    return voiceItem.natureNaming ? voiceItem.voice.lang : nothing;
  }

  protected previewIcon_(previewInitiated: boolean): string {
    return previewInitiated ? 'read-anything-20:stop-circle' :
                              'read-anything-20:play-circle';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'voice-selection-dialog': VoiceSelectionDialogElement;
  }
}

customElements.define(
    VoiceSelectionDialogElement.is, VoiceSelectionDialogElement);
