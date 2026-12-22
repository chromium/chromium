// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {OmniboxPopupContextualEntrypointElement} from './omnibox_popup_contextual_entrypoint.js';

export function getHtml(this: OmniboxPopupContextualEntrypointElement) {
  return html`<!--_html_template_start_-->
${this.showContextEntrypoint_ ? html`
  <div class="context-menu-container">
    ${this.showWebUIContextMenu_() ? html`
      <cr-composebox-contextual-entrypoint-and-menu id="context"
          class="upload-button"
          exportparts="entrypoint-button, context-menu-entrypoint-icon"
          disable-auto-reposition .keepOpenOnResize="${true}"
          .nonModal="${this.inUnboundedHost_}"
          .useScreenBounds="${this.inUnboundedHost_}"
          .inputState="${this.inputState}"
          .applyContextButtonBackground="${this.applyContextButtonBackground_}"
          .isOblongShape="${this.isOblongShape_}"
          .searchboxLayoutMode="${this.searchboxLayoutMode_}"
          .tabSuggestions="${this.tabSuggestions_}"
          .tabSuggestionsState="${this.tabSuggestionsState_}"
          .recentTabId="${this.recentTabId_}" @context-menu-entrypoint-click="${
              this.onWebUIContextMenuEntrypointClick_}"
          @request-tab-suggestions-load="${
              this.onWebUIMenuRequestTabSuggestionsLoad_}"
          @context-menu-opened="${this.onWebUIContextMenuOpened_}"
          @context-menu-closed="${this.onWebUIContextMenuClosed_}"
          @add-tab-context="${this.onWebUIMenuAddTabContext_}"
          @get-tab-preview="${this.onWebUIMenuGetTabPreview_}"
          @wait-for-tab-load="${this.onWebUIMenuWaitForTabLoad_}"
          @open-image-upload="${this.onWebUIMenuOpenImageUpload_}"
          @open-file-upload="${this.onWebUIMenuOpenFileUpload_}"
          @open-drive-upload="${this.onWebUIMenuOpenDriveUpload_}"
          @tool-click="${this.onWebUIMenuToolClick_}"
          @model-click="${this.onWebUIMenuModelClick_}">
      </cr-composebox-contextual-entrypoint-and-menu>
    ` : nothing}
    ${this.showNativeContextMenuEntrypoint_() ? html`
      <omnibox-popup-contextual-entrypoint-button id="context"
          class="upload-button"
          exportparts="entrypoint-button, context-menu-entrypoint-icon"
          .inputState="${this.inputState}"
          .applyContextButtonBackground="${this.applyContextButtonBackground_}"
          .isOblongShape="${this.isOblongShape_}">
      </omnibox-popup-contextual-entrypoint-button>
    ` : nothing}
    ${this.isCurrentTabChipShown_ ? html`
      <composebox-current-tab-chip id="currentTabChip"
          class="upload-button contextual-chip"
          .currentTab="${this.currentTabForChip_!}"
          @add-tab-context="${this.onAddTabContext_}">
      </composebox-current-tab-chip>
    ` : nothing}
    ${this.isLensChipShown_ ? html`
      <cr-composebox-lens-search id="lensSearchChip"
          class="upload-button contextual-chip"
          @lens-search-click="${this.onLensSearchClick_}">
      </cr-composebox-lens-search>
    ` : nothing}
    ${this.isLensIconShown_ ? html`
      <cr-composebox-lens-search id="lensSearchIcon" is-icon
          class="upload-button" @lens-search-click="${this.onLensSearchClick_}">
      </cr-composebox-lens-search>
    ` : nothing}
  </div>
` : nothing}
<!--_html_template_end_-->`;
}
