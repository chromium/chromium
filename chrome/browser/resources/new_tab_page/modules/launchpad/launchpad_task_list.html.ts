// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, repeat} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LaunchpadTaskListElement} from './launchpad_task_list.js';

// TODO(b/585642638): Localize See more link label and aria-label once UX copy
// is finalized.
export function getHtml(this: LaunchpadTaskListElement) {
  return html`<!--_html_template_start_-->
<div id="container">
  <div id="taskList" role="list">
    ${repeat(this.tasks, item => item.id, item => html`
      <ntp-launchpad-task-item role="listitem" .task="${item}"
          .controlsDisabled="${this.controlsDisabled}"
          .isRefreshing="${this.isRefreshing}">
      </ntp-launchpad-task-item>
    `)}
  </div>
  <div id="seeMore" ?hidden="${this.tasks.length === 0}">
    <a id="seeMoreLink" href="chrome://context-hub/#launchpad" target="_blank"
        rel="noopener" aria-label="See more Chrome Launchpad to-dos"
        @click="${this.onSeeMoreLinkClick_}">
      See more
      <div id="seeMoreHoverLayer"></div>
    </a>
  </div>
</div>
<!--_html_template_end_-->`;
}
