// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, repeat} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LaunchpadTaskListElement} from './launchpad_task_list.js';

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
</div>
<!--_html_template_end_-->`;
}
