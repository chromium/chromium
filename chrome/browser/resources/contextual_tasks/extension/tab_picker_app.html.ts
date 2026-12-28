// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing, repeat} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {TabPickerAppElement} from './tab_picker_app.js';

export function getHtml(this: TabPickerAppElement) {
  return html`<!--_html_template_start_-->
${this.shouldShowSingleTabItem_() ? html`
  ${this.showContextMenuHeaders_ && this.tabsHeaderEnabled_ ? html`
    <h4 id="tabHeader" aria-hidden="true">
      ${this.i18n('tabsHeader')}
    </h4>
  ` : ''}
  <button id="singleTabItem" class="dropdown-item"
      ?disabled="${this.isTabDisabled_(this.singleTab_!)}"
      role="menuitemcheckbox"
      aria-checked="${this.isTabSelected_(this.singleTab_!)}"
      title="${this.singleTab_!.title}" data-index="${this.singleTabIndex_}"
      aria-label="${this.singleTab_!.title}"
      @pointerenter="${this.onSingleTabRowPointerenter_}"
      @pointermove="${this.onSingleTabRowPointermove_}"
      @pointerdown="${this.onSingleTabRowPointerdown_}"
      @pointerleave="${this.onSingleTabRowPointerleave_}"
      @focus="${this.onSingleTabRowFocus_}"
      @keydown="${this.onSingleTabRowKeydown_}" @click="${this.onTabClick_}">
    <cr-composebox-tab-favicon .url="${this.singleTab_!.url}"
        .tabId="${this.singleTab_!.tabId}"
        .isSubmitted="${this.isTabSubmitted_(this.singleTab_!)}"
        @wait-for-tab-load="${this.onWaitForTabLoad_}">
    </cr-composebox-tab-favicon>
    <span class="tab-title">${this.singleTab_!.title}</span>
    ${this.isTabSelected_(this.singleTab_!) ? html`
      <cr-icon class="share-tabs-check" icon="cr:check"></cr-icon>
    ` : ''}
  </button>
` : ''}
<div class="share-tabs-row">
  <button id="shareTabsTrigger" class="dropdown-item"
      role="${this.isStsActiveRow_() ? 'menuitemcheckbox' : 'menuitem'}"
      aria-checked="${this.isStsActiveRow_() ? 'true' : nothing}"
      aria-haspopup="${this.isStsActiveRow_() ? nothing : 'menu'}"
      aria-expanded="${this.isStsActiveRow_() ? nothing : this.tabMenuOpen}"
      @pointerenter="${this.onShareTabsRowPointerenter_}"
      @pointermove="${this.onShareTabsRowPointermove_}"
      @pointerdown="${this.onShareTabsRowPointerdown_}"
      @pointerleave="${this.onShareTabsRowPointerleave_}"
      @focus="${this.onShareTabsRowFocus_}"
      @click="${this.onShareTabsRowClick_}"
      @keydown="${this.onShareTabsRowKeydown_}">
    <cr-icon
        icon="${this.isStsActiveRow_() ? 'composebox:screensaverAuto' :
                                         'composebox:tab'}">
    </cr-icon>
    <span class="tab-title">
      ${this.isStsActiveRow_() ? this.getShareOpenTabsText_() :
                               this.sharingTabsText_}
    </span>
    ${this.isStsActiveRow_() ? html`
      <cr-icon id="smartTabSharingActiveCheck" class="share-tabs-check"
          icon="cr:check">
      </cr-icon>
    ` : html`
      <composebox-favicon-group .tabs="${this.selectedTabs}"
          .submittedTabIds="${this.submittedTabIds}"
          @wait-for-tab-load="${this.onWaitForTabLoad_}">
      </composebox-favicon-group>
      <cr-icon class="share-tabs-arrow" icon="cr:chevron-right"></cr-icon>
    `}
  </button>
  ${this.dogfoodFeedbackEnabled ? html`
    <cr-icon-button id="dogfoodFeedbackButton"
        title="$i18n{dogfoodFeedbackTooltip}"
        aria-label="$i18n{dogfoodFeedbackTooltip}"
        @pointerenter="${this.onDogfoodFeedbackPointerenter_}"
        @pointermove="${this.onDogfoodFeedbackPointermove_}"
        @pointerdown="${this.onDogfoodFeedbackPointerdown_}"
        @pointerleave="${this.onDogfoodFeedbackPointerleave_}"
        @focus="${this.onDogfoodFeedbackFocus_}"
        @click="${this.onDogfoodFeedbackClick_}">
    </cr-icon-button>
  ` : ''}
</div>

<cr-action-menu id="tabMenu" role-description="menu" non-modal
    @close="${this.onMenuClose_}"
    @unbounded-shown="${this.onMenuUnboundedShown_}"
    @unbounded-show-error="${this.onMenuUnboundedShowError_}"
    @pointerenter="${this.onMenuPointerenter_}"
    @pointermove="${this.onMenuPointermove_}"
    @pointerleave="${this.onMenuPointerleave_}"
    @keydown="${this.onMenuKeydown_}"
    @wait-for-tab-load="${this.onFlyoutWaitForTabLoad_}">
  ${this.smartTabSharingVisible ? html`
    <h4 id="automaticallyAddTabsHeader" aria-hidden="true">
      ${this.getAutomaticallyAddTabsHeader_()}
    </h4>
    <button id="smartTabSharingItemFlyout" class="dropdown-item"
        role="menuitemcheckbox" aria-checked="${this.smartTabSharingActive}"
        @click="${this.onSmartTabSharingItemClick_}">
      <cr-icon icon="composebox:screensaverAuto"></cr-icon>
      <span class="tab-title">
        ${this.getShareOpenTabsText_()}
      </span>
      ${this.smartTabSharingActive ? html`
        <cr-icon class="share-tabs-check" icon="cr:check"></cr-icon>
      ` : ''}
    </button>
    ${this.tabSuggestions.length > 0 ? html`
      <hr aria-hidden="true">
      <h4 id="manuallyAddTabsHeader" aria-hidden="true">
        ${this.getManuallyAddTabsHeader_()}
      </h4>
    ` : ''}
  ` : ''}
  ${repeat(this.tabSuggestions, item => item.tabId, (item, index) => html`
    <div class="suggestion-container" role="presentation">
      <button class="dropdown-item" ?disabled="${this.isTabDisabled_(item)}"
          role="menuitem" title="${item.title}" data-index="${index}"
          aria-label="${item.title}" @click="${this.onTabClick_}">
        <cr-composebox-tab-favicon .url="${item.url}" .tabId="${item.tabId}"
            .isSubmitted="${this.isTabSubmitted_(item)}">
        </cr-composebox-tab-favicon>
        <span class="tab-title">${item.title}</span>
        ${this.isTabSelected_(item) ? html`
          <cr-icon class="share-tabs-check" icon="cr:check"></cr-icon>
        ` : ''}
      </button>
    </div>
  `)}
</cr-action-menu>
<!--_html_template_end_-->`;
}
