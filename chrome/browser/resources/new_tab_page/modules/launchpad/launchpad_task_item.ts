// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import './icons.html.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './launchpad_task_item.css.js';
import {getHtml} from './launchpad_task_item.html.js';

// TODO(b/585642152): Replace with the generated Launchpad Mojom task type once
// the Launchpad Mojom pipeline is wired into the NTP widget.
export interface LaunchpadTaskData {
  id: string;
  title: string;
  description: string;
  ctaLabel: string;
  canAutoBrowse: boolean;
}

export interface LaunchpadTaskItemElement {
  $: {
    completeButton: CrIconButtonElement,
    ctaButton: CrButtonElement,
    description: HTMLElement,
    moreActionsButton: CrIconButtonElement,
    taskActions: HTMLElement,
    taskCard: HTMLElement,
    title: HTMLElement,
  };
}

/**
 * Displays a single task card row in the NTP Launchpad widget.
 */
export class LaunchpadTaskItemElement extends CrLitElement {
  static get is() {
    return 'ntp-launchpad-task-item';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      task: {type: Object},
    };
  }

  accessor task: LaunchpadTaskData = {
    id: '',
    title: '',
    description: '',
    ctaLabel: '',
    canAutoBrowse: false,
  };

  protected hasTaskActions_(): boolean {
    return this.task.canAutoBrowse || Boolean(this.task.ctaLabel);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-launchpad-task-item': LaunchpadTaskItemElement;
  }
}

customElements.define(LaunchpadTaskItemElement.is, LaunchpadTaskItemElement);
