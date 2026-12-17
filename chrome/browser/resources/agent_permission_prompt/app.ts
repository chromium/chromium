// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';

import {getFaviconForPageURL} from '//resources/js/icon.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import type {OriginEntry, PromptState, TabEntry} from './agent_permission_prompt.mojom-webui.js';
import {Decision, PageCallbackRouter, PageHandlerFactory, PageHandlerRemote} from './agent_permission_prompt.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

export type TabAccessMode = 'read-only'|'actuate';

interface TabSelectionState {
  selected: boolean;
  mode: TabAccessMode;
}

export interface SharedTabItem {
  tabId: number;
  title: string;
  subtitle: string;
  selected: boolean;
  mode: TabAccessMode;
  canActuate: boolean;
  faviconStyle: string;
}

export interface OriginDisplayItem {
  pattern: string;
  label: string;
  tooltip: string;
  selected: boolean;
  faviconStyle: string;
}

export class AgentPermissionPromptAppElement extends CrLitElement {
  static get is() {
    return 'agent-permission-prompt-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      state_: {type: Object},
      tabSelections_: {type: Object},
      originSelections_: {type: Object},
    };
  }

  private accessor state_: PromptState|null = null;
  private accessor tabSelections_: Map<number, TabSelectionState> = new Map();
  private accessor originSelections_: Map<string, boolean> = new Map();

  private handler_: PageHandlerRemote = new PageHandlerRemote();
  private callbackRouter_: PageCallbackRouter = new PageCallbackRouter();
  private listenerId_: number|null = null;
  private resizeObserver_: ResizeObserver|null = null;
  private pendingRafId_: number|null = null;
  private lastRequestId_: bigint = 0n;
  private lastReportedWidth_: number = 0;
  private lastReportedHeight_: number = 0;

  constructor() {
    super();
    PageHandlerFactory.getRemote().createPageHandler(
        this.callbackRouter_.$.bindNewPipeAndPassRemote(),
        this.handler_.$.bindNewPipeAndPassReceiver());
  }

  override connectedCallback() {
    super.connectedCallback();
    this.listenerId_ = this.callbackRouter_.onPromptStateChanged.addListener(
        (state: PromptState) => {
          this.applyPromptState_(state);
        });
    this.handler_.getState().then(({state}) => {
      this.applyPromptState_(state);
    });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.listenerId_ !== null) {
      this.callbackRouter_.removeListener(this.listenerId_);
      this.listenerId_ = null;
    }
    if (this.resizeObserver_) {
      this.resizeObserver_.disconnect();
      this.resizeObserver_ = null;
    }
    if (this.pendingRafId_ !== null) {
      cancelAnimationFrame(this.pendingRafId_);
      this.pendingRafId_ = null;
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    const card = this.shadowRoot.querySelector('.card');
    if (card && typeof ResizeObserver !== 'undefined') {
      this.resizeObserver_ = new ResizeObserver(() => {
        this.scheduleReportPreferredSize_();
      });
      this.resizeObserver_.observe(card);
    }
    this.scheduleReportPreferredSize_();
  }

  protected hasPrompt_(): boolean {
    if (!this.state_) {
      return false;
    }
    return this.state_.readTabs.length > 0 ||
        this.state_.actuateTabs.length > 0 || this.state_.origins.length > 0;
  }

  protected getHeading_(): string {
    const requester =
        this.state_?.requester || loadTimeData.getString('defaultRequester');
    return loadTimeData.getStringF('heading', requester);
  }

  protected hasSharedTabs_(): boolean {
    if (!this.state_) {
      return false;
    }
    return this.state_.readTabs.length > 0 ||
        this.state_.actuateTabs.length > 0;
  }

  protected hasOrigins_(): boolean {
    return !!this.state_ && this.state_.origins.length > 0;
  }

  protected getSharedTabs_(): SharedTabItem[] {
    if (!this.state_) {
      return [];
    }
    const seen = new Set<number>();
    const items: SharedTabItem[] = [];
    const appendEntries =
        (entries: TabEntry[], defaultMode: TabAccessMode,
         canActuate: boolean) => {
          for (const entry of entries) {
            if (seen.has(entry.tabId)) {
              continue;
            }
            seen.add(entry.tabId);
            const selection = this.tabSelections_.get(entry.tabId);
            items.push({
              tabId: entry.tabId,
              title: entry.title,
              subtitle: entry.subtitle,
              selected: selection ? selection.selected : true,
              mode: canActuate && selection ? selection.mode : defaultMode,
              canActuate,
              faviconStyle: entry.url ?
                  getFaviconForPageURL(entry.url, false, '', 24) :
                  '',
            });
          }
        };
    appendEntries(this.state_.actuateTabs, 'actuate', true);
    appendEntries(this.state_.readTabs, 'read-only', false);
    return items;
  }

  protected getOrigins_(): OriginDisplayItem[] {
    if (!this.state_) {
      return [];
    }
    return this.state_.origins.map((entry: OriginEntry) => {
      const selected = this.originSelections_.get(entry.origin) ?? true;
      return {
        pattern: entry.origin,
        label: entry.displayLabel || entry.origin,
        tooltip: entry.origin,
        selected,
        faviconStyle: getFaviconForPageURL(`${entry.origin}/`, false, '', 16),
      };
    });
  }

  protected isDecided_(): boolean {
    return this.state_ !== null && this.state_.lastDecision !== Decision.kNone;
  }

  protected hasAnySelection_(): boolean {
    for (const sel of this.tabSelections_.values()) {
      if (sel.selected) {
        return true;
      }
    }
    for (const selected of this.originSelections_.values()) {
      if (selected) {
        return true;
      }
    }
    return false;
  }

  protected getDecisionClass_(): string {
    if (this.state_?.lastDecision === Decision.kAllowed) {
      return 'allowed';
    }
    if (this.state_?.lastDecision === Decision.kDenied) {
      return 'denied';
    }
    return '';
  }

  protected getDecisionLabel_(): string {
    if (this.state_?.lastDecision === Decision.kAllowed) {
      return loadTimeData.getString('allowed');
    }
    if (this.state_?.lastDecision === Decision.kDenied) {
      return loadTimeData.getString('denied');
    }
    return '';
  }

  protected onTabCheckboxChange_(e: Event) {
    if (this.isDecided_()) {
      return;
    }
    const input = e.currentTarget as HTMLInputElement;
    const tabId = Number(input.dataset['tabId']);
    if (Number.isNaN(tabId)) {
      return;
    }
    const next = new Map(this.tabSelections_);
    const current = next.get(tabId);
    next.set(tabId, {
      selected: input.checked,
      mode: current ? current.mode : 'read-only',
    });
    this.tabSelections_ = next;
  }

  protected onTabModeChange_(e: Event) {
    if (this.isDecided_()) {
      return;
    }
    const select = e.currentTarget as HTMLSelectElement;
    const tabId = Number(select.dataset['tabId']);
    if (Number.isNaN(tabId)) {
      return;
    }
    const canActuate =
        this.state_?.actuateTabs.some(entry => entry.tabId === tabId) ?? false;
    const mode: TabAccessMode =
        canActuate && select.value === 'actuate' ? 'actuate' : 'read-only';
    const next = new Map(this.tabSelections_);
    const current = next.get(tabId);
    next.set(tabId, {
      selected: current ? current.selected : true,
      mode,
    });
    this.tabSelections_ = next;
  }

  protected onOriginChipClick_(e: Event) {
    if (this.isDecided_()) {
      return;
    }
    const button = e.currentTarget as HTMLButtonElement;
    const pattern = button.dataset['origin'];
    if (!pattern) {
      return;
    }
    const next = new Map(this.originSelections_);
    const current = next.get(pattern) ?? true;
    next.set(pattern, !current);
    this.originSelections_ = next;
  }

  protected onAllowClick_() {
    if (!this.state_ || this.isDecided_() || !this.hasAnySelection_()) {
      return;
    }
    const readTabIds: number[] = [];
    const actuateTabIds: number[] = [];
    for (const tab of this.getSharedTabs_()) {
      if (!tab.selected) {
        continue;
      }
      if (tab.mode === 'actuate') {
        actuateTabIds.push(tab.tabId);
      } else {
        readTabIds.push(tab.tabId);
      }
    }
    const origins: string[] = [];
    for (const origin of this.getOrigins_()) {
      if (origin.selected) {
        origins.push(origin.pattern);
      }
    }
    this.handler_.approve(
        this.state_.requestId, {readTabIds, actuateTabIds, origins});
  }

  protected onDenyClick_() {
    if (!this.state_ || this.isDecided_()) {
      return;
    }
    this.handler_.deny(this.state_.requestId);
  }

  private applyPromptState_(state: PromptState) {
    if (state.requestId < this.lastRequestId_) {
      return;
    }
    if (state.requestId === this.lastRequestId_ && this.isDecided_() &&
        state.lastDecision === Decision.kNone) {
      return;
    }
    const isNewRequest = state.requestId !== this.lastRequestId_;
    this.lastRequestId_ = state.requestId;

    const nextTabs = new Map<number, TabSelectionState>();
    for (const entry of state.actuateTabs) {
      nextTabs.set(
          entry.tabId,
          (!isNewRequest ? this.tabSelections_.get(entry.tabId) : undefined) ??
              {selected: true, mode: 'actuate'});
    }
    for (const entry of state.readTabs) {
      if (!nextTabs.has(entry.tabId)) {
        nextTabs.set(
            entry.tabId,
            (!isNewRequest ? this.tabSelections_.get(entry.tabId) :
                             undefined) ??
                {selected: true, mode: 'read-only'});
      }
    }

    const nextOrigins = new Map<string, boolean>();
    for (const entry of state.origins) {
      nextOrigins.set(
          entry.origin,
          (!isNewRequest ? this.originSelections_.get(entry.origin) :
                           undefined) ??
              true);
    }

    this.state_ = state;
    this.tabSelections_ = nextTabs;
    this.originSelections_ = nextOrigins;
    this.scheduleReportPreferredSize_();
  }

  private scheduleReportPreferredSize_() {
    if (!this.state_) {
      return;
    }
    this.updateComplete.then(() => {
      if (!this.isConnected || this.pendingRafId_ !== null) {
        return;
      }
      this.pendingRafId_ = requestAnimationFrame(() => {
        this.pendingRafId_ = null;
        if (!this.isConnected) {
          return;
        }
        const card = this.shadowRoot.querySelector('.card');
        if (!card) {
          return;
        }
        const rect = card.getBoundingClientRect();
        const width = Math.ceil(rect.width);
        const height = Math.ceil(rect.height);
        if (width > 0 && height > 0 &&
            (width !== this.lastReportedWidth_ ||
             height !== this.lastReportedHeight_)) {
          this.lastReportedWidth_ = width;
          this.lastReportedHeight_ = height;
          this.handler_.setPreferredSize({width, height});
        }
      });
    });
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'agent-permission-prompt-app': AgentPermissionPromptAppElement;
  }
}

customElements.define(
    AgentPermissionPromptAppElement.is, AgentPermissionPromptAppElement);
