// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LaunchpadTaskItemElement} from './launchpad_task_item.js';

// TODO(b/585642638): Localize button title and aria-label strings via
// I18nMixinLit (using htmlEscape() for dynamic task titles) once UX copy is
// finalized.
export function getHtml(this: LaunchpadTaskItemElement) {
  return html`<!--_html_template_start_-->
<div id="taskCard">
  <cr-icon-button id="completeButton" class="no-overlap"
      iron-icon="launchpad:radio-button-unchecked" title="Mark complete"
      aria-label="Mark ${this.task.title} as complete">
  </cr-icon-button>
  <div id="taskInfo">
    <div id="title" title="${this.task.title}">${this.task.title}</div>
    <div id="description" title="${this.task.description}">
      ${this.task.description}
    </div>
  </div>
  <div id="taskActions" ?hidden="${!this.hasTaskActions_()}">
    ${this.task.canAutoBrowse ? html`
      <cr-button id="autoBrowseButton" class="tonal-button"
          title="Use Chrome Autobrowse to complete task"
          aria-label="Use Chrome Autobrowse to complete ${this.task.title}">
        <cr-icon icon="launchpad:cursor-spark" aria-hidden="true"></cr-icon>
      </cr-button>
    ` : nothing}
    <cr-button id="ctaButton" class="tonal-button" aria-describedby="title"
        title="${this.task.ctaLabel}" ?hidden="${!this.task.ctaLabel}">
      <span id="ctaLabel">${this.task.ctaLabel}</span>
    </cr-button>
  </div>
  <cr-icon-button id="moreActionsButton" class="icon-more-vert no-overlap"
      title="More actions" aria-label="More actions for ${this.task.title}">
  </cr-icon-button>
</div>
<!--_html_template_end_-->`;
}
