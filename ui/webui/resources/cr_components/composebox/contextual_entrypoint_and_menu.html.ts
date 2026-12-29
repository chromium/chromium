// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import {hasAllowedInputs} from './common.js';
import type {ContextualEntrypointAndMenuElement} from './contextual_entrypoint_and_menu.js';

export function getHtml(this: ContextualEntrypointAndMenuElement) {
  return html`<!--_html_template_start_-->
${hasAllowedInputs(this.inputState) ? html`
  <cr-composebox-contextual-entrypoint-button id="entrypointButton"
      exportparts="context-menu-entrypoint-icon, entrypoint-button"
      .inputState="${this.inputState}" .sharedTabs="${this.sharedTabs}"
      .applyContextButtonBackground="${this.applyContextButtonBackground}"
      .isOblongShape="${this.isOblongShape}" .menuOpen="${this.menuOpen_}"
      .restoredTabs="${this.aimThreadRestoredTabs}"
      .smartTabSharingActive="${this.smartTabSharingActive}"
      @context-menu-entrypoint-click="${this.onContextMenuEntrypointClick_}"
      @context-menu-entrypoint-hover="${this.onContextMenuEntrypointHover_}"
      @smart-tab-sharing-icon-changed="${this.onSmartTabSharingIconChanged_}"
      ?show-context-menu-description="${this.showContextMenuDescription}"
      ?has-virtual-focus="${this.hasVirtualFocus}"
      .glifAnimationState="${this.glifAnimationState}"
      .energyEffectAnimationEnabled="${this.energyEffectAnimationEnabled}"
      .disableFallbackGlifAnimation="${this.disableFallbackGlifAnimation}">
  </cr-composebox-contextual-entrypoint-button>
` : ''}
<cr-composebox-contextual-action-menu id="menu" .fileNum="${this.fileNum}"
    .nonTabFileNum="${this.nonTabFileNum}" .isSidePanel="${this.isSidePanel}"
    .selectedTabIds="${this.selectedTabIds}"
    .aimThreadRestoredTabs="${this.aimThreadRestoredTabs}"
    .tabSuggestions="${this.tabSuggestions}" .recentTabId="${this.recentTabId}"
    .inputState="${this.inputState}"
    .smartTabSharingActive="${this.smartTabSharingActive}"
    .smartTabSharingVisible="${this.smartTabSharingVisible}"
    .contextManagementInComposeboxEnabled="${
        this.contextManagementInComposeboxEnabled}"
    .contextMenuTooltipsEnabled="${this.composeboxContextMenuTooltipsEnabled}"
    .disableAutoReposition="${this.disableAutoReposition}"
    .shareTabsFlyoutOpen="${this.shareTabsFlyoutOpen}"
    .unboundedMenuEnabled="${this.unboundedMenuEnabled}"
    .keepOpenOnResize="${this.keepOpenOnResize}" .nonModal="${this.nonModal}"
    .useScreenBounds="${this.useScreenBounds}"
    .screenOrigin="${this.screenOrigin}" @close="${this.onMenuClose_}">
</cr-composebox-contextual-action-menu>
<!--_html_template_end_-->`;
}
