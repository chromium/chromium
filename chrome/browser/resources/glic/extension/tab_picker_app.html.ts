// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing, repeat} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {GlicTabPickerAppElement, WindowTabGroup} from './tab_picker_app.js';

function renderTabRow(
    app: GlicTabPickerAppElement, group: WindowTabGroup,
    tab: chrome.glicPrivate.PinCandidateTab) {
  const isPinned = app.isTabPinned(tab);
  const isDisabled = app.isTabRowDisabled(isPinned);
  const faviconUrl = tab.faviconDataUrl || null;
  const title = tab.title;
  const host = tab.domain;
  return html`
    <button class="dropdown-item tab-row" type="button" role="menuitemcheckbox"
        data-tab-id="${tab.tabId}" data-window-id="${group.windowId}"
        aria-checked="${isPinned ? 'true' : 'false'}"
        aria-disabled="${isDisabled ? 'true' : 'false'}"
        aria-describedby="${isDisabled ? 'maxTabsLimitHint' : nothing}"
        title="${title}"
        @click="${(e: Event) => app.onTabRowClick(e, tab)}">
      <span class="tab-favicon" aria-hidden="true">
        ${
      faviconUrl ? html`
          <img class="favicon-img" src="${faviconUrl}" alt="">
        ` :
                   html`
          <svg viewBox="0 0 16 16" width="16" height="16" fill="none">
            <circle cx="8" cy="8" r="6" stroke="currentColor"
                stroke-width="1.3">
            </circle>
            <path
                d="M2.5 8H13.5M8 2C9.6 3.7 10.5 5.8 10.5 8C10.5 10.2 9.6 12.3 8 14C6.4 12.3 5.5 10.2 5.5 8C5.5 5.8 6.4 3.7 8 2Z"
                stroke="currentColor" stroke-width="1.1">
            </path>
          </svg>
        `}
      </span>
      <span class="tab-text">
        <span class="tab-title" dir="auto">${title}</span>
        <span class="tab-host" dir="ltr">${host}</span>
      </span>
      <span class="tab-check ${isPinned ? 'checked' : ''}" aria-hidden="true">
        ${
      isPinned ? html`
          <svg viewBox="0 0 24 24" width="16" height="16" fill="currentColor">
            <path
                d="m9.727 14.773 7.472-7.472a.88.88 0 0 1 .637-.278c.242 0 .457.094.64.278a.87.87 0 0 1 .274.636.87.87 0 0 1-.273.637L10.375 16.7a.874.874 0 0 1-.637.278.874.874 0 0 1-.636-.278l-3.579-3.574a.87.87 0 0 1-.273-.637.87.87 0 0 1 .273-.636.883.883 0 0 1 .641-.278.88.88 0 0 1 .637.278Z">
            </path>
          </svg>
        ` :
                 ''}
      </span>
    </button>
  `;
}

function renderWindowGroup(
    app: GlicTabPickerAppElement, group: WindowTabGroup) {
  return html`
    <div class="window-group" data-window-id="${group.windowId}"
        role="group" aria-label="${group.label}">
      ${
      app.showWindowHeaders() ? html`
        <div class="window-group-header" aria-hidden="true">
          <span>${group.label}</span>
        </div>
      ` :
                                ''}
      ${
      repeat(
          group.tabs, (tab) => tab.tabId,
          (tab) => renderTabRow(app, group, tab))}
    </div>
  `;
}

export function getHtml(this: GlicTabPickerAppElement) {
  return html`<!--_html_template_start_-->
<button id="shareTabsTrigger" class="trigger-row" type="button"
    aria-haspopup="dialog" aria-expanded="${this.tabMenuOpen_}"
    @pointerdown="${this.onPointerInteract_}" @click="${this.onTriggerClick_}"
    @keydown="${this.onTriggerKeydown_}">
  <span class="trigger-icon" aria-hidden="true">
    <svg viewBox="0 0 24 24" width="20" height="20" fill="none">
      <rect x="3" y="7" width="14" height="13" rx="2.5" stroke="currentColor"
          stroke-width="1.6">
      </rect>
      <path d="M3 10.5H17" stroke="currentColor" stroke-width="1.5"></path>
      <path d="M7.5 4H18.5C19.8807 4 21 5.11929 21 6.5V16.5"
          stroke="currentColor" stroke-width="1.6" stroke-linecap="round">
      </path>
    </svg>
  </span>
  <span class="trigger-label-group">
    <span class="trigger-label">$i18n{tabPickerShareTabsLabel}</span>
    ${this.pinnedTabs.length > 0 ? html`
      <span id="pinnedCountPill" class="count-pill" aria-hidden="true">
        ${this.pinnedTabs.length}
      </span>
      <span id="pinnedCountSrLabel" class="sr-only">
        ${this.getPinnedCountAriaLabel_()}
      </span>
    ` : ''}
  </span>
  <span class="trigger-chevron" aria-hidden="true">
    <svg viewBox="0 0 24 24" width="20" height="20" fill="currentColor">
      <path
          d="m13.05 12-4.1-4.102a.87.87 0 0 1-.274-.636.87.87 0 0 1 .273-.637.879.879 0 0 1 1.277 0l4.75 4.75a.84.84 0 0 1 .188.29c.04.105.063.218.063.335 0 .117-.024.23-.063.336a.84.84 0 0 1-.187.289l-4.75 4.75a.822.822 0 0 1-.625.262.902.902 0 0 1-.625-.285.883.883 0 0 1-.278-.641.88.88 0 0 1 .278-.637Z">
      </path>
    </svg>
  </span>
</button>

<cr-action-menu id="tabMenu" non-modal
    data-dialog-label="$i18n{tabPickerShareTabsLabel}"
    @close="${this.onMenuClose_}"
    @unbounded-show-error="${this.onMenuUnboundedShowError_}"
    @pointermove="${this.onPointerInteract_}">
  <div class="menu-content">
    <div class="search-header" @mouseover="${this.onSearchAreaMouseover_}"
        @click="${this.onSearchAreaMouseover_}"
        @pointerdown="${this.onSearchAreaMouseover_}">
      <div class="search-box">
        <span class="search-icon" aria-hidden="true">
          <svg viewBox="0 0 20 20" width="18" height="18" fill="none">
            <circle cx="9" cy="9" r="5.75" stroke="currentColor"
                stroke-width="1.6">
            </circle>
            <path d="M13.5 13.5L17 17" stroke="currentColor" stroke-width="1.6"
                stroke-linecap="round">
            </path>
          </svg>
        </span>
        <input id="searchInput" class="search-input" type="search"
            dir="${this.searchQuery_ ? 'auto' : nothing}"
            placeholder="$i18n{tabPickerSearchPlaceholder}"
            aria-label="$i18n{tabPickerSearchPlaceholder}"
            .value="${this.searchQuery_}" @input="${this.onSearchInput_}"
            @keydown="${this.onSearchKeydown_}">
      </div>
    </div>

    <div id="emptyStateRegion" role="status" aria-live="polite">
      ${this.getTotalTabCount_() === 0 ? html`
        <div id="emptyState" class="empty-state">
          ${this.searchQuery_.trim().length > 0 ? html`
            $i18n{tabPickerEmptySearchTitle}
          ` : html`
            $i18n{tabPickerEmptyTabsTitle}
          `}
        </div>
      ` : ''}
    </div>

    <div class="tab-list" role="menu"
        aria-label="$i18n{tabPickerOpenTabsAriaLabel}"
        ?hidden="${this.getTotalTabCount_() === 0}"
        @mouseover="${this.onTabListMouseover_}">
      ${repeat(
          this.groupedTabs_, (group) => group.windowId,
          (group) => renderWindowGroup(this, group))}
    </div>

    <div id="maxTabsLimitRegion" class="limit-banner-region" role="status"
        aria-live="polite">
      ${this.isAtSelectionLimit_() ? html`
        <div id="maxTabsLimitHint" class="limit-banner">
          $i18n{tabPickerMaxTabsLimitHint}
        </div>
      ` : ''}
    </div>
  </div>
</cr-action-menu>
<!--_html_template_end_-->`;
}
