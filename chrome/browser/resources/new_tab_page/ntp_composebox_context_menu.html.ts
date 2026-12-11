// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {NtpComposeboxElement} from './ntp_composebox.js';

export function getHtml(this: NtpComposeboxElement) {
  return html`
<div class="context-menu-container" id="contextMenuContainer"
    part="context-menu-and-tools" @click="${this.onContextMenuContainerClick}">
  ${this.contextMenuEnabled ? html`
    <cr-composebox-contextual-entrypoint-and-menu id="contextEntrypoint"
        part="composebox-entrypoint"
        exportparts="context-menu-entrypoint-icon, entrypoint-button"
        class="upload-button no-overlap" disable-auto-reposition
        @add-tab-context="${this.onAddTabContext}"
        @delete-tab-context="${this.onDeleteTabContext}"
        @tool-click="${this.onToolClick}" @model-click="${this.onModelClick}"
        @get-tab-preview="${this.onGetTabPreview}"
        @context-menu-closed="${this.onContextMenuClosed}"
        @context-menu-opened="${this.onContextMenuOpened}"
        @open-image-upload="${this.onOpenImageUpload}"
        @open-file-upload="${this.onOpenFileUpload}"
        @open-drive-upload="${this.onOpenDriveUpload}"
        @smart-tab-sharing-active-changed="${
            this.onSmartTabSharingActiveChanged}"
        @share-tabs-flyout-open-changed="${this.onShareTabsFlyoutOpenChanged}"
        @request-tab-suggestions-load="${this.onRequestTabSuggestionsLoad}"
        .shareTabsFlyoutOpen="${this.shareTabsFlyoutOpen}"
        .inputState="${this.inputState}" .recentTabId="${this.recentTabId}"
        .smartTabSharingActive="${this.smartTabSharingActive}"
        .contextManagementInComposeboxEnabled="${
            this.contextManagementInComposeboxEnabled}"
        .composeboxContextMenuTooltipsEnabled="${
            this.composeboxContextMenuTooltipsEnabled}"
        .smartTabSharingVisible="${this.smartTabSharingVisible}"
        .searchboxLayoutMode="${this.searchboxLayoutMode}"
        .tabSuggestions="${this.tabSuggestions}"
        .hasImageFiles="${this.hasImageFiles()}"
        .selectedTabIds="${this.addedTabsIds}"
        .aimThreadRestoredTabs="${this.aimThreadRestoredTabs}"
        .fileNum="${this.attachedContext.size}"
        .sharedTabs="${this.getSharedTabs()}"
        .tabSuggestionsState="${this.tabSuggestionsState}"
        .glifAnimationState="${this.glifAnimationState}"
        .energyEffectAnimationEnabled="${this.energyEffectAnimationEnabled}"
        .disableFallbackGlifAnimation="${true}"
        ?show-context-menu-description="${this.showContextMenuDescription}">
    </cr-composebox-contextual-entrypoint-and-menu>
  ` : ''}
  ${this.inToolMode ? html`
    <cr-composebox-tool-chip exportparts="tool-chip-label"
        .inputState="${this.inputState}"
        .isCanvasQuerySubmitted="${this.isCanvasQuerySubmitted}"
        @tool-click="${this.onToolClick}">
    </cr-composebox-tool-chip>
  ` : ''}
</div>`;
}
