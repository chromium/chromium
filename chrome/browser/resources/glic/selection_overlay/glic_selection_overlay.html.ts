// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {GlicSelectionOverlayElement} from './glic_selection_overlay.js';

export function getHtml(this: GlicSelectionOverlayElement) {
  return html`<!--_html_template_start_-->
<div id="selectionOverlay" @pointerenter="${this.onPointerenter}"
    @pointerleave="${this.onPointerleave}">
  <canvas id="backgroundImageCanvas"
      style="height: ${this.canvasHeight}px; width: ${this.canvasWidth}px;">
  </canvas>
  <!-- Wrapper div is needed to stack the selection elements on top of
       background image. -->
  <div id="selectionElements">
    <!-- Other elements that need to be bounded to the image go here -->
    <div id="extraScrim" ?hidden="${!this.darkenExtraScrim}"></div>
    <overlay-shimmer-canvas id="overlayShimmerCanvas"
        ?hidden="${this.disableShimmer || this.enableBorderGlow}">
    </overlay-shimmer-canvas>
    ${this.enableBorderGlow ? html`
      <overlay-border-glow id="overlayBorderGlow"
          .selectionOverlayRect="${this.selectionOverlayRect}">
      </overlay-border-glow>
    ` : ''}
    <post-selection-renderer id="postSelectionRenderer"
        .selectionOverlayRect="${this.selectionOverlayRect}"
        .regionSelectedGlowEnabled="${this.enableRegionSelectedGlow}"
        .activeRegionId="${this.activeRegionId}"
        .hideHandles="${this.hideHandles}"
        .hideCloseButton="${this.shouldHideCloseButton()}"
        @activate-region="${this.onActivateRegion}" background-gradient-hidden>
    </post-selection-renderer>
    <region-selection id="regionSelectionLayer"
        .screenshotDataUri="${this.screenshotDataUri}"
        .selectionOverlayRect="${this.selectionOverlayRect}"
        .borderGlowEnabled="${this.enableBorderGlow}"
        .lineSelectionForTouchEnabled="${this.lineSelectionForTouch}"
        ?skip-scrim-transition="${this.skipIntroAnimation}"
        @render-post-selection="${this.onRenderPostSelection}"
        region-stroke-color1="#FFFFFF" region-stroke-color2="#FFFFFF"
        region-stroke-color3="#FFFFFF" region-stroke-color4="#FFFFFF"
        region-stroke-color5="#FFFFFF">
    </region-selection>
  </div>
  <div id="initialFlashScrim"></div>
</div>
<div id="cursor"
    class="${this.getHiddenCursorClass(
        this.isPointerInside, this.currentGesture?.state)}">
  <div id="cursorImg"></div>
</div>

${this.enableSelectionOverlayPrompt || this.enableSelectionOverlayPromptBox ?
    html`
  <div id="floatingPromptContainer" ?hidden="${!this.showFloatingPrompt}"
      ?above-selection="${this.promptAboveSelection}"
      style="${this.floatingPromptStyle}">
    ${this.enableSelectionOverlayPromptBox ? html`
      <div class="searchbox-row">
        <div class="searchbox-pill" @click="${this.onSearchboxPillClick}"
            @pointerdown="${this.onPromptPointerdown}">
          <div id="endpointIcon" class="endpoint-icon" aria-hidden="true">
            <div
                class="endpoint-icon-image
                ${this.getActiveEndpointIconClass()}">
            </div>
          </div>
          <input id="promptInput" class="prompt-input" type="text"
              placeholder="${this.getPromptInputPlaceholder()}"
              aria-label="${this.getActiveEndpointPlaceholder()}"
              aria-description="${this.getEndpointSwitchTitle() || nothing}"
              aria-keyshortcuts="${
                  this.hasMultipleEndpoints() ? 'Tab Shift+Tab' : nothing}"
              ?readonly="${this.isVoiceInputActive()}"
              @input="${this.onPromptInput}" @keydown="${this.onInputKeydown}"
              autocomplete="off">
          ${this.voiceInputAvailable ? html`
            <cr-icon-button id="voiceInputButton" class="voice-input-button"
                ?hidden="${this.isVoiceInputActive()}"
                title="$i18n{startVoiceInput}"
                aria-label="$i18n{startVoiceInput}"
                @click="${this.onVoiceInputClick}">
            </cr-icon-button>
            <cr-icon-button id="stopVoiceInputButton"
                class="stop-voice-input-button"
                ?hidden="${!this.isVoiceInputActive()}"
                ?disabled="${this.isVoiceInputFinalizing()}"
                title="$i18n{stopVoiceInput}" aria-label="$i18n{stopVoiceInput}"
                @click="${this.onStopVoiceInputClick}">
            </cr-icon-button>
          ` : ''}
          <cr-icon-button id="submitPromptButton" class="submit-prompt-button"
              ?hidden="${!this.hasPromptText && !this.isVoiceInputActive()}"
              ?disabled="${
                  !this.pageContextReceived || this.isVoiceInputFinalizing()}"
              title="${this.getSubmitPromptTitle()}"
              aria-label="$i18n{submitPrompt}"
              @click="${this.onSubmitPromptClick}">
          </cr-icon-button>
          <div id="endpointLiveRegion" class="visually-hidden"
              aria-live="polite" aria-atomic="true">
            ${this.endpointLiveAnnouncement}
          </div>
        </div>
        ${this.getInactiveEndpoints().map(({endpoint, index}) => html`
          <cr-button class="endpoint-switcher-button"
              data-endpoint-index="${index}" title="${endpoint.name}"
              aria-label="${endpoint.name}"
              @pointerdown="${this.onPromptPointerdown}"
              @mousedown="${this.onEndpointSwitcherMousedown}"
              @click="${this.onEndpointSwitcherClick}"
              @keydown="${this.onEndpointSwitcherKeydown}">
            <div
                class="endpoint-icon-image
                ${this.getEndpointIconClass(endpoint.id)}">
            </div>
          </cr-button>
        `)}
        ${this.enableSelectionOverlayDogfoodFeedback ? html`
          <cr-button id="dogfoodFeedbackButton" class="dogfood-feedback-button"
              title="$i18n{sendFeedback}" aria-label="$i18n{sendFeedback}"
              @click="${this.onDogfoodFeedbackClick}"
              @pointerdown="${this.onPromptPointerdown}">
            <div class="dogfood-feedback-icon"></div>
          </cr-button>
        ` : ''}
      </div>
    ` : ''}

    <div class="action-chips-row"
        ?no-prompt-box="${!this.enableSelectionOverlayPromptBox}"
        ?card-open="${!!this.shownInlineAction}"
        ?dim="${!!(this.shownInlineAction || this.pendingInlineAction)}"
        ?inert="${!!this.shownInlineAction}"
        @pointerdown="${this.onPromptPointerdown}">
      ${this.suggestedActions.map((item, index) => html`
        <cr-button class="action-chip" data-index="${index}"
            ?opened="${
                item === (this.shownInlineAction ?? this.pendingInlineAction)}"
            @click="${this.onSuggestedActionClick}"
            @keydown="${this.onActionChipKeydown}">
          ${this.getActionIconClass(item.icon) ? html`
            <div slot="prefix-icon"
                class="chip-icon ${this.getActionIconClass(item.icon)}">
            </div>
          ` : ''}
          <span class="chip-label">${item.title}</span>
        </cr-button>
      `)}
      ${!this.enableSelectionOverlayPromptBox &&
              this.suggestedActions.length > 0 ?
          html`
        <cr-button id="settingsButton" class="settings-button"
            title="$i18n{settings}" aria-label="$i18n{settings}"
            @click="${this.onSettingsClick}">
          <div class="settings-icon"></div>
        </cr-button>
        ${this.sidePanelOpen ? html`
          <cr-button id="closeRegionButton" class="close-region-button"
              title="$i18n{close}" aria-label="$i18n{close}"
              @click="${this.onCloseRegionClick}">
            <div class="close-region-icon"></div>
          </cr-button>
        ` : ''}
        ${this.enableSelectionOverlayDogfoodFeedback ? html`
          <cr-button id="dogfoodFeedbackButton" class="dogfood-feedback-button"
              title="$i18n{sendFeedback}" aria-label="$i18n{sendFeedback}"
              @click="${this.onDogfoodFeedbackClick}">
            <div class="dogfood-feedback-icon"></div>
          </cr-button>
        ` : ''}
      ` : ''}
    </div>

    <glic-inline-fulfillment-host id="inlineFulfillmentHost"
        @close-click="${this.onInlineFulfillmentCloseClick}"
        @pointerdown="${this.onPromptPointerdown}">
    </glic-inline-fulfillment-host>
  </div>
` : ''}
<!--_html_template_end_-->`;
}
