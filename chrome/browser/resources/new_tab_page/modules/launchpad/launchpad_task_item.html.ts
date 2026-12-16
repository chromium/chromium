// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LaunchpadTaskItemElement} from './launchpad_task_item.js';

// TODO(b/585642638): Localize button title, aria-label, and menu item strings
// via I18nMixinLit once UX copy is finalized.
export function getHtml(this: LaunchpadTaskItemElement) {
  return html`<!--_html_template_start_-->
<div id="taskCard" class="${this.isCompleting_() ? 'completing' : ''}">
  <cr-icon-button id="completeButton" class="no-overlap"
      suppress-rtl-flip
      iron-icon="${this.isCompleting_() ?
          'cr:check-circle' :
          'launchpad:radio-button-unchecked'}"
      title="Mark complete"
      aria-label="Mark ${this.task.title} as complete"
      ?disabled="${this.isStatusMutationDisabled_()}"
      @click="${this.onCompleteButtonClick_}">
  </cr-icon-button>
  <div id="taskInfo">
    <div id="titleRow">
      <div id="title" title="${this.task.title}">${this.task.title}</div>
      ${this.task.deadlineLabel ? html`
        <div id="deadlineChip" title="${this.task.deadlineLabel}">
          ${this.task.deadlineLabel}
        </div>
      ` : nothing}
    </div>
    <div id="description" title="${this.task.description}">
      ${this.task.description}
    </div>
  </div>
  <div id="taskActions" ?hidden="${!this.hasTaskActions_()}">
    ${this.browserTaskPrompt_ ? html`
      <cr-button id="autoBrowseButton" class="tonal-button"
          title="Complete this task agentically"
          aria-label="Complete ${this.task.title} agentically"
          ?disabled="${this.controlsDisabled || this.isRefreshing ||
              this.isInvokingTask_}"
          @click="${this.onAgentActuationClick_}">
        <cr-icon icon="launchpad:cursor-spark" aria-hidden="true"></cr-icon>
      </cr-button>
    ` : nothing}
    <cr-button id="ctaButton" class="tonal-button" aria-describedby="title"
        title="${this.openTabAction_?.label ?? ''}"
        ?disabled="${this.controlsDisabled || this.isOpeningTabs_}"
        ?hidden="${!this.openTabAction_}" @click="${this.onCtaClick_}">
      <span id="ctaLabel">${this.openTabAction_?.label ?? ''}</span>
    </cr-button>
  </div>
  <cr-icon-button id="moreActionsButton" class="icon-more-vert no-overlap"
      title="More actions" aria-label="More actions for ${this.task.title}"
      aria-haspopup="menu" aria-expanded="${this.isMenuOpen_}"
      ?disabled="${this.isStatusMutationDisabled_()}"
      @click="${this.onMoreActionsButtonClick_}">
  </cr-icon-button>
</div>
<cr-action-menu id="menu" @close="${this.onMenuClose_}">
  <button id="menuCompleteButton" class="dropdown-item"
      ?disabled="${this.isStatusMutationDisabled_()}"
      @click="${this.onMenuCompleteButtonClick_}">
    <cr-icon id="menuCompleteIcon" class="action-menu-icon"
        icon="cr:check-circle" aria-hidden="true">
    </cr-icon>
    Mark complete
  </button>
  ${this.sourceUrls_.length > 0 ? html`
    <button id="viewSourcesButton" class="dropdown-item"
        ?disabled="${this.isOpeningTabs_}"
        @click="${this.onViewSourcesButtonClick_}">
      <cr-icon class="action-menu-icon" icon="cr:open-in-new"
          aria-hidden="true">
      </cr-icon>
      ${this.getViewSourcesLabel_()}
    </button>
  ` : nothing}
  ${this.bugReportUrl_ ? html`
    <button id="fileBugButton" class="dropdown-item"
        @click="${this.onFileBugButtonClick_}">
      <cr-icon class="action-menu-icon" icon="launchpad:bug-report"
          aria-hidden="true">
      </cr-icon>
      File a bug
    </button>
  ` : nothing}
  <hr id="actionMenuDivider">
  <button id="dismissButton" class="dropdown-item"
      ?disabled="${this.isStatusMutationDisabled_()}"
      @click="${this.onDismissButtonClick_}">
    <cr-icon id="dismissIcon" class="action-menu-icon" icon="cr:close"
        aria-hidden="true">
    </cr-icon>
    Dismiss
  </button>
</cr-action-menu>
<!--_html_template_end_-->`;
}
