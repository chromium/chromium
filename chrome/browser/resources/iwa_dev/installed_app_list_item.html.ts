// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {InstalledAppListItemElement} from './installed_app_list_item.js';

export function getHtml(this: InstalledAppListItemElement) {
  return html`
<div id="main-row">
  <div class="icon-circle" title="Launch ${this.app.name}"
      @click="${this.onLaunchClick}">
    <img class="app-icon" draggable="false"
        src="chrome://app-icon/${this.app.appId}/48" alt="">
    <div class="launch-overlay">
      <cr-icon icon="cr:open-in-new"></cr-icon>
    </div>
  </div>
  <div id="details">
    <div id="header">
      <span class="app-name" title="Launch ${this.app.name}"
          @click="${this.onLaunchClick}">
        ${this.app.name}
        <cr-icon class="icon-16" icon="cr:open-in-new"></cr-icon>
      </span>
      <span id="version">v${this.app.installedVersion}</span>
      <span id="source-text">&#x2022; ${this.sourceMetadata.label}</span>
    </div>
    <div id="id">ID: ${this.app.webBundleId}</div>
    <div id="source">
      ${this.sourceMetadata.description}
      ${this.isManifestApp_() ? html`
        <cr-icon-button id="copy-btn"
            class="${this.copied_ ? '' : 'icon-copy-content'}"
            iron-icon="${this.copied_ ? 'cr:check' : nothing}" aria-label="${
                this.copied_ ? 'Copied' : 'Copy update manifest URL'}"
            title="${this.copied_ ? 'Copied' : 'Copy update manifest URL'}"
            @click="${this.onCopyClick}">
        </cr-icon-button>
      ` : ''}
    </div>
  </div>
  <div id="actions">
    ${this.isManifestApp_() ? html`
      <div id="split-button">
        <cr-button id="update-btn"
            ?disabled="${this.isUpdating || this.isApplyingPendingUpdate}"
            @click="${this.onUpdateClick}">
          Update
        </cr-button>
        <cr-button id="update-options-btn" aria-label="Update options"
            title="Update options"
            ?disabled="${this.isUpdating || this.isApplyingPendingUpdate}"
            @click="${this.onUpdateOptionsClick}">
          <cr-icon class="icon-16" icon="cr:settings-filled"></cr-icon>
        </cr-button>
      </div>
    ` : html`
      <cr-button id="update-btn"
          ?disabled="${this.isUpdating || this.isApplyingPendingUpdate}"
          @click="${this.onUpdateClick}">
        Update
      </cr-button>
    `}
    <cr-button id="uninstall-btn" @click="${this.onUninstallClick}">
      Uninstall
    </cr-button>
  </div>
</div>
${this.app.pendingUpdateVersion ? html`
  <div id="pending-update-notice">
    <div class="pending-update-message">
      <cr-icon class="icon-16" icon="cr:info" aria-hidden="true"></cr-icon>
      <span>
        <strong>v${this.app.pendingUpdateVersion} ready</strong> &#x2014; Close open
        app windows to apply.
      </span>
    </div>
    <cr-button id="apply-pending-update-btn"
        ?disabled="${this.isApplyingPendingUpdate || this.isUpdating}"
        title="${this.getApplyPendingUpdateLabel_()}"
        aria-label="${this.getApplyPendingUpdateLabel_()}"
        @click="${this.onApplyPendingUpdateClick_}">
      ${this.isApplyingPendingUpdate ? 'Applying…' : 'Close windows'}
    </cr-button>
  </div>
` : ''}
${this.app.subApps.length > 0 ? html`
  <div id="sub-apps-section">
    <button id="sub-apps-toggle" type="button"
        aria-expanded="${this.subAppsExpanded_}"
        @click="${this.onToggleSubAppsClick}">
      <cr-icon class="icon-16"
          icon="${this.subAppsExpanded_ ? 'cr:keyboard-arrow-up' :
                                          'cr:keyboard-arrow-down'}">
      </cr-icon>
      <span>Sub-apps (${this.app.subApps.length})</span>
    </button>
    ${this.subAppsExpanded_ ? html`
      <div id="sub-apps-list" role="list">
        ${this.app.subApps.map(item => html`
          <div class="sub-app-item" role="listitem">
            <div class="icon-circle sub-app-icon-circle"
                title="Launch ${item.name}" data-app-id="${item.appId}"
                @click="${this.onLaunchClick}">
              <img class="app-icon" draggable="false"
                  src="chrome://app-icon/${item.appId}/32" alt="">
              <div class="launch-overlay">
                <cr-icon icon="cr:open-in-new"></cr-icon>
              </div>
            </div>
            <span class="app-name sub-app-name" title="Launch ${item.name}"
                data-app-id="${item.appId}" @click="${this.onLaunchClick}">
              ${item.name}
              <cr-icon class="icon-16" icon="cr:open-in-new"></cr-icon>
            </span>
            <cr-button class="sub-app-uninstall-btn" data-app-id="${item.appId}"
                @click="${this.onUninstallClick}">
              Uninstall
            </cr-button>
          </div>
        `)}
      </div>
    ` : ''}
  </div>
` : ''}`;
}
