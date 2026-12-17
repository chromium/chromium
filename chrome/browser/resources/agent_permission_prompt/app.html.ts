// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {AgentPermissionPromptAppElement} from './app.js';

export function getHtml(this: AgentPermissionPromptAppElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div class="card">
  ${this.hasPrompt_() ? html`
    <div id="prompt-section" class="section" role="dialog"
        aria-labelledby="dialog-title">
      <div class="dialog-header">
        <div class="chrome-icon" aria-hidden="true">
          <svg viewBox="0 0 24 24" width="24" height="24" fill="currentColor">
            <path
                d="M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm0 5.5c2.48 0 4.5 2.02 4.5 4.5 0 .88-.26 1.7-.7 2.39l-2.97 5.14A7.96 7.96 0 0 1 12 20c-.42 0-.84-.03-1.25-.1l2.24-3.88c.63-.63 1.01-1.5 1.01-2.46 0-.02 0-.04 0-.06a4.5 4.5 0 0 0-3.28-4.33L11.99 7.5H12zm-6.83 1.2L8.4 14.3a4.49 4.49 0 0 0 3.6 2.2l-1.95 3.38A8.01 8.01 0 0 1 4 12c0-1.18.26-2.3.72-3.3h.45zM12 4c2.85 0 5.34 1.49 6.76 3.74h-6.76c-2.09 0-3.85 1.43-4.35 3.36L5.55 7.46A7.98 7.98 0 0 1 12 4zm0 5.5a2.5 2.5 0 1 1 0 5 2.5 2.5 0 0 1 0-5z">
            </path>
          </svg>
        </div>
        <h1 id="dialog-title" class="dialog-title">${this.getHeading_()}</h1>
      </div>

      <div id="permission-sections" class="permission-sections">
        ${this.hasSharedTabs_() ? html`
          <div class="perm-group">
            <div class="perm-group-header">
              <div class="perm-group-icon" aria-hidden="true">
                <svg viewBox="0 0 24 24" width="18" height="18"
                    fill="currentColor">
                  <path
                      d="M21 3H3c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h18c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2zm0 16H3V5h10v4h8v10z">
                  </path>
                </svg>
              </div>
              <span>$i18n{shareTabsHeader}</span>
            </div>
            <div class="tab-list">
              ${this.getSharedTabs_().map(item => html`
                <div class="tab-row" ?data-unselected="${!item.selected}">
                  <div class="tab-favicon-tile" aria-hidden="true">
                    ${item.faviconStyle ? html`
                      <div class="tab-favicon"
                          style="background-image: ${item.faviconStyle}">
                      </div>
                    ` : html`
                      <svg viewBox="0 0 24 24" width="20" height="20"
                          fill="currentColor" class="tab-favicon-fallback">
                        <path
                            d="M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm-1 17.93c-3.95-.49-7-3.85-7-7.93 0-.62.08-1.21.21-1.79L9 15v1c0 1.1.9 2 2 2v1.93zm6.9-2.54c-.26-.81-1-1.39-1.9-1.39h-1v-3c0-.55-.45-1-1-1H8v-2h2c.55 0 1-.45 1-1V7h2c1.1 0 2-.9 2-2v-.41c2.93 1.19 5 4.06 5 7.41 0 2.08-.8 3.97-2.1 5.39z">
                        </path>
                      </svg>
                    `}
                  </div>
                  <div class="tab-info">
                    <div class="tab-title" title="${item.title}">
                      ${item.title}
                    </div>
                    ${item.subtitle ? html`
                      <div class="tab-subtitle" title="${item.subtitle}">
                        ${item.subtitle}
                      </div>
                    ` : nothing}
                  </div>
                  <div class="tab-controls">
                    ${item.canActuate ? html`
                      <div class="mode-select-wrapper ${item.mode}">
                        <!-- TODO(crbug.com/593046030): Include the tab title in
                             the select's accessible name once strings are
                             finalized. -->
                        <select class="mode-select"
                            aria-label="$i18n{tabAccessModeLabel}"
                            data-tab-id="${item.tabId}"
                            ?disabled="${!item.selected || this.isDecided_()}"
                            .value="${item.mode}"
                            @change="${this.onTabModeChange_}">
                          <option value="actuate"
                              ?selected="${item.mode === 'actuate'}">
                            $i18n{actuate}
                          </option>
                          <option value="read-only"
                              ?selected="${item.mode === 'read-only'}">
                            $i18n{readOnly}
                          </option>
                        </select>
                        <svg class="mode-select-chevron" viewBox="0 0 24 24"
                            width="16" height="16" fill="currentColor"
                            aria-hidden="true">
                          <path d="M7 10l5 5 5-5z"></path>
                        </svg>
                      </div>
                    ` : html`
                      <span class="mode-badge read-only">$i18n{readOnly}</span>
                    `}
                    <input type="checkbox" class="tab-checkbox"
                        aria-label="${item.title}" data-tab-id="${item.tabId}"
                        ?disabled="${this.isDecided_()}"
                        .checked="${item.selected}"
                        @change="${this.onTabCheckboxChange_}">
                  </div>
                </div>
              `)}
            </div>
          </div>
        ` : nothing}

        ${this.hasOrigins_() ? html`
          <div class="perm-group">
            <div class="perm-group-header">
              <div class="perm-group-icon" aria-hidden="true">
                <svg viewBox="0 0 24 24" width="18" height="18"
                    fill="currentColor">
                  <path
                      d="M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm-1 17.93c-3.95-.49-7-3.85-7-7.93 0-.62.08-1.21.21-1.79L9 15v1c0 1.1.9 2 2 2v1.93zm6.9-2.54c-.26-.81-1-1.39-1.9-1.39h-1v-3c0-.55-.45-1-1-1H8v-2h2c.55 0 1-.45 1-1V7h2c1.1 0 2-.9 2-2v-.41c2.93 1.19 5 4.06 5 7.41 0 2.08-.8 3.97-2.1 5.39z">
                  </path>
                </svg>
              </div>
              <span>$i18n{originsHeader}</span>
            </div>
            <div class="origin-chips">
              ${this.getOrigins_().map(item => html`
                <button type="button" role="checkbox" class="origin-chip"
                    aria-checked="${item.selected ? 'true' : 'false'}"
                    ?data-selected="${item.selected}"
                    ?disabled="${this.isDecided_()}"
                    data-origin="${item.pattern}" title="${item.tooltip}"
                    @click="${this.onOriginChipClick_}">
                  <span class="origin-check-box" aria-hidden="true">
                    ${item.selected ? html`
                      <svg viewBox="0 0 24 24" width="16" height="16"
                          fill="currentColor">
                        <path
                            d="M19 3H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2zm-9 14l-5-5 1.41-1.41L10 14.17l7.59-7.59L19 8l-9 9z">
                        </path>
                      </svg>
                    ` : html`
                      <svg viewBox="0 0 24 24" width="16" height="16"
                          fill="currentColor">
                        <path
                            d="M19 5v14H5V5h14m0-2H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2z">
                        </path>
                      </svg>
                    `}
                  </span>
                  <span class="origin-favicon" aria-hidden="true"
                      style="background-image: ${item.faviconStyle}">
                  </span>
                  <span class="origin-label">${item.label}</span>
                </button>
              `)}
            </div>
          </div>
        ` : nothing}
      </div>

      <div class="actions">
        <span id="decision-chip" role="status" aria-live="polite"
            ?hidden="${!this.getDecisionLabel_()}"
            class="status-chip ${this.getDecisionClass_()}">
          ${this.getDecisionLabel_()}
        </span>
        <button id="deny-btn" type="button" class="btn btn-outlined"
            ?disabled="${this.isDecided_()}" @click="${this.onDenyClick_}">
          $i18n{deny}
        </button>
        <button id="allow-btn" type="button" class="btn btn-primary"
            ?disabled="${this.isDecided_() || !this.hasAnySelection_()}"
            @click="${this.onAllowClick_}">
          <span>$i18n{allow}</span>
          <svg viewBox="0 0 24 24" width="16" height="16" fill="currentColor"
              aria-hidden="true">
            <path d="M12 4l-1.41 1.41L16.17 11H4v2h12.17l-5.58 5.59L12 20l8-8z">
            </path>
          </svg>
        </button>
      </div>
    </div>
  ` : html`
    <div id="idle-section" class="idle-section">
      <div class="idle-icon" aria-hidden="true">
        <svg viewBox="0 0 24 24" width="18" height="18" fill="currentColor">
          <path
              d="M12 2L4 5v6.09c0 5.05 3.41 9.76 8 10.91 4.59-1.15 8-5.86 8-10.91V5l-8-3zm0 10.99h6c-.53 3.74-3.03 7.08-6 8.05V13H6V6.3l6-2.25v8.94z">
          </path>
        </svg>
      </div>
      <span id="idle-status" class="idle-status">$i18n{idleStatus}</span>
    </div>
  `}
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
