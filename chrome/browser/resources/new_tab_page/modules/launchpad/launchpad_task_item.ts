// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import './icons.html.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {TaskStatus} from '../../launchpad_types.mojom-webui.js';
import type {LaunchpadTask, SourceReference} from '../../launchpad_types.mojom-webui.js';

import {getCss} from './launchpad_task_item.css.js';
import {getHtml} from './launchpad_task_item.html.js';

// Only web pages are openable, matching the browser-side filter in
// `LaunchpadPageHandler::OpenUrlsInTabGroup()`.
function isWebUrl(url: string): boolean {
  if (!url) {
    return false;
  }
  try {
    const {protocol} = new URL(url);
    return protocol === 'https:' || protocol === 'http:';
  } catch {
    return false;
  }
}

function extractReferenceUrls(references: SourceReference[]): string[] {
  const urls: string[] = [];
  for (const ref of references) {
    let url = '';
    if (ref.gmail) {
      url = ref.gmail.messageUrl;
    } else if (ref.chromeHistoryEntry) {
      url = ref.chromeHistoryEntry.url;
    }
    if (isWebUrl(url)) {
      urls.push(url);
    }
  }
  return urls;
}

function canActOnWeb(): boolean {
  return loadTimeData.valueExists('launchpadCanActOnWeb') &&
      loadTimeData.getBoolean('launchpadCanActOnWeb');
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
      ctaLabel_: {type: String},
      showAgentActuation_: {type: Boolean},
    };
  }

  accessor task: LaunchpadTask = {
    id: '',
    title: '',
    description: '',
    status: TaskStatus.kActive,
    score: 0,
    sourceReferences: [],
    actions: [],
  };
  protected accessor ctaLabel_: string = '';
  protected accessor showAgentActuation_: boolean = false;

  // Recomputes derived action button state before rendering whenever `task`
  // changes, avoiding an extra update cycle.
  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('task')) {
      this.updateActions_();
    }
  }

  protected hasTaskActions_(): boolean {
    return Boolean(this.showAgentActuation_ || this.ctaLabel_);
  }

  // Parses the task's primary structured action (`task.actions[0]`) into the
  // CTA pill label and whether to show the agent actuation button. Only valid
  // HTTP(S) targets are accepted:
  // - `humanAction`: shows the CTA pill.
  // - `viewReferencesAction`: filters references to HTTP(S) URLs and shows
  //   the CTA pill when at least one valid URL exists.
  // - `browserTaskAction`: requires both an HTTP(S) URL and a non-empty
  //   prompt; shows the CTA pill and, when `canActOnWeb()` is true, also
  //   shows the agent actuation button.
  // Invalid or missing actions clear both fields so `#taskActions` is hidden.
  private updateActions_() {
    let ctaLabel = '';
    let showAgentActuation = false;

    // The server emits at most one action per task, so only inspect the first
    // entry.
    // TODO(b/585642638): Localize fallback CTA button labels once UX copy is
    // finalized.
    const action = this.task?.actions?.[0];
    if (action) {
      const label = action.label.trim();
      if (action.payload.humanAction) {
        if (isWebUrl(action.payload.humanAction.targetUrl)) {
          ctaLabel = label || 'Open tab';
        }
      } else if (action.payload.viewReferencesAction) {
        const urls = extractReferenceUrls(
            action.payload.viewReferencesAction.references);
        if (urls.length > 0) {
          ctaLabel = label || (urls.length === 1 ? 'Open tab' : 'Open tabs');
        }
      } else if (action.payload.browserTaskAction) {
        const url = action.payload.browserTaskAction.targetUrl;
        const prompt = action.payload.browserTaskAction.actionPrompt.trim();
        if (isWebUrl(url) && prompt) {
          ctaLabel = label || 'Open tab';
          showAgentActuation = canActOnWeb();
        }
      }
    }

    this.ctaLabel_ = ctaLabel;
    this.showAgentActuation_ = showAgentActuation;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-launchpad-task-item': LaunchpadTaskItemElement;
  }
}

customElements.define(LaunchpadTaskItemElement.is, LaunchpadTaskItemElement);
