// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {FocusModeToggleElement} from './focus_mode_toggle.js';

export function getHtml(this: FocusModeToggleElement) {
  return html`
<!--_html_template_start_-->
<div id="modeRail" class="mode-rail" role="tablist" aria-orientation="vertical"
    aria-label="${this.i18n('focusModeToggleAriaLabel')}"
    @keydown="${this.onRailKeydown_}">
  <button id="focusButton" class="mode-btn ${this.focusMode ? 'active' : ''}"
      type="button" role="tab" aria-selected="${this.focusMode}"
      tabindex="${this.focusMode ? 0 : -1}"
      aria-label="${this.i18n('focusModeLabel')}"
      @click="${this.onFocusClick_}">
    <cr-icon class="mode-icon" icon="ntp-focus-mode-toggle:focus"
        aria-hidden="true">
    </cr-icon>
    <span class="mode-tip" aria-hidden="true">
      ${this.i18n('focusModeLabel')}
    </span>
  </button>
  <button id="startButton" class="mode-btn ${!this.focusMode ? 'active' : ''}"
      type="button" role="tab" aria-selected="${!this.focusMode}"
      tabindex="${!this.focusMode ? 0 : -1}"
      aria-label="${this.i18n('startModeLabel')}"
      @click="${this.onStartClick_}">
    <cr-icon class="mode-icon" icon="ntp-focus-mode-toggle:start"
        aria-hidden="true">
    </cr-icon>
    <span class="mode-tip" aria-hidden="true">
      ${this.i18n('startModeLabel')}
    </span>
  </button>
</div>
<!--_html_template_end_-->`;
}
