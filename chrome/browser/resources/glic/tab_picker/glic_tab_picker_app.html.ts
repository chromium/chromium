// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing, repeat} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {GlicTabPickerAppElement} from './glic_tab_picker_app.js';

export function getHtml(this: GlicTabPickerAppElement) {
  return html`<!--_html_template_start_-->
<div class="dialog-shell" @keydown="${this.onKeydown_}">
  <header class="dialog-header">
    <h1 id="dialogTitle">${this.heading_}</h1>
    <p id="privacyNote" class="privacy-note">${this.privacyNote_}</p>
  </header>

  <main class="content-grid">
    <section class="left-pane" aria-label="$i18n{openTabsAriaLabel}">
      <div class="search-wrapper">
        <cr-icon icon="cr:search" class="search-icon" aria-hidden="true">
        </cr-icon>
        <input id="searchInput" type="text" .value="${this.searchQuery_}"
            placeholder="$i18n{searchPlaceholder}"
            aria-label="$i18n{searchPlaceholder}"
            @input="${this.onSearchInput_}">
        ${this.searchQuery_.length > 0 ? html`
          <button id="clearSearchButton" type="button"
              class="clear-search-button" title="$i18n{clearSearchLabel}"
              aria-label="$i18n{clearSearchLabel}"
              @click="${this.onClearSearchClick_}">
            &#215;
          </button>
        ` : nothing}
      </div>

      <div class="tabs-scroll">
        ${repeat(
            this.visibleSections_, section => section.id, section => html`
          <div id="${section.id}" class="window-section">
            <h2 id="${section.id}Header" class="section-header">
              ${section.label}
            </h2>
            <div class="section-list" role="list"
                aria-labelledby="${section.id}Header">
              ${repeat(section.tabs, tab => tab.tabId, tab => html`
                <div class="${this.getRowClass_(tab.tabId)}" role="listitem"
                    data-tab-id="${tab.tabId}" @click="${this.onRowClick_}"
                    @pointerenter="${this.onRowPointerenter_}"
                    @focusin="${this.onRowFocusin_}">
                  <span class="tab-checkbox-wrapper">
                    <input type="checkbox" class="tab-checkbox"
                        data-tab-id="${tab.tabId}"
                        aria-labelledby="tabTitle-${tab.tabId}"
                        aria-describedby="tabMeta-${tab.tabId}"
                        aria-disabled="${
                            this.isTabDisabled_(tab.tabId) ? 'true' : 'false'}"
                        .checked="${this.isTabSelected_(tab.tabId)}"
                        @click="${this.onCheckboxClick_}"
                        @change="${this.onCheckboxChange_}">
                    <svg class="tab-checkbox-checkmark" viewBox="0 0 12 12"
                        aria-hidden="true">
                      <path fill-rule="evenodd" clip-rule="evenodd"
                          d="m10.192 2.121-6.01 6.01-2.121-2.12L1 7.07l2.121
                             2.121.707.707.354.354 7.071-7.071-1.06-1.06Z">
                      </path>
                    </svg>
                  </span>
                  <img class="tab-favicon" src="${this.getFaviconUrl_(tab.url)}"
                      alt="">
                  <div class="tab-info">
                    <div id="tabTitle-${tab.tabId}" class="tab-title"
                        title="${tab.title}">
                      ${tab.title}
                    </div>
                    <div id="tabMeta-${tab.tabId}" class="tab-meta">
                      <span class="tab-domain">${tab.domain}</span>
                      ${tab.group ? html`
                        <span class="tab-group-pill">
                          <span class="tab-group-dot" aria-hidden="true"
                              style="--group-dot-color: ${
                                  this.getGroupDotColor_(tab.group.color)}">
                          </span>
                          ${tab.group.title ? html`
                            <span class="tab-group-title">
                              ${tab.group.title}
                            </span>
                          ` : nothing}
                        </span>
                      ` : nothing}
                    </div>
                  </div>
                </div>
              `)}
            </div>
          </div>
        `)}

        <div class="empty-state-region" role="status" aria-live="polite">
          ${this.visibleSections_.length === 0 ? html`
            <div class="empty-state">${this.getEmptyStateText_()}</div>
          ` : nothing}
        </div>
      </div>
    </section>

    <section class="right-pane" aria-label="$i18n{previewLabel}">
      <div class="preview-card">
        <h2 class="preview-header">$i18n{previewLabel}</h2>
        <div class="preview-viewport">
          ${this.previewThumbnailUrl_ ? html`
            <img id="previewImage" src="${this.previewThumbnailUrl_}" alt="">
          ` : html`
            <div id="previewPlaceholder" class="preview-placeholder"
                aria-hidden="true">
              <div class="wireframe-chrome">
                <span class="wireframe-dot"></span>
                <span class="wireframe-dot"></span>
                <span class="wireframe-dot"></span>
                <span class="wireframe-omnibox">
                  ${this.previewedTab_ ? html`
                    <img class="wireframe-favicon"
                        src="${this.getPreviewFaviconUrl_()}" alt="">
                    <span class="wireframe-domain">
                      ${this.previewedTab_.domain}
                    </span>
                  ` : nothing}
                </span>
              </div>
              <div class="wireframe-body">
                <div class="wireframe-hero"></div>
                <div class="wireframe-line wide"></div>
                <div class="wireframe-line medium"></div>
                <div class="wireframe-line short"></div>
              </div>
            </div>
          `}
        </div>

        ${this.previewedTab_ ? html`
          <div id="previewCaption" class="preview-caption">
            <img class="preview-caption-favicon"
                src="${this.getPreviewFaviconUrl_()}" alt="">
            <div class="preview-caption-text">
              <div class="preview-caption-title"
                  title="${this.previewedTab_.title}">
                ${this.previewedTab_.title}
              </div>
              <div class="preview-caption-domain">
                ${this.previewedTab_.domain}
              </div>
            </div>
          </div>
        ` : html`
          <div id="previewCaption" class="preview-caption empty">
            $i18n{previewEmptyHint}
          </div>
        `}
      </div>
    </section>
  </main>

  <footer class="dialog-footer">
    <cr-button id="cancelButton" class="tonal-button"
        ?disabled="${this.isSubmitting_}" @click="${this.onCancelClick_}">
      $i18n{cancelLabel}
    </cr-button>
    <cr-button id="shareButton" class="action-button"
        aria-describedby="privacyNote" ?disabled="${this.isSubmitting_}"
        @click="${this.onShareClick_}">
      ${this.shareButtonLabel_}
    </cr-button>
  </footer>
</div>
<!--_html_template_end_-->`;
}
