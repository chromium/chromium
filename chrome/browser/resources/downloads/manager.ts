// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/downloads/bypass_warning_confirmation_dialog.js';
import 'chrome/browser/resources/downloads/item.js';
import 'chrome/browser/resources/downloads/toolbar.js';
import 'ui/webui/resources/cr_components/managed_footnote/managed_footnote.js';
import 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import 'ui/webui/resources/cr_elements/cr_infinite_list/cr_infinite_list.js';
import '/strings.m.js';

import type {MojomData} from 'chrome/browser/resources/downloads/data.js';
import {getCss} from 'chrome/browser/resources/downloads/manager.css.js';
import {getHtml} from 'chrome/browser/resources/downloads/manager.html.js';
import {SearchService} from 'chrome/browser/resources/downloads/search_service.js';
import type {DownloadsToolbarElement} from 'chrome/browser/resources/downloads/toolbar.js';
import {browserProxyFactory} from 'chrome/browser/ui/webui/downloads/downloads.mojom-webui.js';
import type {BrowserProxy} from 'chrome/browser/ui/webui/downloads/downloads.mojom-webui.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {ColorChangeUpdater, COLORS_CSS_SELECTOR} from 'ui/webui/resources/cr_components/color_change_listener/colors_css_updater.js';
import {getInstance as getAnnouncerInstance} from 'ui/webui/resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrInfiniteListElement} from 'ui/webui/resources/cr_elements/cr_infinite_list/cr_infinite_list.js';
import {getToastManager} from 'ui/webui/resources/cr_elements/cr_toast/cr_toast_manager.js';
import {FindShortcutMixinLit} from 'ui/webui/resources/cr_elements/find_shortcut_mixin_lit.js';
import {assert} from 'ui/webui/resources/js/assert.js';
import {EventTracker} from 'ui/webui/resources/js/event_tracker.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';
import {PromiseResolver} from 'ui/webui/resources/js/promise_resolver.js';

export interface DownloadsManagerElement {
  $: {
    toolbar: DownloadsToolbarElement,
    downloadsList: CrInfiniteListElement<MojomData>,
    mainContainer: HTMLElement,
  };
}

type SaveDangerousClickEvent = CustomEvent<{id: string}>;

declare global {
  interface HTMLElementEventMap {
    'save-dangerous-click': SaveDangerousClickEvent;
  }
}

const DownloadsManagerElementBase = FindShortcutMixinLit(CrLitElement);

export class DownloadsManagerElement extends DownloadsManagerElementBase {
  static get is() {
    return 'downloads-manager';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hasDownloads_: {type: Boolean},

      inSearchMode_: {type: Boolean},
      items_: {type: Array},
      spinnerActive_: {type: Boolean},
      bypassPromptItemId_: {type: String},

      // <if expr="_google_chrome">
      firstDangerousItemId_: {type: String},
      isEligibleForEsbPromo_: {type: Boolean},
      // </if>

      lastFocused_: {type: Object},
      listBlurred_: {type: Boolean},
      listScrollTarget_: {type: Object},
    };
  }

  static get observers() {
    return ['itemsChanged_(items_.*)'];
  }

  protected accessor items_: MojomData[] = [];
  protected accessor hasDownloads_: boolean = false;
  // Used for CSS styling.
  protected accessor inSearchMode_: boolean = false;
  protected accessor spinnerActive_: boolean = false;
  private accessor bypassPromptItemId_: string = '';
  // <if expr="_google_chrome">
  private accessor firstDangerousItemId_: string = '';
  private readonly esbDownloadRowPromo_: boolean =
      loadTimeData.getBoolean('esbDownloadRowPromo');
  private accessor isEligibleForEsbPromo_: boolean = false;
  // </if>
  protected accessor lastFocused_: HTMLElement|null = null;
  protected accessor listBlurred_: boolean = false;
  protected accessor listScrollTarget_: HTMLElement = document.documentElement;

  private announcerTimeout_: number|null = null;
  private browserProxy_: BrowserProxy;
  private searchService_: SearchService = SearchService.getInstance();
  private loaded_: PromiseResolver<void> = new PromiseResolver();
  private listenerIds_: number[] = [];
  private eventTracker_: EventTracker = new EventTracker();

  constructor() {
    super();

    this.browserProxy_ = browserProxyFactory.getInstance();

    // Regular expression that captures the leading slash, the content and the
    // trailing slash in three different groups.
    const CANONICAL_PATH_REGEX = /(^\/)([\/-\w]+)(\/$)/;
    const path = location.pathname.replace(CANONICAL_PATH_REGEX, '$1$2');
    if (path !== '/') {  // There are no subpages in chrome://downloads.
      window.history.replaceState(undefined /* stateObject */, '', '/');
    }
  }

  override connectedCallback() {
    super.connectedCallback();

    // TODO(dbeam): this should use a class instead.
    this.toggleAttribute('loading', true);
    document.documentElement.classList.remove('loading');

    const enableWebuiRefresh2026 =
        loadTimeData.getString('webuiRefresh2026') !== '';
    if (enableWebuiRefresh2026) {
      this.addThemedColors_();
      ColorChangeUpdater.forDocument().start();
    }

    this.listenerIds_ = [
      this.browserProxy_.callbackRouter.clearAll.addListener(
          this.clearAll_.bind(this)),
      this.browserProxy_.callbackRouter.insertItems.addListener(
          this.insertItems_.bind(this)),
      this.browserProxy_.callbackRouter.removeItem.addListener(
          this.removeItem_.bind(this)),
      this.browserProxy_.callbackRouter.updateItem.addListener(
          this.updateItem_.bind(this)),
    ];

    this.eventTracker_.add(
        document, 'keydown', (e: Event) => this.onKeyDown_(e as KeyboardEvent));
    this.eventTracker_.add(document, 'click', () => this.onClick_());

    this.loaded_.promise.then(() => {
      requestIdleCallback(function() {
        document.fonts.load('bold 12px Roboto');
      });
    });

    this.searchService_.loadMore();

    // Intercepts clicks on toast.
    const toastManager = getToastManager();
    toastManager.$.toast.onclick = e => this.onToastClicked_(e);

    // <if expr="_google_chrome">
    this.browserProxy_.handler.isEligibleForEsbPromo().then((result) => {
      this.isEligibleForEsbPromo_ = result.result;
    });
    // </if>
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.listenerIds_.forEach(
        id => assert(this.browserProxy_.callbackRouter.removeListener(id)));

    this.eventTracker_.removeAll();
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.listScrollTarget_ = this.$.mainContainer;
  }

  protected onSaveDangerousClick_(e: SaveDangerousClickEvent) {
    const bypassItem = this.items_.find(item => item.id === e.detail.id);
    if (bypassItem) {
      this.bypassPromptItemId_ = bypassItem.id;
      this.browserProxy_.handler.recordOpenBypassWarningDialog(
          this.bypassPromptItemId_);
    }
  }

  // <if expr="_google_chrome">
  // Evaluates user eligbility for an esb promotion on the most recent dangerous
  // download. It does this by traversing the array of downloads and the first
  // dangerous download it comes across will have the promotion (guarantees the
  // most recent download will have the promo)
  protected shouldShowEsbPromotion_(item: MojomData): boolean {
    if (!this.isEligibleForEsbPromo_ || !this.esbDownloadRowPromo_) {
      return false;
    }
    if (!this.firstDangerousItemId_ && item.isDangerous) {
      this.firstDangerousItemId_ = item.id;
    }

    if (this.firstDangerousItemId_ !== item.id) {
      return false;
    }

    // Currently logs the ESB promotion as viewed if the most recent dangerous
    // download is within the the first 5 items.
    // TODO(awado): Change this to log the ESB promo as viewed when the user
    // scrolls the download into view.
    if (this.items_.slice(0, 5).some(download => download.id === item.id)) {
      this.browserProxy_.handler.logEsbPromotionRowViewed();
      return true;
    }
    return false;
  }
  // </if>

  protected shouldShowBypassWarningPrompt_(): boolean {
    return this.bypassPromptItemId_ !== '';
  }

  protected computeBypassWarningDialogFileName_(): string {
    const bypassItem =
        this.items_.find(item => item.id === this.bypassPromptItemId_);
    return bypassItem?.fileName || '';
  }

  private hideBypassWarningPrompt_() {
    this.bypassPromptItemId_ = '';
  }

  protected onBypassWarningConfirmationDialogClose_() {
    const dialog = this.shadowRoot.querySelector(
        'downloads-bypass-warning-confirmation-dialog');
    assert(dialog);
    assert(this.bypassPromptItemId_ !== '');
    if (dialog.wasConfirmed()) {
      this.browserProxy_.handler.saveDangerousFromDialogRequiringGesture(
          this.bypassPromptItemId_);
    } else {
      // Closing the dialog by clicking cancel is treated the same as closing
      // the dialog by pressing Esc. Both are treated as CANCEL, not CLOSE.
      this.browserProxy_.handler.recordCancelBypassWarningDialog(
          this.bypassPromptItemId_);
    }
    this.hideBypassWarningPrompt_();
  }

  private clearAll_() {
    this.items_ = [];
    this.itemsChanged_();
  }

  private insertItems_(index: number, items: MojomData[]) {
    // Insert |items| at the given |index|.
    if (items.length > 0) {
      this.updateItems_(index, 0, items);
    }

    if (this.hasAttribute('loading')) {
      this.removeAttribute('loading');
      this.loaded_.resolve();
    }

    this.spinnerActive_ = false;
  }

  protected hasClearableDownloads_() {
    return loadTimeData.getBoolean('allowDeletingHistory') &&
        this.hasDownloads_;
  }

  private itemsChanged_() {
    this.hasDownloads_ = this.items_.length > 0;

    if (!this.inSearchMode_) {
      return;
    }

    if (this.announcerTimeout_) {
      clearTimeout(this.announcerTimeout_);
    }

    this.announcerTimeout_ = setTimeout(() => {
      const searchText = this.$.toolbar.getSearchText();
      const announcement = this.items_.length === 0 ?
          this.noDownloadsText_() :
          (this.items_.length === 1 ?
               loadTimeData.getStringF('searchResultsSingular', searchText) :
               loadTimeData.getStringF(
                   'searchResultsPlural', this.items_.length, searchText));
      getAnnouncerInstance().announce(announcement);
      this.announcerTimeout_ = null;
    }, 500);
  }

  /**
   * @return The text to show when no download items are showing.
   */
  protected noDownloadsText_(): string {
    return loadTimeData.getString(
        this.inSearchMode_ ? 'noSearchResults' : 'noDownloads');
  }

  /**
   * @return Whether the undo command can be handled by accelerator.
   */
  private canHandleUndoByAccelerator_(): boolean {
    // If the toolbar's search field is in a focused state, we should not
    // handle the undo command by accelerator, as it conflicts with the
    // text undo accelerator key of the search field.
    return !this.$.toolbar.isSearchFocused();
  }

  private onKeyDown_(e: KeyboardEvent) {
    let clearAllKey = 'c';
    // <if expr="is_macosx">
    // On Mac, pressing alt+c produces 'ç' as |event.key|.
    clearAllKey = 'ç';
    // </if>
    if (e.key === clearAllKey && e.altKey && !e.ctrlKey && !e.shiftKey &&
        !e.metaKey) {
      this.onClearAllCommand_();
      e.preventDefault();
      return;
    }

    if (e.key === 'z' && !e.altKey && !e.shiftKey) {
      let hasTriggerModifier = e.ctrlKey && !e.metaKey;
      // <if expr="is_macosx">
      hasTriggerModifier = !e.ctrlKey && e.metaKey;
      // </if>
      if (hasTriggerModifier && this.canHandleUndoByAccelerator_()) {
        this.onUndoCommand_();
        e.preventDefault();
      }
    }
  }

  private onClick_() {
    const toastManager = getToastManager();
    if (toastManager.isToastOpen) {
      toastManager.hide();
    }
  }

  private onClearAllCommand_() {
    if (!this.$.toolbar.canClearAll()) {
      return;
    }

    this.browserProxy_.handler.clearAll();
    const canUndo =
        this.items_.some(data => !data.isDangerous && !data.isInsecure);
    getToastManager().show(
        loadTimeData.getString('toastClearedAll'),
        /* hideSlotted= */ !canUndo);
  }

  private onUndoCommand_() {
    if (!this.$.toolbar.canUndo()) {
      return;
    }

    getToastManager().hide();
    this.browserProxy_.handler.undo();
  }

  private onToastClicked_(e: Event) {
    e.stopPropagation();
    e.preventDefault();
  }

  protected onScroll_() {
    const container = this.listScrollTarget_;
    assert(!!container);
    const distanceToBottom =
        container.scrollHeight - container.scrollTop - container.offsetHeight;
    if (distanceToBottom <= 100) {
      // Approaching the end of the scrollback. Attempt to load more items.
      this.searchService_.loadMore();
    }
  }

  protected onSearchChanged_() {
    this.inSearchMode_ = this.searchService_.isSearching();
  }

  protected onSpinnerActiveChanged_(event: CustomEvent<{value: boolean}>) {
    this.spinnerActive_ = event.detail.value;
  }

  private removeItem_(index: number) {
    const removed = this.items_[index]!;
    if (removed.id === this.bypassPromptItemId_) {
      this.hideBypassWarningPrompt_();
    }

    this.updateItems_(index, 1, []);
    this.updateComplete.then(() => this.onScroll_());
  }

  private updateItems_(
      index: number, toRemove: number, newItems: MojomData[] = []) {
    const items = [
      ...this.items_.slice(0, index),
      ...newItems,
      ...this.items_.slice(index + toRemove),
    ];

    // Update whether dates should show.
    for (let i = index; i <= index + newItems.length; ++i) {
      const current = items[i];
      if (!current) {
        continue;
      }
      const prev = items[i - 1];
      current.hideDate = !!prev && prev.dateString === current.dateString;
    }

    const lengthChanged = this.items_.length !== items.length;
    this.items_ = items;
    if (lengthChanged) {
      this.itemsChanged_();
    }
  }

  protected onUndoClick_() {
    getToastManager().hide();
    this.browserProxy_.handler.undo();
  }

  private updateItem_(index: number, data: MojomData) {
    this.updateItems_(index, 1, [data]);
  }

  protected onLastFocusedChanged_(e: CustomEvent<{value: HTMLElement | null}>) {
    this.lastFocused_ = e.detail.value;
  }

  protected onListBlurredChanged_(e: CustomEvent<{value: boolean}>) {
    this.listBlurred_ = e.detail.value;
  }

  protected onRestoreListFocus_() {
    this.listBlurred_ = false;
  }

  // Override FindShortcutMixin methods.
  override handleFindShortcut(modalContextOpen: boolean): boolean {
    if (modalContextOpen) {
      return false;
    }
    this.$.toolbar.focusOnSearchInput();
    return true;
  }

  // Override FindShortcutMixin methods.
  override searchInputHasFocus() {
    return this.$.toolbar.isSearchFocused();
  }

  private addThemedColors_() {
    assert(document.body.querySelector(COLORS_CSS_SELECTOR) === null);
    const link = document.createElement('link');
    link.rel = 'stylesheet';
    link.href = 'chrome://theme/colors.css?sets=ui,chrome';
    document.body.appendChild(link);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'downloads-manager': DownloadsManagerElement;
  }
}

customElements.define(DownloadsManagerElement.is, DownloadsManagerElement);
