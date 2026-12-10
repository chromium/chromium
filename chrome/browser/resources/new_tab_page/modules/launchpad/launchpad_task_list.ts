// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './launchpad_task_item.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LaunchpadTask} from '../../launchpad_types.mojom-webui.js';

import {LaunchpadUserAction, recordLaunchpadUserAction} from './launchpad_metrics.js';
import {getCss} from './launchpad_task_list.css.js';
import {getHtml} from './launchpad_task_list.html.js';

export interface LaunchpadTaskListElement {
  $: {
    seeMore: HTMLElement,
    seeMoreLink: HTMLAnchorElement,
    taskList: HTMLElement,
  };
}

/**
 * Displays the stacked list of task cards inside the NTP Launchpad widget.
 */
export class LaunchpadTaskListElement extends CrLitElement {
  static get is() {
    return 'ntp-launchpad-task-list';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      controlsDisabled: {type: Boolean},
      isRefreshing: {type: Boolean},
      tasks: {type: Array},
    };
  }

  // Disables all interactive task controls (e.g. when rendering sample tasks).
  accessor controlsDisabled: boolean = false;
  // Forwarded to task items to disable agent actuation and status mutations
  // while the parent widget is refreshing tasks.
  accessor isRefreshing: boolean = false;
  accessor tasks: LaunchpadTask[] = [];

  protected onSeeMoreLinkClick_() {
    this.fire('usage');
    recordLaunchpadUserAction(LaunchpadUserAction.SHOW_MORE_CLICKED);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-launchpad-task-list': LaunchpadTaskListElement;
  }
}

customElements.define(LaunchpadTaskListElement.is, LaunchpadTaskListElement);
