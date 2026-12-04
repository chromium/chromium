// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../module_header.js';
import './launchpad_task_list.js';

import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import type {LaunchpadTask} from '../../launchpad_types.mojom-webui.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import type {LaunchpadTaskListElement} from './launchpad_task_list.js';
import {getCss} from './launchpad_widget.css.js';
import {getHtml} from './launchpad_widget.html.js';

export interface LaunchpadWidgetElement {
  $: {
    emptyStateCard: HTMLElement,
    emptyStateDescription: HTMLElement,
    emptyStateTitle: HTMLElement,
    generatingCard: HTMLElement,
    generatingDescription: HTMLElement,
    generatingTitle: HTMLElement,
    greeting: HTMLElement,
    headerActions: HTMLElement,
    moduleHeader: ModuleHeaderElement,
    refreshButton: CrIconButtonElement,
    refreshSpinner: HTMLElement,
    refreshingStatus: HTMLElement,
    refreshingText: HTMLElement,
    taskList: LaunchpadTaskListElement,
    updatedText: HTMLElement,
  };
}

const LaunchpadWidgetElementBase = I18nMixinLit(CrLitElement);

/**
 * The Launchpad widget, which helps users stay on top of their tasks on the
 * New Tab Page.
 */
export class LaunchpadWidgetElement extends LaunchpadWidgetElementBase {
  static get is() {
    return 'ntp-launchpad-widget';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isRefreshing: {type: Boolean},
      isRunningInitialGeneration: {type: Boolean},
      lastUpdatedText: {type: String},
      tasks: {type: Array},
      userName: {type: String},
    };
  }

  // TODO(b/585642152): Populate tasks, loading state, timestamps, and user
  // name from Launchpad Mojom once wired.
  /**
   * Whether an in-place refresh (e.g. manual refresh or background cache
   * reload) is in progress. Shows a compact spinner in the header while
   * keeping the current greeting and task list or empty state visible.
   */
  accessor isRefreshing: boolean = false;
  /**
   * Whether initial or cold-cache task generation is in progress (e.g. right
   * after setup or before any cached tasks exist). Replaces the header
   * actions, greeting, and body with the full-card shimmer state.
   */
  accessor isRunningInitialGeneration: boolean = false;
  accessor lastUpdatedText: string = '';
  accessor tasks: LaunchpadTask[] = [];
  accessor userName: string = '';

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (!this.isConnected) {
      return;
    }
    // TODO(b/585642638): Localize status announcements once UX copy is
    // finalized.
    if (changedProperties.has('isRunningInitialGeneration') &&
        this.isRunningInitialGeneration) {
      getAnnouncerInstance().announce('Generating your to-dos…');
    } else if (
        changedProperties.has('isRefreshing') && this.isRefreshing &&
        !this.isRunningInitialGeneration) {
      getAnnouncerInstance().announce('Refreshing to-dos');
    }
  }

  protected getDisplayUserName_(): string {
    return this.userName.trim();
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'modulesLaunchpadTitle'),
      },
    ];
  }

  // TODO(b/585642638): Localize to-do count string via PluralStringProxy once
  // UX copy is finalized.
  // TODO(b/585642152): Use total pending count from Mojom if visible tasks are
  // capped in the NTP widget.
  protected getTodoCountText_(): string {
    return this.tasks.length === 1 ? '1 to-do' : `${this.tasks.length} to-dos`;
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n(
          'disableModuleToastMessage', this.i18n('modulesLaunchpadTitle')),
    });
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-launchpad-widget': LaunchpadWidgetElement;
  }
}

customElements.define(LaunchpadWidgetElement.is, LaunchpadWidgetElement);

function createLaunchpadElement(): Promise<LaunchpadWidgetElement|null> {
  return Promise.resolve(document.createElement('ntp-launchpad-widget'));
}

export const launchpadDescriptor: ModuleDescriptor =
    new ModuleDescriptor(/*id=*/ 'launchpad', createLaunchpadElement);
