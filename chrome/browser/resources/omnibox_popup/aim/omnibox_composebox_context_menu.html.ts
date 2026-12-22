// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {OmniboxComposeboxElement} from './omnibox_composebox.js';

export function getHtml(this: OmniboxComposeboxElement) {
  return html`
<div class="context-menu-container" id="contextMenuContainer"
    part="context-menu-and-tools"
    @mousedown="${this.onContextMenuContainerMousedown}"
    @click="${this.onContextMenuContainerClick}">
  ${this.showWebUIContextMenu_() ? html`
    <cr-composebox-contextual-entrypoint-and-menu id="contextEntrypoint"
        part="composebox-entrypoint"
        exportparts="context-menu-entrypoint-icon, entrypoint-button"
        class="upload-button no-overlap" disable-auto-reposition
        .keepOpenOnResize="${true}" .inputState="${this.inputState}"
        .applyContextButtonBackground="${this.applyContextButtonBackground}"
        .isOblongShape="${this.isOblongShape}"
        .searchboxLayoutMode="${this.searchboxLayoutMode}"
        .tabSuggestions="${this.tabSuggestions}"
        .tabSuggestionsState="${this.tabSuggestionsState}"
        .recentTabId="${this.recentTabId}"
        .selectedTabIds="${this.addedTabsIds}"
        .aimThreadRestoredTabs="${this.aimThreadRestoredTabs}"
        .sharedTabs="${this.getSharedTabs()}"
        .fileNum="${this.attachedContext.size}"
        .nonTabFileNum="${this.getNonTabFileNum()}"
        .hasImageFiles="${this.hasImageFiles()}"
        .contextManagementInComposeboxEnabled="${
            this.contextManagementInComposeboxEnabled}"
        .composeboxContextMenuTooltipsEnabled="${
            this.composeboxContextMenuTooltipsEnabled}"
        .smartTabSharingVisible="${this.smartTabSharingVisible}"
        .smartTabSharingActive="${this.smartTabSharingActive}"
        .shareTabsFlyoutOpen="${this.shareTabsFlyoutOpen}"
        .disableFallbackGlifAnimation="${true}"
        ?show-context-menu-description="${this.showContextMenuDescription}"
        @context-menu-entrypoint-click="${
            this.onWebUIContextMenuEntrypointClick_}"
        @request-tab-suggestions-load="${this.onRequestTabSuggestionsLoad}"
        @context-menu-opened="${this.onWebUIContextMenuOpened_}"
        @context-menu-closed="${this.onWebUIContextMenuClosed_}"
        @add-tab-context="${this.onAddTabContext}"
        @delete-tab-context="${this.onDeleteTabContext}"
        @get-tab-preview="${this.onGetTabPreview}"
        @wait-for-tab-load="${this.onWaitForTabLoad}"
        @open-image-upload="${this.onWebUIMenuOpenImageUpload_}"
        @open-file-upload="${this.onWebUIMenuOpenFileUpload_}"
        @open-drive-upload="${this.onWebUIMenuOpenDriveUpload_}"
        @tool-click="${this.onToolClick}" @model-click="${this.onModelClick}"
        @smart-tab-sharing-active-changed="${
            this.onSmartTabSharingActiveChanged}"
        @share-tabs-flyout-open-changed="${this.onShareTabsFlyoutOpenChanged}">
    </cr-composebox-contextual-entrypoint-and-menu>
  ` : ''}
  ${this.showNativeContextMenuEntrypoint_() ? html`
    <cr-composebox-contextual-entrypoint-button id="contextEntrypoint"
        part="composebox-entrypoint"
        exportparts="context-menu-entrypoint-icon, entrypoint-button"
        class="upload-button no-overlap" .inputState="${this.inputState}"
        .applyContextButtonBackground="${this.applyContextButtonBackground}"
        .isOblongShape="${this.isOblongShape}"
        .sharedTabs="${this.getSharedTabs()}"
        .restoredTabs="${this.aimThreadRestoredTabs}"
        ?show-context-menu-description="${this.showContextMenuDescription}"
        .smartTabSharingActive="${this.smartTabSharingActive}">
    </cr-composebox-contextual-entrypoint-button>
  ` : ''}
  ${this.isLensSearchChipShown_ ? html`
    <cr-composebox-lens-search id="lensSearchChip"
        class="upload-button contextual-chip"
        @lens-search-click="${this.onLensSearchClick_}">
    </cr-composebox-lens-search>
  ` : ''}
  ${this.searchboxLayoutMode !== 'Compact' && this.inToolMode ? html`
    <cr-composebox-tool-chip exportparts="tool-chip-label"
        .inputState="${this.inputState}" @tool-click="${this.onToolClick}">
    </cr-composebox-tool-chip>
  ` : ''}
</div>`;
}
