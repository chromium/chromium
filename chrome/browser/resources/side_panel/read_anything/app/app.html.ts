// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {AppElement} from './app.js';

export function getHtml(this: AppElement) {
  return html`<!--_html_template_start_-->
<div id="appFlexParent"
    class="${this.getImmersiveClass_()} ${
        this.hasValidSelection_ ? 'has-selection' : ''}">
  <!-- Overlay to prevent cursor from interacting with background elements when
  the settings menu is open. -->
  <div id="settingsOverlay" class="settings-overlay"></div>
  <div id="lineFocus" class="${this.getLineFocusClass_()}"
      ?hidden="${!this.computeHasContent()}">
  </div>
  <div id="toolbar-container">
    <read-anything-toolbar .isReadAnythingPinned="${this.isReadAnythingPinned_}"
        .canTranslate="${this.canTranslate_}" .webUiOwner="${this.webUiOwner_}"
        .isSpeechActive="${this.isSpeechActive_}"
        .isAudioCurrentlyPlaying="${this.isAudioCurrentlyPlaying_}"
        .isReadAloudPlayable="${this.computeIsReadAloudPlayable()}"
        .selectedVoice="${this.selectedVoice_}" .theme="${this.theme_}"
        .lineSpacing="${this.lineSpacing_}"
        .letterSpacing="${this.letterSpacing_}" .font="${this.font_}"
        .fontSize="${this.fontSize_}" .speechRate="${this.speechRate_}"
        .highlightGranularity="${this.highlightGranularity_}"
        .linksEnabled="${this.linksEnabled_}"
        .imagesEnabled="${this.imagesEnabled_}"
        .enabledLangs="${this.enabledLangs_}"
        .availableVoices="${this.availableVoices_}"
        .previewVoicePlaying="${this.previewVoicePlaying_}"
        .localeToDisplayName="${this.localeToDisplayName_}"
        .pageLanguage="${this.pageLanguage_}"
        .isImmersiveMode="${this.isImmersiveMode()}"
        .lineFocusStyle="${this.lineFocusStyle_}"
        .lineFocusEnabled="${this.lineFocusEnabled_}"
        .lineFocusMovement="${this.lineFocusMovement_}"
        .isLineFocusShowing="${this.computeIsLineFocusShowing_()}"
        .hasContent="${this.computeHasContent()}"
        .isAiPlaybackActive="${this.isAiPlaybackActive_}"
        @select-voice="${this.onSelectVoice_}"
        @select-candidate-voice="${this.onSelectCandidateVoice_}"
        @voice-language-toggle="${this.onVoiceLanguageToggle_}"
        @voice-language-selected="${this.onVoiceLanguageSelected_}"
        @preview-voice="${this.onPreviewVoice_}"
        @voice-menu-close="${this.onVoiceMenuClose_}"
        @voice-menu-open="${this.onVoiceMenuOpen_}"
        @play-pause-click="${this.onPlayPauseClick_}"
        @font-size-change="${this.onFontSizeChange_}"
        @font-size-reset="${this.onFontSizeReset_}"
        @font-change="${this.onFontChange_}"
        @rate-change="${this.onSpeechRateChange_}"
        @next-granularity-click="${this.onNextGranularityClick_}"
        @previous-granularity-click="${this.onPreviousGranularityClick_}"
        @links-toggle="${this.onLinksToggle_}"
        @images-toggle="${this.onImagesToggle_}"
        @pin-toggle="${this.onPinToggle_}"
        @translation-requested="${this.onTranslationRequested_}"
        @send-feedback="${this.onSendFeedback_}"
        @letter-spacing-change="${this.onLetterSpacingChange_}"
        @theme-change="${this.onThemeChange_}"
        @presentation-change="${this.onPresentationChange_}"
        @line-spacing-change="${this.onLineSpacingChange_}"
        @highlight-change="${this.onHighlightChange_}"
        @language-menu-open="${this.onLanguageMenuOpen_}"
        @language-menu-close="${this.onLanguageMenuClose_}"
        @line-focus-style-change="${this.onLineFocusStyleChange_}"
        @line-focus-toggle-change="${this.onLineFocusToggleChange_}"
        @line-focus-movement-change="${this.onLineFocusMovementChange_}"
        @close-all-menus="${this.onCloseAllMenus_}"
        @settings-opened="${this.onSettingsOpened_}"
        @settings-closed="${this.onSettingsClosed_}"
        @ai-playback-toggle="${this.onAiPlaybackToggle_}" translate="no"
        class="notranslate" id="toolbar">
    </read-anything-toolbar>
  </div>
  <div id="containerParent"
      class="sp-card ${
          this.isHidingContentForTranslation_ ? 'awaiting-translation' : ''}"
      ?hidden="${!this.computeIsContentDrawn_()}"
      ?inert="${this.isHidingContentForTranslation_}">
    ${this.isAiPlaybackUiEnabled_ ? html`
      <ai-playback-header id="aiPlaybackHeader" class="notranslate"
          translate="no" .feedbackState="${this.aiFeedbackState_}"
          ?hidden="${!this.isAiPlaybackActive_ || !this.computeHasContent()}"
          @ai-thumbs-up-click="${this.onAiThumbsUpClick_}"
          @ai-thumbs-down-click="${this.onAiThumbsDownClick_}">
      </ai-playback-header>
    ` : ''}
    <div id="containerScroller" class="sp-scroller"
        @scroll="${this.onContainerScroll_}"
        @scrollend="${this.onContainerScrollend_}"
        @mousemove="${this.onScrollerMousemove_}"
        @mouseleave="${this.onScrollerMouseleave_}">
      <div id="container"
          class="user-select-disabled-when-speech-active-${
              this.isSpeechActive_}">
      </div>
    </div>
  </div>
  <div id="empty-state-container" class="sp-scroller notranslate" translate="no"
      @mousemove="${this.onScrollerMousemove_}"
      @mouseleave="${this.onScrollerMouseleave_}"
      ?hidden="${this.computeHasContent()}">
    <sp-empty-state image-path="${this.contentState_.imagePath}"
        dark-image-path="${this.contentState_.darkImagePath}"
        heading="${this.contentState_.heading}"
        body="${this.contentState_.subheading}">
    </sp-empty-state>
  </div>
</div>
<language-toast id="languageToast" show-errors
    .numAvailableVoices="${this.availableVoices_.length}">
</language-toast>
${this.showAiFeedbackDialog_ ? html`
  <ai-feedback-dialog class="notranslate" translate="no"
      @ai-feedback-submitted="${this.onAiFeedbackSubmitted_}"
      @close="${this.onAiFeedbackDialogClose_}">
  </ai-feedback-dialog>
` : ''}
<!--_html_template_end_-->`;
}
