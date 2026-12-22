// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getFaviconForPageURL} from '//resources/js/icon.js';
import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {TabInfo, TabsFromOtherDevicesAppElement} from './app.js';

// TODO(crbug.com/488242420): Implement pixel tests to cover this UI, including
// "no screenshots", "screenshots", "screenshot but load failed" cases.

export function getHtml(this: TabsFromOtherDevicesAppElement) {
  return html`<!--_html_template_start_-->
<div id="container">
  <cr-toolbar-search-field id="search-input" label="$i18n{searchPrompt}"
      clear-label="$i18n{clearSearch}"
      @search-changed="${this.onSearchChanged_}"
      ?hidden="${this.syncedDevices_.length === 0}">
  </cr-toolbar-search-field>

  ${this.syncedDevices_.length === 0 ? html`
    <div class="empty-message">$i18n{noSyncedResults}</div>
  ` : ''}

  ${this.searchQuery_ && this.getFilteredTabs_().length === 0 ? html`
    <div class="empty-message">$i18n{noSearchResults}</div>
  ` : ''}

  ${this.syncedDevices_.length > 0 && !this.searchQuery_ ? html`
    <div id="picker-container">
      <cr-button id="picker-button" @click="${this.onDeviceSelectClick_}">
        ${this.getSelectedDeviceName_()}
        <cr-icon icon="cr:arrow-drop-down"></cr-icon>
      </cr-button>
      <cr-action-menu id="deviceMenu">
        ${this.syncedDevices_.map(item => html`
          <button class="dropdown-item" @click="${this.onDeviceItemClick_}"
              data-tag="${item.tag}">
            ${item.name}
          </button>
        `)}
      </cr-action-menu>
    </div>
  ` : ''}

  <div id="tabs" class="${this.showScreenshots_ ? 'grid' : ''}">
    ${this.getFilteredTabs_().map((item: TabInfo) => html`
      <div class="tab ${this.showScreenshots_ ? 'grid' : ''}"
          @click="${this.onTabClick_}" @auxclick="${this.onTabAuxclick_}"
          data-session-tag="${item.sessionTag}" data-tab-id="${item.sessionId}">
        <div class="tab-header">
          <div class="tab-favicon-container">
            <div class="tab-favicon"
                style="background-image:
                        ${getFaviconForPageURL(item.url, true)}">
            </div>
          </div>
          <div class="tab-info">
            <span class="tab-title">${item.title}</span>
            ${!this.showScreenshots_ ? html`
              <div class="tab-details">
                <span class="tab-url">${this.getHostname_(item.url)}</span>
                <span class="tab-timestamp-separator">&#x2022;</span>
                <span class="tab-timestamp">${item.timestampDisplayStr}</span>
              </div>
            ` : ''}
          </div>
        </div>
        ${this.showScreenshots_ ? html`
          ${item.screenshotUrl &&
                  !this.screenshotLoadFailed_(
                      item.sessionTag, item.sessionId) ?
              html`
            <img class="tab-screenshot" src="${item.screenshotUrl}"
                @error="${this.onScreenshotError_}"
                data-session-tag="${item.sessionTag}"
                data-tab-id="${item.sessionId}">
          ` : html`
            <div class="tab-screenshot fallback"></div>
          `}
        ` : ''}
      </div>
    `)}
  </div>
</div>
<!--_html_template_end_-->`;
}
