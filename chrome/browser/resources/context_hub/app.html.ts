// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ContextHubAppElement} from './app.js';

export function getHtml(this: ContextHubAppElement) {
  // clang-format off
  return html`
${!this.isSidePanel_ ? html`
  <header class="webui-header">
    <div class="logo-section">
      <cr-icon icon="cr:chrome-product"></cr-icon>
      <span id="header-logo-text">Context Hub</span>
    </div>
    ${this.currentView_ === 'launchpad' && this.launchpadEnabled_ ? html`
      <div class="header-actions">
        ${this.feedbackModeEnabled_ && this.hasGeneralFeedbackFormUrl_() ? html`
          <cr-button id="giveFeedbackButton"
              class="give-feedback-button"
              @click="${this.onGiveFeedbackClick_}">
            <cr-icon slot="prefix-icon" icon="context-hub:feedback"></cr-icon>
            Give feedback
          </cr-button>
        ` : ''}
        <div class="feedback-toggle-container">
          <span id="feedbackModeLabel" class="feedback-toggle-label">
            Feedback mode
          </span>
          <cr-toggle id="feedbackModeToggle"
              ?checked="${this.feedbackModeEnabled_}"
              aria-labelledby="feedbackModeLabel"
              @change="${this.onFeedbackModeToggleChange_}">
          </cr-toggle>
        </div>
      </div>
    ` : ''}
  </header>
` : ''}

<div class="page-split">
  <!-- SIDEBAR -->
  ${!this.isSidePanel_ ? html`
    <aside>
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
    </aside>
  ` : ''}

  <!-- CONTENT AREA -->
  <div class="content-area ${this.isSidePanel_ ? 'side-panel' : ''}">
    <if expr="not is_android">
    ${this.currentView_ === 'launchpad' && this.launchpadEnabled_ ? html`
      <ai-taskbox .feedbackModeEnabled="${this.feedbackModeEnabled_}">
      </ai-taskbox>
    ` : html`
      <div class="view-host" .innerHTML="${this.getCurrentViewElement_()}">
      </div>
    `}
    </if>
    <if expr="is_android">
    <div class="view-host" .innerHTML="${this.getCurrentViewElement_()}">
    </div>
    </if>
  </div>
</div>`;
  // clang-format on
}
