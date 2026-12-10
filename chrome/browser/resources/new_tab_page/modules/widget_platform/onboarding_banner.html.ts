// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {OnboardingBannerElement} from './onboarding_banner.js';

export function getHtml(this: OnboardingBannerElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
${this.shown_ ? html`
  <div id="container">
    <div id="text">
      <div id="eyebrow">${this.i18n('widgetPlatformOnboardingEyebrow')}</div>
      <h2 id="title">${this.i18n('widgetPlatformOnboardingTitle')}</h2>
      <div id="description">
        ${this.i18n('widgetPlatformOnboardingDescription')}
      </div>
      <div id="buttons">
        <cr-button id="primaryButton" class="action-button"
            @click="${this.onPrimaryButtonClick_}">
          ${this.getPrimaryButtonText_()}
        </cr-button>
        <cr-button id="secondaryButton"
            @click="${this.onSecondaryButtonClick_}">
          ${this.getSecondaryButtonText_()}
        </cr-button>
      </div>
    </div>
    <div id="presets">
      ${this.getOrderedPresets_().map(item => html`
        <button class="preset" data-preset-id="${item.id}"
            aria-disabled="${this.isActivePreset_(item)}"
            @click="${this.onPresetClick_}">
          <img class="thumbnail" src="${item.onboardingThumbnailUrl}" alt="">
          <span class="label">
            <span class="name">${item.label}</span>
            <span class="description">
              ${this.getPresetDescription_(item)}
            </span>
          </span>
        </button>
      `)}
    </div>
    <cr-icon-button id="closeButton" class="icon-clear no-overlap"
        aria-label="${this.i18n('close')}" title="${this.i18n('close')}"
        @click="${this.onCloseButtonClick_}">
    </cr-icon-button>
  </div>
` : ''}
<cr-toast id="undoToast" duration="10000">
  <div id="undoToastMessage">${this.undoToastMessage_}</div>
  <cr-button id="undoButton"
      @click="${this.onUndoButtonClick_}">
    ${this.i18n('undo')}
  </cr-button>
</cr-toast>
<!--_html_template_end_-->`;
  // clang-format on
}
