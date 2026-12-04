// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';

// <if expr="not is_android">
import {ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
// </if>
import {assert} from 'chrome://resources/js/assert.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {getFaviconUrl} from 'chrome://resources/js/icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {BigBuffer} from 'chrome://resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';

import type {BrowserProxy} from './browser_proxy.js';
import {BrowserProxyImpl} from './browser_proxy.js';
import type {TabItem, WindowGroup} from './glic_tab_picker.mojom-webui.js';
import {getCss} from './glic_tab_picker_app.css.js';
import {getHtml} from './glic_tab_picker_app.html.js';
import {Color} from './tab_group_types.mojom-webui.js';

const TAB_GROUP_COLOR_MAP = new Map<Color, string>([
  [Color.kGrey, 'grey'],
  [Color.kBlue, 'blue'],
  [Color.kRed, 'red'],
  [Color.kYellow, 'yellow'],
  [Color.kGreen, 'green'],
  [Color.kPink, 'pink'],
  [Color.kPurple, 'purple'],
  [Color.kCyan, 'cyan'],
  [Color.kOrange, 'orange'],
]);

export interface WindowSection {
  id: string;
  label: string;
  tabs: TabItem[];
}

export interface GlicTabPickerAppElement {
  $: {
    searchInput: HTMLInputElement,
  };
}

export class GlicTabPickerAppElement extends CrLitElement {
  static get is() {
    return 'glic-tab-picker-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      initialized: {type: Boolean, reflect: true},
      heading_: {type: String},
      privacyNote_: {type: String},
      windows_: {type: Array},
      maxSelectableTabs_: {type: Number},
      searchQuery_: {type: String},
      selectedTabIds_: {type: Object},
      previewTabId_: {type: Number},
      previewThumbnailUrl_: {type: String},
      shareButtonLabel_: {type: String},
      isSubmitting_: {type: Boolean},
      visibleSections_: {type: Array},
      previewedTab_: {type: Object},
    };
  }

  accessor initialized: boolean = false;
  protected accessor heading_: string =
      loadTimeData.getString('defaultHeading');
  protected accessor privacyNote_: string =
      loadTimeData.getString('defaultPrivacyNote');
  private accessor windows_: WindowGroup[] = [];
  private accessor maxSelectableTabs_: number = 0;
  protected accessor searchQuery_: string = '';
  private accessor selectedTabIds_: Set<number> = new Set();
  private accessor previewTabId_: number|null = null;
  protected accessor previewThumbnailUrl_: string = '';
  protected accessor shareButtonLabel_: string =
      loadTimeData.getString('shareLabel');
  protected accessor isSubmitting_: boolean = false;
  protected accessor visibleSections_: WindowSection[] = [];
  protected accessor previewedTab_: TabItem|null = null;

  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();
  private listenerIds_: number[] = [];
  private pendingWindowsUpdate_:
      {windows: WindowGroup[], maxSelectableTabs: number}|null = null;
  private pendingSharedTabsUpdate_:
      {sharedTabIds: number[], maxSelectableTabs: number}|null = null;
  private documentKeydownListener_: ((e: KeyboardEvent) => void)|null = null;
  private userToggledTabIds_: Set<number> = new Set();
  private previewTabUrl_: string = '';
  private lastRequestedShareCount_: number = 0;
  private shareLabelRequestId_: number = 0;

  override connectedCallback() {
    super.connectedCallback();
    // <if expr="not is_android">
    ColorChangeUpdater.forDocument().start();
    // </if>
    FocusOutlineManager.forDocument(document);

    this.documentKeydownListener_ = (e: KeyboardEvent) =>
        this.onDocumentKeydown_(e);
    document.addEventListener('keydown', this.documentKeydownListener_);

    this.loadInitialState_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.documentKeydownListener_) {
      document.removeEventListener('keydown', this.documentKeydownListener_);
      this.documentKeydownListener_ = null;
    }
    this.listenerIds_.forEach(
        id => assert(this.browserProxy_.callbackRouter.removeListener(id)));
    this.listenerIds_ = [];
    this.revokeObjectUrl_(this.previewThumbnailUrl_);
    this.previewThumbnailUrl_ = '';
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('windows_') ||
        changedPrivateProperties.has('searchQuery_')) {
      this.visibleSections_ = this.computeVisibleSections_();
    }
    if (changedPrivateProperties.has('windows_') ||
        changedPrivateProperties.has('previewTabId_')) {
      this.previewedTab_ = this.findTabById_(this.previewTabId_);
    }
    if (changedPrivateProperties.has('selectedTabIds_') &&
        this.selectedTabIds_.size !== this.lastRequestedShareCount_) {
      this.updateShareButtonLabel_(this.selectedTabIds_.size);
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.$.searchInput.focus();
  }

  private attachListeners_() {
    if (this.listenerIds_.length > 0) {
      return;
    }
    this.listenerIds_ = [
      this.browserProxy_.callbackRouter.onWindowsUpdated.addListener(
          (windows: WindowGroup[], maxSelectableTabs: number) =>
              this.onWindowsUpdated_(windows, maxSelectableTabs)),
      this.browserProxy_.callbackRouter.onSharedTabsUpdated.addListener(
          (sharedTabIds: number[], maxSelectableTabs: number) =>
              this.onSharedTabsUpdated_(sharedTabIds, maxSelectableTabs)),
      this.browserProxy_.callbackRouter.onTabThumbnailUpdated.addListener(
          (tabId: number, jpegData: BigBuffer|null) =>
              this.onTabThumbnailUpdated_(tabId, jpegData)),
    ];
  }

  private async loadInitialState_() {
    // Attach listeners before awaiting `getInitialState()`. The handler
    // suppresses `Page` pushes until `GetInitialState()` has been served, so
    // any push arriving on the separate `Page` pipe before this promise
    // resolves is strictly newer than `state` and safe to buffer and replay.
    this.attachListeners_();
    const {state} = await this.browserProxy_.handler.getInitialState();
    if (!this.isConnected) {
      return;
    }
    this.heading_ = state.heading || loadTimeData.getString('defaultHeading');
    document.title = this.heading_;
    this.privacyNote_ =
        state.privacyNote || loadTimeData.getString('defaultPrivacyNote');
    this.windows_ = state.windows;
    this.maxSelectableTabs_ = state.maxSelectableTabs;
    this.userToggledTabIds_ = new Set();

    const initialSelection = new Set<number>();
    for (const win of state.windows) {
      for (const tab of win.tabs) {
        if (tab.initiallyShared &&
            initialSelection.size < this.maxSelectableTabs_) {
          initialSelection.add(tab.tabId);
        }
      }
    }
    this.lastRequestedShareCount_ = initialSelection.size;
    this.shareButtonLabel_ =
        state.shareButtonLabel || loadTimeData.getString('shareLabel');
    this.selectedTabIds_ = initialSelection;
    this.initialized = true;

    if (this.pendingWindowsUpdate_) {
      const update = this.pendingWindowsUpdate_;
      this.pendingWindowsUpdate_ = null;
      this.onWindowsUpdated_(update.windows, update.maxSelectableTabs);
    }
    if (this.pendingSharedTabsUpdate_) {
      const update = this.pendingSharedTabsUpdate_;
      this.pendingSharedTabsUpdate_ = null;
      this.onSharedTabsUpdated_(update.sharedTabIds, update.maxSelectableTabs);
    }
    this.ensureValidPreviewTab_();
  }

  private async updateShareButtonLabel_(count: number) {
    this.lastRequestedShareCount_ = count;
    const requestId = ++this.shareLabelRequestId_;
    if (count === 0) {
      this.shareButtonLabel_ = loadTimeData.getString('shareLabel');
      return;
    }
    const {label} = await this.browserProxy_.handler.getShareButtonLabel(count);
    if (!this.isConnected || requestId !== this.shareLabelRequestId_) {
      return;
    }
    this.shareButtonLabel_ = label;
  }

  private collectValidTabIds_(windows: WindowGroup[]): Set<number> {
    const validIds = new Set<number>();
    for (const win of windows) {
      for (const tab of win.tabs) {
        validIds.add(tab.tabId);
      }
    }
    return validIds;
  }

  private findTabById_(tabId: number|null): TabItem|null {
    if (tabId === null) {
      return null;
    }
    for (const win of this.windows_) {
      for (const tab of win.tabs) {
        if (tab.tabId === tabId) {
          return tab;
        }
      }
    }
    return null;
  }

  private onWindowsUpdated_(windows: WindowGroup[], maxSelectableTabs: number) {
    if (!this.initialized) {
      this.pendingWindowsUpdate_ = {windows, maxSelectableTabs};
      return;
    }
    const activeEl = this.shadowRoot.activeElement as HTMLElement | null;
    const focusedTabId = activeEl?.dataset['tabId'] !== undefined ?
        Number(activeEl.dataset['tabId']) :
        null;

    const prevValidIds = this.collectValidTabIds_(this.windows_);
    this.windows_ = windows;
    this.maxSelectableTabs_ = maxSelectableTabs;

    const validIds = this.collectValidTabIds_(windows);

    const nextSelected = new Set<number>();
    for (const id of this.selectedTabIds_) {
      if (validIds.has(id) && nextSelected.size < this.maxSelectableTabs_) {
        nextSelected.add(id);
      }
    }
    for (const win of windows) {
      for (const tab of win.tabs) {
        if (!prevValidIds.has(tab.tabId) && tab.initiallyShared &&
            !this.userToggledTabIds_.has(tab.tabId) &&
            nextSelected.size < this.maxSelectableTabs_) {
          nextSelected.add(tab.tabId);
        }
      }
    }
    if (nextSelected.size !== this.selectedTabIds_.size ||
        Array.from(nextSelected).some(id => !this.selectedTabIds_.has(id))) {
      this.selectedTabIds_ = nextSelected;
    }

    if (this.previewTabId_ !== null) {
      const updatedPreviewTab = this.findTabById_(this.previewTabId_);
      if (updatedPreviewTab && updatedPreviewTab.url !== this.previewTabUrl_) {
        this.previewTabUrl_ = updatedPreviewTab.url;
        this.setPreviewThumbnailUrl_('');
        this.browserProxy_.handler.setPreviewTab(this.previewTabId_);
      }
    }
    this.ensureValidPreviewTab_();

    if (focusedTabId !== null && !validIds.has(focusedTabId)) {
      this.$.searchInput.focus();
    }
  }

  private onSharedTabsUpdated_(
      sharedTabIds: number[], maxSelectableTabs: number) {
    if (!this.initialized) {
      this.pendingSharedTabsUpdate_ = {sharedTabIds, maxSelectableTabs};
      return;
    }
    this.maxSelectableTabs_ = maxSelectableTabs;
    const validIds = this.collectValidTabIds_(this.windows_);
    const nextSelected = new Set<number>();

    // First preserve any explicit user checkbox toggles that remain valid.
    for (const id of this.userToggledTabIds_) {
      if (validIds.has(id) && this.selectedTabIds_.has(id) &&
          nextSelected.size < this.maxSelectableTabs_) {
        nextSelected.add(id);
      }
    }
    // Then merge background-shared tabs that the user has not explicitly
    // overridden in this dialog session.
    for (const id of sharedTabIds) {
      if (validIds.has(id) && !this.userToggledTabIds_.has(id) &&
          nextSelected.size < this.maxSelectableTabs_) {
        nextSelected.add(id);
      }
    }
    this.selectedTabIds_ = nextSelected;
  }

  private revokeObjectUrl_(url: string) {
    if (url.startsWith('blob:')) {
      URL.revokeObjectURL(url);
    }
  }

  private setPreviewThumbnailUrl_(url: string) {
    if (this.previewThumbnailUrl_ === url) {
      return;
    }
    const previousUrl = this.previewThumbnailUrl_;
    this.previewThumbnailUrl_ = url;
    if (previousUrl.startsWith('blob:')) {
      // Wait for Lit to commit the updated `src` to the DOM before revoking the
      // superseded object URL so an in-flight image decode is not aborted.
      void this.updateComplete.then(() => this.revokeObjectUrl_(previousUrl));
    }
  }

  private bigBufferToJpegObjectUrl_(bigBuffer: BigBuffer|null): string {
    if (!bigBuffer || bigBuffer.invalidBuffer) {
      return '';
    }
    let bytes: Uint8Array<ArrayBuffer>|null = null;
    if (bigBuffer.bytes !== undefined) {
      if (bigBuffer.bytes.length === 0) {
        return '';
      }
      bytes = new Uint8Array(bigBuffer.bytes);
    } else if (bigBuffer.sharedMemory !== undefined) {
      const {bufferHandle, size} = bigBuffer.sharedMemory;
      try {
        if (size === 0) {
          return '';
        }
        const {result, buffer} = bufferHandle.mapBuffer(0, size);
        if (result !== Mojo.RESULT_OK) {
          return '';
        }
        bytes = new Uint8Array(buffer, 0, size).slice();
      } finally {
        bufferHandle.close();
      }
    }
    if (!bytes || bytes.byteLength === 0) {
      return '';
    }
    return URL.createObjectURL(new Blob([bytes], {type: 'image/jpeg'}));
  }

  private onTabThumbnailUpdated_(tabId: number, jpegData: BigBuffer|null) {
    if (tabId !== this.previewTabId_) {
      jpegData?.sharedMemory?.bufferHandle.close();
      return;
    }
    this.setPreviewThumbnailUrl_(this.bigBufferToJpegObjectUrl_(jpegData));
  }

  private matchesSearch_(tab: TabItem): boolean {
    const query = this.searchQuery_.trim().toLowerCase();
    if (!query) {
      return true;
    }
    return tab.title.toLowerCase().includes(query) ||
        tab.domain.toLowerCase().includes(query) ||
        tab.url.toLowerCase().includes(query) ||
        (tab.group?.title.toLowerCase().includes(query) ?? false);
  }

  private computeVisibleSections_(): WindowSection[] {
    const currentWindowTabs: TabItem[] = [];
    const otherWindowTabs: TabItem[] = [];
    for (const win of this.windows_) {
      const target = win.isCurrentWindow ? currentWindowTabs : otherWindowTabs;
      for (const tab of win.tabs) {
        if (this.matchesSearch_(tab)) {
          target.push(tab);
        }
      }
    }

    const sections: WindowSection[] = [];
    if (currentWindowTabs.length > 0) {
      sections.push({
        id: 'currentWindowSection',
        label: loadTimeData.getString('currentWindowLabel'),
        tabs: currentWindowTabs,
      });
    }
    if (otherWindowTabs.length > 0) {
      sections.push({
        id: 'otherWindowsSection',
        label: loadTimeData.getString('otherWindowsLabel'),
        tabs: otherWindowTabs,
      });
    }
    return sections;
  }

  private getAllVisibleTabs_(): TabItem[] {
    const visibleTabs: TabItem[] = [];
    for (const section of this.computeVisibleSections_()) {
      visibleTabs.push(...section.tabs);
    }
    return visibleTabs;
  }

  protected isTabSelected_(tabId: number): boolean {
    return this.selectedTabIds_.has(tabId);
  }

  protected isTabDisabled_(tabId: number): boolean {
    return !this.selectedTabIds_.has(tabId) &&
        this.selectedTabIds_.size >= this.maxSelectableTabs_;
  }

  protected getRowClass_(tabId: number): string {
    const selectedClass = this.selectedTabIds_.has(tabId) ? ' selected' : '';
    const previewedClass = this.previewTabId_ === tabId ? ' previewed' : '';
    const disabledClass = this.isTabDisabled_(tabId) ? ' disabled' : '';
    return `tab-row${selectedClass}${previewedClass}${disabledClass}`;
  }

  protected getEmptyStateText_(): string {
    return loadTimeData.getString(
        this.searchQuery_.trim().length > 0 ? 'emptySearchTitle' :
                                              'emptyTabsTitle');
  }

  protected getPreviewFaviconUrl_(): string {
    return this.previewedTab_ ? this.getFaviconUrl_(this.previewedTab_.url) :
                                '';
  }

  protected getFaviconUrl_(url: string): string {
    return getFaviconUrl(url || 'about:blank', {size: 20, scaleFactor: '2x'});
  }

  protected getGroupDotColor_(color: Color): string {
    const colorName = TAB_GROUP_COLOR_MAP.get(color) ?? 'grey';
    return `var(--tab-group-color-${colorName})`;
  }

  protected onSearchInput_(e: Event) {
    this.searchQuery_ = (e.target as HTMLInputElement).value;
    this.ensureValidPreviewTab_();
  }

  protected onClearSearchClick_() {
    this.searchQuery_ = '';
    this.ensureValidPreviewTab_();
    this.$.searchInput.focus();
  }

  private onDocumentKeydown_(e: KeyboardEvent) {
    if (e.isComposing || e.keyCode === 229 || e.key !== 'Escape') {
      return;
    }
    if (this.searchQuery_.length > 0 &&
        e.composedPath().includes(this.$.searchInput)) {
      e.preventDefault();
      e.stopPropagation();
      this.onClearSearchClick_();
      return;
    }
    e.preventDefault();
    this.onCancelClick_();
  }

  protected onKeydown_(e: KeyboardEvent) {
    if (e.isComposing || e.keyCode === 229) {
      return;
    }
    if (e.key !== 'ArrowDown' && e.key !== 'ArrowUp') {
      return;
    }
    const checkboxes = Array.from(
        this.shadowRoot.querySelectorAll<HTMLInputElement>('.tab-checkbox'));
    const focusables: HTMLElement[] = [this.$.searchInput, ...checkboxes];
    const active = this.shadowRoot.activeElement as HTMLElement | null;
    const currentIndex = active ? focusables.indexOf(active) : -1;
    if (currentIndex === -1) {
      return;
    }
    const delta = e.key === 'ArrowDown' ? 1 : -1;
    const nextIndex =
        Math.min(focusables.length - 1, Math.max(0, currentIndex + delta));
    if (nextIndex === currentIndex) {
      return;
    }
    e.preventDefault();
    focusables[nextIndex]?.focus();
  }

  private getEventTabId_(e: Event): number|null {
    const raw = (e.currentTarget as HTMLElement).dataset['tabId'];
    if (raw === undefined) {
      return null;
    }
    const parsed = Number(raw);
    return Number.isNaN(parsed) ? null : parsed;
  }

  protected onRowClick_(e: Event) {
    const tabId = this.getEventTabId_(e);
    if (tabId === null) {
      return;
    }
    const row = e.currentTarget as HTMLElement;
    row.querySelector<HTMLInputElement>('.tab-checkbox')?.focus();
    this.setPreviewTab_(tabId);
    if (this.isSubmitting_ || this.isTabDisabled_(tabId)) {
      return;
    }
    this.setTabSelected_(tabId, !this.selectedTabIds_.has(tabId));
  }

  protected onCheckboxClick_(e: Event) {
    e.stopPropagation();
    const tabId = this.getEventTabId_(e);
    if (tabId === null) {
      return;
    }
    this.setPreviewTab_(tabId);
    if (this.isSubmitting_ || this.isTabDisabled_(tabId)) {
      e.preventDefault();
    }
  }

  protected onCheckboxChange_(e: Event) {
    const tabId = this.getEventTabId_(e);
    if (tabId === null) {
      return;
    }
    const checkbox = e.target as HTMLInputElement;
    if (this.isSubmitting_ ||
        (checkbox.checked && this.isTabDisabled_(tabId))) {
      checkbox.checked = this.selectedTabIds_.has(tabId);
      return;
    }
    this.setTabSelected_(tabId, checkbox.checked);
    this.setPreviewTab_(tabId);
  }

  protected onRowPointerenter_(e: Event) {
    const tabId = this.getEventTabId_(e);
    if (tabId !== null) {
      this.setPreviewTab_(tabId);
    }
  }

  protected onRowFocusin_(e: Event) {
    const tabId = this.getEventTabId_(e);
    if (tabId !== null) {
      this.setPreviewTab_(tabId);
    }
  }

  protected onCancelClick_() {
    if (this.isSubmitting_) {
      return;
    }
    this.isSubmitting_ = true;
    this.browserProxy_.handler.cancel();
  }

  protected onShareClick_() {
    if (this.isSubmitting_) {
      return;
    }
    this.isSubmitting_ = true;
    this.browserProxy_.handler.confirmSelection(
        Array.from(this.selectedTabIds_));
  }

  private setTabSelected_(tabId: number, selected: boolean) {
    if (this.isSubmitting_) {
      return;
    }
    if (selected && !this.selectedTabIds_.has(tabId) &&
        this.selectedTabIds_.size >= this.maxSelectableTabs_) {
      return;
    }
    this.userToggledTabIds_.add(tabId);
    const next = new Set(this.selectedTabIds_);
    if (selected) {
      next.add(tabId);
    } else {
      next.delete(tabId);
    }
    this.selectedTabIds_ = next;
  }

  private setPreviewTab_(tabId: number|null) {
    if (tabId === null) {
      if (this.previewTabId_ === null) {
        return;
      }
      this.previewTabId_ = null;
      this.previewTabUrl_ = '';
      this.setPreviewThumbnailUrl_('');
      this.browserProxy_.handler.setPreviewTab(null);
      return;
    }
    const tab = this.findTabById_(tabId);
    const url = tab?.url ?? '';
    if (this.previewTabId_ === tabId && this.previewTabUrl_ === url) {
      return;
    }
    this.previewTabId_ = tabId;
    this.previewTabUrl_ = url;
    this.setPreviewThumbnailUrl_('');
    this.browserProxy_.handler.setPreviewTab(tabId);
  }

  private ensureValidPreviewTab_() {
    const visibleTabs = this.getAllVisibleTabs_();
    if (visibleTabs.length === 0) {
      this.setPreviewTab_(null);
      return;
    }
    if (this.previewTabId_ !== null &&
        visibleTabs.some(tab => tab.tabId === this.previewTabId_)) {
      return;
    }
    const preferred =
        visibleTabs.find(tab => this.selectedTabIds_.has(tab.tabId)) ??
        visibleTabs[0]!;
    this.setPreviewTab_(preferred.tabId);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'glic-tab-picker-app': GlicTabPickerAppElement;
  }
}

customElements.define(GlicTabPickerAppElement.is, GlicTabPickerAppElement);
