// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';
import 'chrome://resources/cr_components/composebox/composebox_tab_favicon.js';
import 'chrome://resources/cr_components/composebox/icons.html.js';
import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';

import type {SmartTabSharingState} from 'chrome://contextual-tasks/contextual_tasks.mojom-webui.js';
import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import {recordEnumerationValue, recordSingleTabMenuItemAction, recordTabPickerTabSelected, SingleTabMenuItemAction, SmartTabSharingSurface, TabPickerSurface} from 'chrome://resources/cr_components/composebox/common.js';
import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';

import {applyDebugUiBorders} from './debug_ui_borders.js';
import {getCss} from './tab_picker_app.css.js';
import {getHtml} from './tab_picker_app.html.js';
import {TabPickerBrowserProxyImpl} from './tab_picker_browser_proxy.js';
import type {TabPickerBrowserProxy} from './tab_picker_browser_proxy.js';

const CLOSE_MENU_DELAY_MS = 50;
const ALLOWED_FONTS =
    new Set(['google_sans', 'google_sans_flex', 'arial', 'roboto']);

export interface TabPickerAppElement {
  $: {
    shareTabsTrigger: HTMLButtonElement,
    tabMenu: CrActionMenuElement,
  };
}

// LINT.IfChange(ContextualTasksTabPickerUnboundedPresentationResult)
export enum TabPickerUnboundedPresentationResult {
  SHOWN_UNBOUNDED = 0,
  FALLBACK_API_UNSUPPORTED = 1,
  SHOW_UNBOUNDED_ELEMENT_FAILED = 2,
  MAX_VALUE = 3,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksTabPickerUnboundedPresentationResult)

const TabPickerAppElementBase = I18nMixinLit(CrLitElement);

export class TabPickerAppElement extends TabPickerAppElementBase {
  static get is() {
    return 'tab-picker-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      tabSuggestions: {type: Array},
      selectedTabs: {type: Array},
      submittedTabIds: {type: Object},
      tabMenuOpen: {type: Boolean},
      recentTabId: {type: Number},
      smartTabSharingActive: {type: Boolean},
      smartTabSharingVisible: {type: Boolean},
      sharingTabsText_: {type: String},
      singleTabIndex_: {type: Number},
      singleTab_: {type: Object},
      useUnbounded: {
        type: Boolean,
        reflect: true,
      },
      darkMode: {
        type: Boolean,
        reflect: true,
      },
      font: {
        type: String,
        reflect: true,
      },
      inputState: {type: Object},
      // Set through the `dogfood-feedback-enabled` attribute by
      // tab_picker.html.
      dogfoodFeedbackEnabled: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor tabSuggestions: TabInfo[] = [];
  accessor selectedTabs: TabInfo[] = [];
  accessor submittedTabIds: Set<number> = new Set();
  accessor tabMenuOpen: boolean = false;
  accessor recentTabId: number|null = null;
  accessor smartTabSharingActive: boolean = false;
  accessor smartTabSharingVisible: boolean = false;
  accessor useUnbounded: boolean = true;
  accessor darkMode: boolean = false;
  accessor font: string = '';
  accessor inputState: InputState|null = null;
  accessor dogfoodFeedbackEnabled: boolean = false;

  protected accessor sharingTabsText_: string = '';
  protected accessor singleTabIndex_: number = -1;
  protected accessor singleTab_: TabInfo|null = null;

  protected readonly showContextMenuHeaders_: boolean =
      loadTimeData.getBoolean('ShowContextMenuHeaders');
  protected readonly tabsHeaderEnabled_: boolean =
      loadTimeData.getBoolean('composeboxTabsHeaderEnabled');
  private singleTabMenuItemEnabled_: boolean =
      this.isSingleTabMenuItemEnabled_();
  private resizeObserver_: ResizeObserver|null = null;
  private closeTimer_: number|null = null;
  private pointerDownOnTrigger_: boolean = false;
  private shouldOpenMenu_: boolean = false;
  // Tracks the latest open request so an in-flight async fetch does not open
  // the menu after the pointer leaves the trigger or the menu is closed.
  private openMenuRequestId_: number = 0;
  // Tracks the latest suggestions fetch so out-of-order getRecentTabs()
  // responses do not overwrite newer suggestions.
  private fetchSuggestionsRequestId_: number = 0;
  // Tracks the latest input state version so a late getInputState() pull
  // cannot overwrite pushed state or apply across disconnect/reconnect.
  private inputStateVersion_: number = 0;
  private extensionListenerIds_: number[] = [];
  private searchboxListenerIds_: number[] = [];
  private stopObservingDebugUiBorders_: (() => void)|null = null;
  private browserProxy_: TabPickerBrowserProxy =
      TabPickerBrowserProxyImpl.getInstance();
  // Caches the pending setUnbounded() call initiated in firstUpdated() so that
  // openTabMenu_() can await it if triggered before initial Lit rendering
  // completes.
  private unboundedInitPromise_: Promise<boolean>|null = null;
  private menuOpenStartTime_: number|null = null;
  private wasSmartTabSharingOptionShown_: boolean = false;
  // Flyout favicon requests deferred while `#tabMenu` is closed so hidden rows
  // do not issue eager IPCs on initial mount.
  private deferredFlyoutFaviconLoads_: Map<number, (url?: string) => void> =
      new Map();
  // Deduplicates concurrent in-flight `waitForTabFaviconLoad` requests by
  // `(tabId, url)` so same-tab navigations do not reuse a stale IPC.
  private pendingFaviconLoads_: Map<string, Promise<string|undefined>> =
      new Map();

  override connectedCallback() {
    super.connectedCallback();
    this.setFocusOutlineVisible_(false);
    this.darkMode = this.isDarkModeEnabled_();
    this.font = this.getFontParam_();
    this.singleTabMenuItemEnabled_ = this.isSingleTabMenuItemEnabled_();
    this.resizeObserver_ = new ResizeObserver(() => {
      try {
        window.requestResize?.();
      } catch {
        // Ignore NotAllowedError when loaded outside a responsive iframe (e.g.,
        // when opening the extension page directly via chrome-extension://).
      }
    });
    this.resizeObserver_.observe(this);
    this.updateSharingTabsText_();
    this.fetchTabSuggestions_(/*recordInitialLoadLatency=*/ true);
    this.fetchSmartTabSharingState_();

    const callbackRouter =
        ExtensionBrowserProxyImpl.getInstance().callbackRouter;
    const searchboxCallbackRouter =
        this.browserProxy_.getSearchboxCallbackRouter();

    const inputStateVersion = ++this.inputStateVersion_;
    this.browserProxy_.getInputState()
        .then(({state}) => {
          if (this.isConnected &&
              inputStateVersion === this.inputStateVersion_ &&
              this.inputState === null) {
            this.inputState = state;
          }
        })
        .catch(() => {});

    this.searchboxListenerIds_.push(
        searchboxCallbackRouter.onInputStateChanged.addListener(
            (state: InputState) => {
              ++this.inputStateVersion_;
              this.inputState = state;
            }));
    this.extensionListenerIds_.push(
        callbackRouter.onTabContextUpdated.addListener(
            this.onTabContextUpdated_.bind(this)));
    this.stopObservingDebugUiBorders_ = applyDebugUiBorders();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    ++this.openMenuRequestId_;
    ++this.fetchSuggestionsRequestId_;
    ++this.inputStateVersion_;
    this.cancelCloseTimer_();
    this.deferredFlyoutFaviconLoads_.clear();
    this.pendingFaviconLoads_.clear();
    this.inputState = null;
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    const callbackRouter =
        ExtensionBrowserProxyImpl.getInstance().callbackRouter;
    for (const id of this.extensionListenerIds_) {
      callbackRouter.removeListener(id);
    }
    this.extensionListenerIds_ = [];
    const searchboxCallbackRouter =
        this.browserProxy_.getSearchboxCallbackRouter();
    for (const id of this.searchboxListenerIds_) {
      searchboxCallbackRouter.removeListener(id);
    }
    this.searchboxListenerIds_ = [];
    this.stopObservingDebugUiBorders_?.();
    this.stopObservingDebugUiBorders_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('tabSuggestions') ||
        changedProperties.has('recentTabId')) {
      this.singleTabIndex_ = this.computeSingleTabIndex_();
      this.singleTab_ = this.singleTabIndex_ === -1 ?
          null :
          this.tabSuggestions[this.singleTabIndex_]!;
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.$.tabMenu.addEventListener(
        'keydown', this.onMenuKeydown_.bind(this), true);
    this.recordLatencyMetric_(
        'ContextualTasks.TabPicker.IframeRenderLatencyMs',
        Math.round(performance.now()));
    this.initializeUnboundedMenu_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('selectedTabs')) {
      this.updateSharingTabsText_();
    }

    if (changedProperties.has('useUnbounded')) {
      this.unboundedInitPromise_ = null;
      this.initializeUnboundedMenu_();
    }

    if (changedProperties.has('tabMenuOpen') && this.tabMenuOpen) {
      this.flushDeferredFlyoutFaviconLoads_();
    }

    const isSmartTabSharingOptionVisibleDirectly =
        this.smartTabSharingVisible && this.smartTabSharingActive;
    const isSmartTabSharingOptionVisibleInFlyout =
        this.tabMenuOpen && this.smartTabSharingVisible;
    if ((isSmartTabSharingOptionVisibleDirectly ||
         isSmartTabSharingOptionVisibleInFlyout) &&
        !this.wasSmartTabSharingOptionShown_) {
      recordEnumerationValue(
          'ContextualSearch.SmartTabSharing.MenuOptionShown',
          SmartTabSharingSurface.CONTEXTUAL_SEARCHBOX,
          SmartTabSharingSurface.MAX_VALUE + 1);
      this.wasSmartTabSharingOptionShown_ = true;
    }
  }

  private async onTabContextUpdated_(
      tabs: TabInfo[], submittedTabIds: number[],
      smartTabSharingState: SmartTabSharingState) {
    this.selectedTabs = tabs;
    this.submittedTabIds = new Set(submittedTabIds);
    this.smartTabSharingActive = smartTabSharingState.active;
    this.smartTabSharingVisible = smartTabSharingState.visible;
    if (this.isStsActiveRow_()) {
      this.shouldOpenMenu_ = false;
      ++this.openMenuRequestId_;
      if (this.$.tabMenu.open) {
        this.$.tabMenu.close();
      }
    } else if (this.$.tabMenu.open || this.singleTabMenuItemEnabled_) {
      // Also refresh while the single tab menu item is enabled, so it tracks
      // the current recent tab even when #tabMenu is closed.
      await this.fetchTabSuggestions_();
      if (this.isConnected && !this.hasTabSuggestions_ &&
          !this.smartTabSharingVisible && this.$.tabMenu.open) {
        this.$.tabMenu.close();
      }
    }
  }

  private initializeUnboundedMenu_(): Promise<boolean> {
    if (!this.isUnboundedMenuEnabled_()) {
      return Promise.resolve(false);
    }
    if (!this.unboundedInitPromise_) {
      const promise = this.$.tabMenu.setUnbounded().finally(() => {
        if (this.unboundedInitPromise_ === promise) {
          this.unboundedInitPromise_ = null;
        }
      });
      this.unboundedInitPromise_ = promise;
    }
    return this.unboundedInitPromise_;
  }

  private async fetchTabSuggestions_(
      recordInitialLoadLatency: boolean = false) {
    const requestId = ++this.fetchSuggestionsRequestId_;
    try {
      const {tabs} = await this.browserProxy_.getRecentTabs();
      if (requestId !== this.fetchSuggestionsRequestId_ || !this.isConnected) {
        return;
      }
      this.tabSuggestions = tabs || [];
      this.recentTabId =
          this.tabSuggestions.find(t => t.recentTab)?.tabId ?? null;
      if (recordInitialLoadLatency) {
        await this.updateComplete;
        this.recordLatencyMetric_(
            'ContextualTasks.TabPicker.SuggestionsLoadLatencyMs',
            Math.round(performance.now()));
      }
    } catch {
      // Standalone or test environment without proxy implementation.
    }
  }

  private async fetchSmartTabSharingState_() {
    try {
      const {active} = await this.browserProxy_.getSmartTabSharingActive();
      if (active) {
        this.smartTabSharingActive = true;
        if (this.isStsActiveRow_()) {
          this.shouldOpenMenu_ = false;
          ++this.openMenuRequestId_;
          if (this.$.tabMenu.open) {
            this.$.tabMenu.close();
          }
        }
      }
    } catch {
      // Standalone or test environment without proxy implementation.
    }
  }

  protected getShareOpenTabsText_(): string {
    const hasI18n = loadTimeData.isInitialized();
    return (hasI18n && this.i18nExists('stsMegaplusShareRelevantOpenTabs') &&
            this.i18n('stsMegaplusShareRelevantOpenTabs')) ||
        'Share open tabs';
  }

  protected getAutomaticallyAddTabsHeader_(): string {
    const hasI18n = loadTimeData.isInitialized();
    return (hasI18n &&
            this.i18nExists('stsMegaplusAutomaticallyAddTabsHeader') &&
            this.i18n('stsMegaplusAutomaticallyAddTabsHeader')) ||
        'Automatically add tabs';
  }

  protected getManuallyAddTabsHeader_(): string {
    const hasI18n = loadTimeData.isInitialized();
    return (hasI18n && this.i18nExists('stsMegaplusManuallyAddTabsHeader') &&
            this.i18n('stsMegaplusManuallyAddTabsHeader')) ||
        'Manually add tabs';
  }

  protected isStsActiveRow_(): boolean {
    return this.smartTabSharingVisible && this.smartTabSharingActive;
  }

  private isUnboundedMenuEnabled_(): boolean {
    return this.useUnbounded;
  }

  private isDarkModeEnabled_(): boolean {
    const params = new URLSearchParams(window.location.search);
    return params.get('cs') === '1';
  }

  private getFontParam_(): string {
    const param = new URLSearchParams(window.location.search).get('font');
    return param && ALLOWED_FONTS.has(param) ? param : '';
  }

  private get hasTabSuggestions_(): boolean {
    return this.tabSuggestions.length > 0;
  }

  private updateSharingTabsText_() {
    const count = this.selectedTabs.length;
    if (count === 0) {
      const hasI18n = loadTimeData.isInitialized();
      this.sharingTabsText_ =
          (hasI18n && this.i18nExists('shareTabs') && this.i18n('shareTabs')) ||
          (hasI18n && this.i18nExists('addTabs') && this.i18n('addTabs')) ||
          'Add tabs';
      return;
    }

    this.browserProxy_.getPluralString('sharingTabs', count)
        .then((s: string) => {
          this.sharingTabsText_ = s;
        })
        .catch(() => {
          this.sharingTabsText_ =
              count === 1 ? 'Sharing 1 tab' : `Sharing ${count} tabs`;
        });
  }

  protected isTabSelected_(tab: TabInfo): boolean {
    return this.selectedTabs.some(t => t.tabId === tab.tabId);
  }

  protected isTabSubmitted_(tab: TabInfo): boolean {
    if (!this.submittedTabIds.has(tab.tabId)) {
      return false;
    }
    const selected = this.selectedTabs.find(t => t.tabId === tab.tabId);
    return !selected || selected.url === tab.url;
  }

  protected isTabDisabled_(tab: TabInfo): boolean {
    if (this.smartTabSharingActive) {
      return true;
    }
    if (this.isTabSelected_(tab)) {
      return false;
    }

    // If browser tab input type is disabled, all unselected tabs are disabled.
    if (this.inputState?.disabledInputTypes.includes(InputType.kBrowserTab)) {
      return true;
    }

    // UI-side check in case the browser process input state model has not yet
    // updated its limits. InputStateModel disables the browser tab input type
    // when over the maximum attached tabs.
    if (this.inputState && this.inputState.maxTotalInputs > 0) {
      return this.selectedTabs.length >= this.inputState.maxTotalInputs;
    }

    return false;
  }

  private isSingleTabMenuItemEnabled_(): boolean {
    return loadTimeData.isInitialized() &&
        loadTimeData.valueExists('contextualTasksSingleTabMenuItemEnabled') &&
        loadTimeData.getBoolean('contextualTasksSingleTabMenuItemEnabled');
  }

  private computeSingleTabIndex_(): number {
    if (!this.singleTabMenuItemEnabled_ || this.recentTabId === null) {
      return -1;
    }
    return this.tabSuggestions.findIndex(tab => tab.tabId === this.recentTabId);
  }

  // Whether to render the single tab menu item. Hidden while Smart Tab Sharing
  // is active, matching ContextualActionMenuElement.shouldShowSingleTabItem_(),
  // since attached tabs are not surfaced to the tab picker in that state.
  protected shouldShowSingleTabItem_(): boolean {
    return this.singleTab_ !== null && !this.isStsActiveRow_();
  }

  private isRtl_(): boolean {
    return getComputedStyle(this).direction === 'rtl';
  }

  // FocusOutlineManager defaults to visible=true and only listens to keydown
  // and mousedown (not pointerenter/pointermove), while cr-action-menu checks
  // FocusOutlineManager.visible on open and calls .focus() on mouseover.
  // Explicitly sync outline visibility on pointer vs. keyboard interactions.
  private setFocusOutlineVisible_(visible: boolean) {
    FocusOutlineManager.forDocument(document).visible = visible;
  }

  protected onSingleTabRowPointerenter_() {
    this.pointerDownOnTrigger_ = false;
    this.setFocusOutlineVisible_(false);
    // The pointer is on a sibling row rather than heading for the flyout, so
    // close the flyout now instead of after CLOSE_MENU_DELAY_MS. Otherwise
    // #shareTabsTrigger keeps its aria-expanded highlight alongside this row's
    // hover highlight until the timer fires.
    this.shouldOpenMenu_ = false;
    ++this.openMenuRequestId_;
    this.cancelCloseTimer_();
    if (this.$.tabMenu.open) {
      this.$.tabMenu.close();
      this.$.shareTabsTrigger.blur();
    }
  }

  protected onSingleTabRowPointermove_() {
    this.setFocusOutlineVisible_(false);
  }

  protected onSingleTabRowPointerdown_() {
    this.pointerDownOnTrigger_ = true;
    this.setFocusOutlineVisible_(false);
  }

  protected onSingleTabRowPointerleave_(e: PointerEvent) {
    this.pointerDownOnTrigger_ = false;
    (e.currentTarget as HTMLElement).blur();
  }

  protected onSingleTabRowFocus_() {
    if (!this.pointerDownOnTrigger_) {
      this.setFocusOutlineVisible_(true);
    }
  }

  protected onSingleTabRowKeydown_(e: KeyboardEvent) {
    this.setFocusOutlineVisible_(true);
    if (e.key === 'ArrowDown') {
      e.preventDefault();
      this.$.shareTabsTrigger.focus();
    }
  }

  protected onShareTabsRowPointerenter_() {
    this.pointerDownOnTrigger_ = false;
    this.setFocusOutlineVisible_(false);
    if (this.smartTabSharingVisible && this.smartTabSharingActive) {
      return;
    }
    this.shouldOpenMenu_ = true;
    this.cancelCloseTimer_();
    this.openTabMenu_();
  }

  protected onShareTabsRowPointermove_() {
    this.setFocusOutlineVisible_(false);
  }

  protected onShareTabsRowPointerdown_() {
    this.pointerDownOnTrigger_ = true;
    this.setFocusOutlineVisible_(false);
  }

  protected onShareTabsRowPointerleave_() {
    this.pointerDownOnTrigger_ = false;
    this.shouldOpenMenu_ = false;
    ++this.openMenuRequestId_;
    this.$.shareTabsTrigger.blur();
    this.scheduleCloseTimer_();
  }

  protected onShareTabsRowFocus_() {
    if (!this.tabMenuOpen && !this.pointerDownOnTrigger_) {
      this.setFocusOutlineVisible_(true);
    }
  }

  protected onShareTabsRowClick_() {
    this.setFocusOutlineVisible_(false);
    this.cancelCloseTimer_();
    if (this.smartTabSharingVisible && this.smartTabSharingActive) {
      this.shouldOpenMenu_ = false;
      ++this.openMenuRequestId_;
      this.setSmartTabSharingActive_(false);
      if (this.$.tabMenu.open) {
        this.$.tabMenu.close();
      }
      this.pointerDownOnTrigger_ = false;
      return;
    }
    if (this.$.tabMenu.open) {
      this.shouldOpenMenu_ = false;
      ++this.openMenuRequestId_;
      this.$.tabMenu.close();
    } else {
      this.shouldOpenMenu_ = true;
      this.openTabMenu_();
    }
    this.pointerDownOnTrigger_ = false;
  }

  protected onShareTabsRowKeydown_(e: KeyboardEvent) {
    this.setFocusOutlineVisible_(true);
    if (this.smartTabSharingVisible && this.smartTabSharingActive) {
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault();
        this.setSmartTabSharingActive_(false);
      }
      return;
    }
    if (e.key === 'ArrowUp') {
      const singleTabItem =
          this.shadowRoot.querySelector<HTMLElement>('#singleTabItem');
      if (singleTabItem) {
        e.preventDefault();
        singleTabItem.focus();
        return;
      }
    }
    const openMenuKey = this.isRtl_() ? 'ArrowLeft' : 'ArrowRight';
    if (e.key === openMenuKey || e.key === 'Enter' || e.key === ' ') {
      e.preventDefault();
      this.shouldOpenMenu_ = true;
      this.cancelCloseTimer_();
      this.openTabMenu_(/*focusFirstItem=*/ true);
    }
  }

  protected onSmartTabSharingItemClick_(e: Event) {
    e.stopPropagation();
    this.setSmartTabSharingActive_(!this.smartTabSharingActive);
    this.$.tabMenu.close();
  }

  private setSmartTabSharingActive_(active: boolean) {
    this.smartTabSharingActive = active;
    if (active) {
      this.selectedTabs = [];
      this.shouldOpenMenu_ = false;
      ++this.openMenuRequestId_;
    }
    this.browserProxy_.setSmartTabSharingActive(active);
    this.fire('smart-tab-sharing-active-changed', {active});
  }

  protected onMenuKeydown_(e: KeyboardEvent) {
    this.setFocusOutlineVisible_(true);
    const closeMenuKey = this.isRtl_() ? 'ArrowRight' : 'ArrowLeft';
    if (e.key === closeMenuKey || e.key === 'Escape') {
      e.preventDefault();
      e.stopPropagation();
      e.stopImmediatePropagation();
      this.$.tabMenu.close();
      this.$.shareTabsTrigger.focus();
      return;
    }

    if (e.key === 'Tab' || e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      const items = Array.from(this.$.tabMenu.querySelectorAll<HTMLElement>(
          'button.dropdown-item:not([disabled])'));
      if (items.length === 0) {
        return;
      }

      e.preventDefault();
      e.stopPropagation();
      e.stopImmediatePropagation();

      const focused = this.shadowRoot.activeElement as HTMLElement | null;
      const index = focused ? items.indexOf(focused) : -1;

      const next = e.key === 'ArrowDown' || (e.key === 'Tab' && !e.shiftKey);
      const numOptions = items.length;
      const nextIndex = index === -1 ?
          (next ? 0 : numOptions - 1) :
          (numOptions + index + (next ? 1 : -1)) % numOptions;
      this.focusMenuItem_(items[nextIndex]!);
    }
  }

  protected async onMenuPointerenter_() {
    this.cancelCloseTimer_();
    await this.fetchTabSuggestions_();
    // If all eligible tabs were closed while the menu remained open, close it
    // so an empty modal dialog is not left on screen.
    if (!this.hasTabSuggestions_ && !this.smartTabSharingVisible &&
        this.$.tabMenu.open) {
      this.$.tabMenu.close();
    }
  }

  protected onMenuPointermove_() {
    this.setFocusOutlineVisible_(false);
  }

  protected onMenuPointerleave_() {
    this.scheduleCloseTimer_();
  }

  protected onMenuClose_() {
    this.shouldOpenMenu_ = false;
    ++this.openMenuRequestId_;
    this.menuOpenStartTime_ = null;
    this.tabMenuOpen = false;
    if (!FocusOutlineManager.forDocument(document).visible) {
      this.$.shareTabsTrigger.blur();
    }
  }

  protected onMenuUnboundedShown_() {
    if (this.menuOpenStartTime_ === null) {
      return;
    }
    const latencyMs = Math.round(performance.now() - this.menuOpenStartTime_);
    this.menuOpenStartTime_ = null;
    this.recordMenuOpenMetrics_(
        TabPickerUnboundedPresentationResult.SHOWN_UNBOUNDED, latencyMs);
  }

  protected onMenuUnboundedShowError_() {
    this.menuOpenStartTime_ = null;
    this.recordUnboundedResult_(
        TabPickerUnboundedPresentationResult.SHOW_UNBOUNDED_ELEMENT_FAILED);
  }

  protected onTabClick_(e: Event) {
    e.stopPropagation();
    const target = e.currentTarget as HTMLElement;
    const isSingleTabItem = target.id === 'singleTabItem';
    if (isSingleTabItem) {
      this.setFocusOutlineVisible_(false);
      this.pointerDownOnTrigger_ = false;
    }
    const index = Number(target.dataset['index']);
    const tab = this.tabSuggestions[index];
    if (!tab) {
      return;
    }
    if (this.isTabDisabled_(tab)) {
      return;
    }
    const isSelected = this.isTabSelected_(tab);

    if (isSelected) {
      this.selectedTabs = this.selectedTabs.filter(t => t.tabId !== tab.tabId);
      this.browserProxy_.deleteTabContext(tab.tabId);
      this.recordUserActionMetric_(
          'ContextualTasks.TabPicker.UserAction.TabDeselected');
      if (isSingleTabItem) {
        recordSingleTabMenuItemAction(
            SingleTabMenuItemAction.CURRENT_TAB_DESELECTED, 'ContextualTasks');
      }
    } else {
      this.selectedTabs = [tab, ...this.selectedTabs];
      this.browserProxy_.addTabContext(tab.tabId);
      this.recordUserActionMetric_(
          'ContextualTasks.TabPicker.UserAction.TabSelected');
      if (isSingleTabItem) {
        recordSingleTabMenuItemAction(
            SingleTabMenuItemAction.CURRENT_TAB_SELECTED, 'ContextualTasks');
      }
      const hasActiveTab =
          this.tabSuggestions.some(t => t.showInCurrentTabChip);
      recordTabPickerTabSelected(
          TabPickerSurface.CONTEXTUAL_TASKS_EXTENSION, tab.showInCurrentTabChip,
          index, hasActiveTab);
    }
    this.fire('tab-selected', {tab, selected: !isSelected});
  }

  private cancelAndCloseTabMenu_() {
    this.shouldOpenMenu_ = false;
    ++this.openMenuRequestId_;
    this.cancelCloseTimer_();
    if (this.$.tabMenu.open) {
      this.$.tabMenu.close();
    }
  }

  protected onDogfoodFeedbackPointerenter_() {
    this.pointerDownOnTrigger_ = false;
    this.setFocusOutlineVisible_(false);
    this.cancelAndCloseTabMenu_();
  }

  protected onDogfoodFeedbackPointermove_() {
    this.setFocusOutlineVisible_(false);
  }

  protected onDogfoodFeedbackPointerdown_() {
    this.pointerDownOnTrigger_ = true;
    this.setFocusOutlineVisible_(false);
    this.cancelAndCloseTabMenu_();
  }

  protected onDogfoodFeedbackPointerleave_() {
    this.pointerDownOnTrigger_ = false;
  }

  protected onDogfoodFeedbackFocus_() {
    if (!this.pointerDownOnTrigger_) {
      this.setFocusOutlineVisible_(true);
    }
    this.cancelAndCloseTabMenu_();
  }

  protected onDogfoodFeedbackClick_() {
    this.pointerDownOnTrigger_ = false;
    this.setFocusOutlineVisible_(false);
    this.cancelAndCloseTabMenu_();
    ExtensionBrowserProxyImpl.getInstance().handler.openDogfoodFeedback();
  }

  // Handles live favicon requests from visible `<cr-composebox-tab-favicon>`
  // and `<composebox-favicon-group>` elements so loading, navigated, or
  // uncached tabs upgrade from the default fallback favicon.
  protected onWaitForTabLoad_(
      e: CustomEvent<{tabId: number, onTabLoaded: (url?: string) => void}>) {
    e.stopPropagation();
    const url =
        (e.target && 'url' in e.target && typeof e.target.url === 'string') ?
        e.target.url :
        (this.selectedTabs.find(t => t.tabId === e.detail.tabId)?.url ?? '');
    void this.loadTabFavicon_(e.detail.tabId, url, e.detail.onTabLoaded);
  }

  // Defers live favicon requests from `#tabMenu` rows until the flyout opens.
  protected onFlyoutWaitForTabLoad_(
      e: CustomEvent<{tabId: number, onTabLoaded: (url?: string) => void}>) {
    e.stopPropagation();
    if (!this.tabMenuOpen) {
      this.deferredFlyoutFaviconLoads_.set(
          e.detail.tabId, e.detail.onTabLoaded);
      return;
    }
    const url =
        this.tabSuggestions.find(t => t.tabId === e.detail.tabId)?.url ?? '';
    void this.loadTabFavicon_(e.detail.tabId, url, e.detail.onTabLoaded);
  }

  private flushDeferredFlyoutFaviconLoads_() {
    if (this.deferredFlyoutFaviconLoads_.size === 0) {
      return;
    }
    const activeUrls = new Map(this.tabSuggestions.map(t => [t.tabId, t.url]));
    for (const [tabId, onTabLoaded] of this.deferredFlyoutFaviconLoads_) {
      const url = activeUrls.get(tabId);
      if (url !== undefined) {
        void this.loadTabFavicon_(tabId, url, onTabLoaded);
      }
    }
    this.deferredFlyoutFaviconLoads_.clear();
  }

  private async loadTabFavicon_(
      tabId: number, url: string, onTabLoaded: (url?: string) => void) {
    const key = `${tabId}\0${url}`;
    let pending = this.pendingFaviconLoads_.get(key);
    if (!pending) {
      pending = this.browserProxy_.waitForTabFaviconLoad(tabId)
                    .then(
                        ({faviconDataUrl}) => faviconDataUrl || undefined,
                        () => undefined)
                    .finally(() => {
                      if (this.pendingFaviconLoads_.get(key) === pending) {
                        this.pendingFaviconLoads_.delete(key);
                      }
                    });
      this.pendingFaviconLoads_.set(key, pending);
    }
    const faviconUrl = await pending;
    if (this.isConnected) {
      onTabLoaded(faviconUrl);
    }
  }

  private async openTabMenu_(focusFirstItem: boolean = false) {
    const wasOpen = this.$.tabMenu.open;
    const startTime = performance.now();
    const requestId = ++this.openMenuRequestId_;
    await this.fetchTabSuggestions_();
    await this.updateComplete;
    if (!this.hasTabSuggestions_ && !this.smartTabSharingVisible) {
      // `openTabMenu_()` can be triggered on hover while `#tabMenu` is already
      // open; if all eligible tabs were closed in the meantime, close the
      // already-open menu so an empty modal dialog does not stay visible.
      if (this.$.tabMenu.open) {
        this.$.tabMenu.close();
      }
      return;
    }
    if (wasOpen || !this.shouldOpenMenu_ || this.isStsActiveRow_() ||
        this.$.tabMenu.open || requestId !== this.openMenuRequestId_ ||
        !this.isConnected) {
      return;
    }

    assert(this.isUnboundedMenuEnabled_());
    let isApiSupported = true;
    if (!this.$.tabMenu.getDialog().hasAttribute('unbounded')) {
      isApiSupported =
          await (this.unboundedInitPromise_ ?? this.$.tabMenu.setUnbounded());
      // Abort if the pointer left or the menu state changed while awaiting
      // setUnbounded().
      if (!this.shouldOpenMenu_ || this.isStsActiveRow_() ||
          this.$.tabMenu.open || requestId !== this.openMenuRequestId_ ||
          !this.isConnected) {
        return;
      }
    }

    this.menuOpenStartTime_ = startTime;
    this.tabMenuOpen = true;
    this.$.tabMenu.showAt(this.$.shareTabsTrigger, {
      anchorAlignmentX: AnchorAlignment.AFTER_END,
      anchorAlignmentY: AnchorAlignment.AFTER_START,
      noOffset: true,
    });
    if (focusFirstItem) {
      this.focusFirstTabItem_();
      requestAnimationFrame(() => {
        if (this.$.tabMenu.open) {
          this.focusFirstTabItem_();
        }
      });
    }

    if (!isApiSupported) {
      this.menuOpenStartTime_ = null;
      this.recordMenuOpenMetrics_(
          TabPickerUnboundedPresentationResult.FALLBACK_API_UNSUPPORTED,
          Math.round(performance.now() - startTime));
    }
  }

  private focusFirstTabItem_() {
    const firstItem = this.$.tabMenu.querySelector<HTMLElement>(
        'button.dropdown-item:not([disabled])');
    if (firstItem) {
      this.focusMenuItem_(firstItem);
    }
  }

  private focusMenuItem_(item: HTMLElement) {
    item.focus({preventScroll: this.isUnboundedMenuEnabled_()});
    // Reset to the top when focusing the first menu item so section headers
    // rendered above it (such as `#automaticallyAddTabsHeader`) stay visible.
    if (item === this.$.tabMenu.querySelector('button.dropdown-item')) {
      this.$.tabMenu.getDialog().scrollTop = 0;
      return;
    }
    // Scroll only the nearest scroll container (`#tabMenu`'s dialog) so the
    // focused item stays visible without scrolling the host document.
    item.scrollIntoView(
        {block: 'nearest', inline: 'nearest', container: 'nearest'});
  }

  async openTabMenuForTesting(): Promise<void> {
    this.shouldOpenMenu_ = true;
    await this.openTabMenu_();
    await Promise.resolve();
  }

  private recordMenuOpenMetrics_(
      result: TabPickerUnboundedPresentationResult, latencyMs: number) {
    this.recordUnboundedResult_(result);
    this.recordLatencyMetric_(
        'ContextualTasks.TabPicker.MenuOpenLatencyMs', latencyMs);
  }

  private recordLatencyMetric_(metricName: string, latencyMs: number) {
    const metricsService = chrome.histograms || chrome.metricsPrivate;
    if (metricsService) {
      metricsService.recordMediumTime(metricName, latencyMs);
    }
  }

  private recordUserActionMetric_(metricName: string) {
    const metricsService = chrome.histograms || chrome.metricsPrivate;
    if (metricsService) {
      metricsService.recordBoolean(metricName, true);
    }
  }

  private recordUnboundedResult_(result: TabPickerUnboundedPresentationResult) {
    const metricsService = chrome.histograms || chrome.metricsPrivate;
    if (metricsService) {
      metricsService.recordEnumerationValue(
          'ContextualTasks.TabPicker.UnboundedPresentationResult', result,
          TabPickerUnboundedPresentationResult.MAX_VALUE);
    }
  }

  private scheduleCloseTimer_() {
    this.cancelCloseTimer_();
    this.closeTimer_ = window.setTimeout(() => {
      this.closeTimer_ = null;
      if (this.$.tabMenu.open) {
        this.$.tabMenu.close();
        this.$.shareTabsTrigger.blur();
      }
    }, CLOSE_MENU_DELAY_MS);
  }

  private cancelCloseTimer_() {
    if (this.closeTimer_ !== null) {
      window.clearTimeout(this.closeTimer_);
      this.closeTimer_ = null;
    }
  }
}

declare global {
  interface Window {
    requestResize?: () => void;
  }

  interface HTMLElementTagNameMap {
    'tab-picker-app': TabPickerAppElement;
  }
}

customElements.define(TabPickerAppElement.is, TabPickerAppElement);
