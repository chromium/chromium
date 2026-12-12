// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ContextHubAppElement} from './app.js';

export function getHtml(this: ContextHubAppElement) {
  // clang-format off
  return html`
<!-- SIDEBAR -->
${!this.isSidePanel_ ? html`
  <aside>
    <div>
      <!-- Logo Section -->
      <div class="logo-section">
        <cr-icon icon="cr:chrome-product"></cr-icon>
        <span id="sidebar-logo-text">Context Hub</span>
      </div>

      <!-- Navigation Links -->
      <cr-menu-selector id="selector" selectable="a:not(.disabled)"
          selected-attribute="selected" attr-for-selected="data-route"
          selected="${this.currentView_}"
          @selected-changed="${this.onSelectedChanged_}"
          @click="${this.onSelectorClick_}">
        ${this.launchpadEnabled_ ? html`
          <a role="menuitem" href="#launchpad" data-route="launchpad"
              class="cr-nav-menu-item">
            <cr-icon icon="cr:chrome-extension-filled"></cr-icon>
            LaunchPad
          </a>
        ` : ''}
        <a role="menuitem" href="#memory-banks" data-route="memory-banks"
            class="cr-nav-menu-item">
          <cr-icon icon="cr:history"></cr-icon>
          Memory banks
        </a>
        <a role="menuitem" href="#tab-groups" data-route="tab-groups"
            class="cr-nav-menu-item">
          <cr-icon icon="cr:domain"></cr-icon>
          Tab groups
        </a>
        <a role="menuitem" href="#topics" data-route="topics"
            class="cr-nav-menu-item">
          <cr-icon icon="context-hub:topic"></cr-icon>
          Topics
        </a>
        <a role="menuitem" href="#jumpstart" data-route="jumpstart"
            class="cr-nav-menu-item">
          <cr-icon icon="cr:search"></cr-icon>
          JumpStart
        </a>
        <a role="menuitem" href="#record-replay" data-route="record-replay"
            class="cr-nav-menu-item">
          <cr-icon icon="cr:videocam"></cr-icon>
          Record and Replay
        </a>
        ${this.projectResumeEnabled_ ? html`
          <a role="menuitem" href="#project-resume" data-route="project-resume"
              class="cr-nav-menu-item">
            <cr-icon icon="context-hub:work"></cr-icon>
            Project Resume
          </a>
        ` : ''}
      </cr-menu-selector>
    </div>
  </aside>
` : ''}

<!-- CONTENT AREA -->
<div class="content-area ${this.isSidePanel_ ? 'side-panel' : ''}"
    .innerHTML="${this.getCurrentViewElement_()}">
</div>`;
  // clang-format on
}
