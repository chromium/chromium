// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_menu_selector/cr_menu_selector.js';
import '//resources/cr_elements/cr_toggle/cr_toggle.js';
import '//resources/cr_elements/icons.html.js';
import '/strings.m.js';
import './icons.html.js';
import './memory_banks/memory_banks.js';
import './project_resume/project_resume.js';
import './record_replay/record_replay.js';
import './record_replay/record_replay_side_panel.js';
import './smart_search/smart_search.js';
import './tab_groups/tab_groups.js';
// <if expr="not is_android">
import './taskbox/ai_taskbox.js';
// </if>
import './topics/topics_view.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {getTrustedHTML} from '//resources/js/static_types.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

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

export type ViewType = 'launchpad'|'memory-banks'|'tab-groups'|'topics'|
    'jumpstart'|'record-replay'|'project-resume';

const VALID_VIEWS: Set<ViewType> = new Set([
  'launchpad',
  'memory-banks',
  'tab-groups',
  'topics',
  'jumpstart',
  'record-replay',
  'project-resume',
]);
const STORAGE_KEY = 'context_hub_current_view';
const RECORD_REPLAY_SIDE_PANEL_HTML =
    getTrustedHTML`<record-replay-side-panel></record-replay-side-panel>`;

function isLaunchpadEnabled(): boolean {
  return loadTimeData.valueExists('kLaunchpad') &&
      loadTimeData.getBoolean('kLaunchpad');
}

function isSidePanelMode(): boolean {
  return new URLSearchParams(window.location.search).get('side_panel') === '1';
}

function isProjectResumeEnabled(): boolean {
  return loadTimeData.valueExists('kProjectResume') &&
      loadTimeData.getBoolean('kProjectResume');
}

function normalizeView(view: string|null): ViewType|null {
  // Backwards compatibility for old view names.
  if (view === 'ai-taskbox') {
    view = 'launchpad';
  }
  if (view === 'smart-search') {
    return 'jumpstart';
  }
  if (view === 'memory-bank-chat') {
    return 'memory-banks';
  }
  if (view === 'launchpad' && !isLaunchpadEnabled()) {
    return null;
  }
  if (view === 'project-resume' && !isProjectResumeEnabled()) {
    return null;
  }
  if (view && VALID_VIEWS.has(view as ViewType)) {
    return view as ViewType;
  }
  return null;
}

// Page refresh should restore the current view.
function getInitialView(isSidePanel: boolean): ViewType {
  if (isSidePanel) {
    return 'record-replay';
  }
  const hashView = normalizeView(window.location.hash.slice(1));
  if (hashView) {
    return hashView;
  }
  const storedView = normalizeView(localStorage.getItem(STORAGE_KEY));
  if (storedView) {
    return storedView;
  }
  return isLaunchpadEnabled() ? 'launchpad' : 'memory-banks';
}

export class ContextHubAppElement extends CrLitElement {
  static get is() {
    return 'context-hub-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      currentView_: {type: String},
      feedbackModeEnabled_: {type: Boolean},
    };
  }

  protected accessor currentView_: ViewType = getInitialView(isSidePanelMode());
  protected accessor feedbackModeEnabled_: boolean = true;

  protected readonly isSidePanel_: boolean = isSidePanelMode();
  protected readonly launchpadEnabled_: boolean = isLaunchpadEnabled();
  protected readonly projectResumeEnabled_: boolean = isProjectResumeEnabled();
  private readonly generalFeedbackFormUrl_: string =
      loadTimeData.valueExists('kGeneralFeedbackFormUrl') ?
      loadTimeData.getString('kGeneralFeedbackFormUrl').trim() :
      '';

  override connectedCallback() {
    super.connectedCallback();
    if (!this.isSidePanel_) {
      window.addEventListener('hashchange', this.onHashChange_);
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (!this.isSidePanel_) {
      window.removeEventListener('hashchange', this.onHashChange_);
    }
  }

  private onHashChange_ = () => {
    const hash = normalizeView(window.location.hash.slice(1));
    if (hash && this.currentView_ !== hash) {
      this.currentView_ = hash;
    }
  };

  protected onSelectedChanged_(e: CustomEvent<{value: ViewType}>) {
    if (this.currentView_ === e.detail.value) {
      return;
    }
    this.currentView_ = e.detail.value;
    window.location.hash = this.currentView_;
    localStorage.setItem(STORAGE_KEY, this.currentView_);
  }

  protected onSelectorClick_(e: MouseEvent) {
    e.preventDefault();
  }

  protected onFeedbackModeToggleChange_(e: CustomEvent<boolean>) {
    this.feedbackModeEnabled_ = e.detail;
  }

  protected hasGeneralFeedbackFormUrl_(): boolean {
    return isWebUrl(this.generalFeedbackFormUrl_);
  }

  protected onGiveFeedbackClick_() {
    if (!this.hasGeneralFeedbackFormUrl_()) {
      return;
    }
    window.open(this.generalFeedbackFormUrl_, '_blank');
  }

  protected getCurrentViewElement_() {
    switch (this.currentView_) {
      case 'project-resume':
        return getTrustedHTML`<project-resume></project-resume>`;
      case 'memory-banks':
        return getTrustedHTML`<memory-banks></memory-banks>`;
      case 'tab-groups':
        return getTrustedHTML`<tab-groups></tab-groups>`;
      case 'topics':
        return getTrustedHTML`<topics-view></topics-view>`;
      case 'jumpstart':
        return getTrustedHTML`<smart-search></smart-search>`;
      case 'record-replay':
        return this.isSidePanel_ ?
            RECORD_REPLAY_SIDE_PANEL_HTML :
            getTrustedHTML`<record-replay></record-replay>`;
      default:
        return '';
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'context-hub-app': ContextHubAppElement;
  }
}

customElements.define(ContextHubAppElement.is, ContextHubAppElement);
