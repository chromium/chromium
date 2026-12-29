// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import 'chrome://resources/cr_elements/cr_infinite_list/cr_infinite_list.js';
import 'chrome://resources/cr_elements/cr_lazy_render/cr_lazy_render_lit.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import './history_item.js';

import type {HistoryEntry, HistoryQuery, PageCallbackRouter, QueryState} from 'chrome://resources/cr_components/history/history.mojom-webui.js';
import {browserProxyFactory, OpenConversationResult, OpenConversationSource, TimePeriodOptionId} from 'chrome://resources/cr_components/history/history.mojom-webui.js';
import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrDialogElement} from 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import type {CrInfiniteListElement} from 'chrome://resources/cr_elements/cr_infinite_list/cr_infinite_list.js';
import type {CrLazyRenderLitElement} from 'chrome://resources/cr_elements/cr_lazy_render/cr_lazy_render_lit.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {BROWSING_GAP_TIME, VisitContextMenuAction} from './constants.js';
import type {HistoryItemElement} from './history_item.js';
import {getCss} from './history_list.css.js';
import {getHtml} from './history_list.html.js';
import {eventToClickModifiers} from './mouse_event_util.js';

export interface ActionMenuModel {
  index: number;
  item: HistoryEntry;
  target: HTMLElement;
}

type OpenMenuEvent = CustomEvent<ActionMenuModel>;

type HistoryCheckboxSelectEvent = CustomEvent<{
  index: number,
  shiftKey: boolean,
}>;

type ToggleCollapseEvent = CustomEvent<{
  index: number,
}>;

export type OpenCriticalActionChatEvent = CustomEvent<{
  actionId: string,
}>;

export interface HistoryListElement {
  $: {
    errorToast: CrToastElement,
    infiniteList: CrInfiniteListElement<HistoryEntry>,
    dialog: CrLazyRenderLitElement<CrDialogElement>,
    noResults: HTMLElement,
    sharedMenu: CrLazyRenderLitElement<CrActionMenuElement>,
  };
}

declare global {
  interface HTMLElementEventMap {
    'domain-filter-selected': CustomEvent<{domain: string}>;
    'history-checkbox-select': HistoryCheckboxSelectEvent;
    'open-critical-action-chat': OpenCriticalActionChatEvent;
    'open-menu': OpenMenuEvent;
    'remove-bookmark-stars': CustomEvent<string>;
    'toggle-card-collapse': ToggleCollapseEvent;
  }
}

const HistoryListElementBase = I18nMixinLit(CrLitElement);

export class HistoryListElement extends HistoryListElementBase {
  static get is() {
    return 'history-list';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // The search term for the current query. Set when the query returns.
      searchedTerm: {type: String},

      resultLoadingDisabled_: {type: Boolean},

      /**
       * Indexes into historyData_ of selected items.
       */
      selectedItems: {type: Object},

      // An array of history entries in reverse chronological order.
      historyData_: {type: Array},

      lastFocused_: {type: Object},

      listBlurred_: {type: Boolean},

      lastSelectedIndex: {type: Number},

      pendingDelete: {
        notify: true,
        type: Boolean,
      },

      queryState: {type: Object},

      actionMenuModel_: {type: Object},

      scrollTarget: {type: Object},
      scrollOffset: {type: Number},

      // Whether this element is active, i.e. visible to the user.
      isActive: {type: Boolean},

      isEmpty: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  protected accessor historyData_: HistoryEntry[] = [];
  private callbackRouter_: PageCallbackRouter;
  protected accessor actionMenuModel_: ActionMenuModel|null = null;
  private lastOffsetHeight_: number = 0;
  private resizeObserver_: ResizeObserver = new ResizeObserver(() => {
    if (this.lastOffsetHeight_ === 0) {
      this.lastOffsetHeight_ = this.scrollTarget.offsetHeight;
      return;
    }
    if (this.scrollTarget.offsetHeight > this.lastOffsetHeight_) {
      this.lastOffsetHeight_ = this.scrollTarget.offsetHeight;
      this.onScrollOrResize_();
    }
  });
  private accessor resultLoadingDisabled_: boolean = false;
  private scrollDebounce_: number = 200;
  private scrollListener_: EventListener = () => this.onScrollOrResize_();
  private scrollTimeout_: number|null = null;
  accessor isActive: boolean = true;
  accessor isEmpty: boolean = false;
  accessor searchedTerm: string = '';
  accessor selectedItems: Set<number> = new Set();
  accessor pendingDelete: boolean = false;
  protected accessor lastFocused_: HTMLElement|null = null;
  protected accessor listBlurred_: boolean = false;
  accessor lastSelectedIndex: number = -1;
  accessor queryState: QueryState = {
    incremental: false,
    querying: false,
    searchTerm: '',
    after: null,
    includeUserVisits: true,
    includeActorVisits: true,
    clientIds: [],
    timePeriodOptionId: TimePeriodOptionId.kAllTime,
    domain: '',
  };
  accessor scrollTarget: HTMLElement = document.documentElement;
  accessor scrollOffset: number = 0;

  protected readonly canDeleteHistory_: boolean =
      loadTimeData.getBoolean('allowDeletingHistory');
  // When HistoryPageRefresh is enabled, a history-item is 54px tall (36px row
  // + 2 * 8px padding + 2px gap). cr-infinite-list expects this height in its
  // itemSize property; left at 36px, it would take the list for shorter than
  // it is and render and load more visits than fit on screen.
  protected readonly itemSize_: number =
      loadTimeData.getBoolean('isHistoryPageRefreshEnabled') ? 54 : 36;

  private onHistoryDeletedListenerId_: number|null = null;
  private collapsedDays_: Set<string> = new Set();
  // Whether the query that produced the current `historyData_` had an active
  // filter. Updated only when not querying so clearing a filter does not flash
  // the empty-history state before the new query returns.
  private hasActiveFilter_: boolean = false;

  constructor() {
    super();
    this.callbackRouter_ = browserProxyFactory.getInstance().callbackRouter;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.onHistoryDeletedListenerId_ =
        this.callbackRouter_.onHistoryDeleted.addListener(
            this.onHistoryDeleted_.bind(this));
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.onHistoryDeletedListenerId_ !== null) {
      this.callbackRouter_.removeListener(this.onHistoryDeletedListenerId_);
      this.onHistoryDeletedListenerId_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('historyData_')) {
      this.isEmpty = this.historyData_.length === 0;
    }
    if (changedProperties.has('queryState') && !this.queryState.querying) {
      this.hasActiveFilter_ = this.computeHasActiveFilter_();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.setAttribute('role', 'application');
    this.setAttribute('aria-roledescription', this.i18n('ariaRoleDescription'));

    this.addEventListener('history-checkbox-select', this.onItemSelected_);
    this.addEventListener(
        'open-critical-action-chat', this.onOpenCriticalActionChat_);
    this.addEventListener('open-menu', this.onOpenMenu_);
    this.addEventListener(
        'remove-bookmark-stars', e => this.onRemoveBookmarkStars_(e));
    this.addEventListener('toggle-card-collapse', this.onToggleCardCollapse_);
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('isActive')) {
      this.onIsActiveChanged_();
    }

    if (changedProperties.has('scrollTarget')) {
      this.onScrollTargetChanged_(changedProperties.get('scrollTarget'));
    }
  }

  /////////////////////////////////////////////////////////////////////////////
  // Public methods:

  /**
   * @param info An object containing information about the query.
   * @param results A list of results.
   */
  historyResult(info: HistoryQuery, results: HistoryEntry[]) {
    if (!info) {
      // Canceled results for an outdated query has null query info.
      return;
    }

    this.initializeResults_(info, results);
    this.closeMenu_();

    if (info.term && !this.queryState.incremental) {
      const resultsLabelId =
          results.length === 1 ? 'searchResult' : 'searchResults';
      const message = loadTimeData.getStringF(
          'foundSearchResults', results.length,
          loadTimeData.getString(resultsLabelId), info.term);
      getAnnouncerInstance().announce(message);
    }

    this.addNewResults(results, this.queryState.incremental, info.finished);
  }

  /**
   * Adds the newly updated history results into historyData_. Adds new fields
   * for each result.
   * @param historyResults The new history results.
   * @param incremental Whether the result is from loading more history, or a
   *     new search/list reload.
   * @param finished True if there are no more results available and result
   *     loading should be disabled.
   */
  addNewResults(
      historyResults: HistoryEntry[], incremental: boolean, finished: boolean) {
    const results = historyResults.slice();
    if (this.scrollTimeout_) {
      clearTimeout(this.scrollTimeout_);
    }

    if (!incremental) {
      this.resultLoadingDisabled_ = false;
      this.historyData_ = [];
      this.collapsedDays_.clear();
      this.fire('unselect-all');
      this.scrollTarget.scrollTop = 0;
    }

    this.historyData_ = [...this.historyData_, ...results];
    this.resultLoadingDisabled_ = finished;

    this.recordActorVisitShown_(results);
  }

  private recordActorVisitShown_(historyResults: HistoryEntry[]) {
    const historyResultsContainActorVisit =
        historyResults.some((result) => result.isActorVisit);

    BrowserProxyImpl.getInstance().recordBooleanHistogram(
        'HistoryPage.ActorItemsShown', historyResultsContainActorVisit);
  }

  private onHistoryDeleted_() {
    // Do not reload the list when there are items checked.
    if (this.getSelectedItemCount() > 0) {
      return;
    }

    // Reload the list with current search state.
    this.fire('query-history', false);
  }

  selectOrUnselectAll() {
    if (this.historyData_.length === this.getSelectedItemCount()) {
      this.unselectAllItems();
    } else {
      this.selectAllItems();
    }
  }

  /**
   * Select each item in |historyData|.
   */
  selectAllItems() {
    if (this.historyData_.length === this.getSelectedItemCount()) {
      return;
    }

    const indices = this.historyData_.map((_, index) => index);
    this.changeSelections_(indices, true);
  }

  /**
   * Deselect each item in |selectedItems|.
   */
  unselectAllItems() {
    this.changeSelections_(Array.from(this.selectedItems), false);
    assert(this.selectedItems.size === 0);
  }

  getSelectedItemCount(): number {
    return this.selectedItems.size;
  }

  /**
   * Delete all the currently selected history items. Will prompt the user with
   * a dialog to confirm that the deletion should be performed.
   */
  deleteSelectedWithPrompt() {
    if (!this.canDeleteHistory_) {
      return;
    }

    BrowserProxyImpl.getInstance().recordAction('RemoveSelected');
    if (this.queryState.searchTerm !== '') {
      BrowserProxyImpl.getInstance().recordAction('SearchResultRemove');
    }
    this.$.dialog.get().showModal();

    // TODO(dbeam): remove focus flicker caused by showModal() + focus().
    const button = this.shadowRoot.querySelector<HTMLElement>('.action-button');
    assert(button);
    button.focus();
  }

  fillCurrentViewport() {
    this.$.infiniteList.fillCurrentViewport();
  }

  openSelected() {
    const selected = this.getSelectedEntries_();

    for (const entry of selected) {
      window.open(entry.url, '_blank');
    }
  }

  /////////////////////////////////////////////////////////////////////////////
  // Private methods:

  /**
   * Set the selection status for a set of items by their indices.
   */
  private changeSelections_(indices: number[], selected: boolean) {
    indices.forEach(index => {
      if (this.historyData_[index]) {
        this.historyData_[index].selected = selected;
      }

      if (selected) {
        this.selectedItems.add(index);
      } else {
        this.selectedItems.delete(index);
      }
    });
    this.requestUpdate();
  }

  /**
   * Performs a request to the backend to delete all selected items. If
   * successful, removes them from the view. Does not prompt the user before
   * deleting -- see deleteSelectedWithPrompt for a version of this method which
   * does prompt.
   */
  private deleteSelected_() {
    assert(!this.pendingDelete);

    const toBeRemoved = this.getSelectedEntries_();

    this.deleteItems_(toBeRemoved).then(() => {
      this.pendingDelete = false;
      this.removeItemsByIndex_(Array.from(this.selectedItems));
      this.fire('unselect-all');
      if (this.historyData_.length === 0) {
        // Try reloading if nothing is rendered.
        this.fire('query-history', false);
      }
    });
  }

  /**
   * Remove all |indices| from the history list.
   */
  private removeItemsByIndex_(indices: number[]) {
    const indicesSet = new Set(indices);
    this.historyData_ =
        this.historyData_.filter((_, index) => !indicesSet.has(index));
  }

  removeItemsByIndexForTesting(indices: number[]) {
    this.removeItemsByIndex_(indices);
  }

  /**
   * Closes the overflow menu.
   */
  private closeMenu_() {
    const menu = this.$.sharedMenu.getIfExists();
    if (menu && menu.open) {
      this.actionMenuModel_ = null;
      menu.close();
    }
  }

  /////////////////////////////////////////////////////////////////////////////
  // Event listeners:

  protected onDialogConfirmClick_() {
    BrowserProxyImpl.getInstance().recordAction('ConfirmRemoveSelected');

    this.deleteSelected_();
    const dialog = this.$.dialog.getIfExists();
    assert(dialog);
    dialog.close();
  }

  protected onDialogCancelClick_() {
    BrowserProxyImpl.getInstance().recordAction('CancelRemoveSelected');

    const dialog = this.$.dialog.getIfExists();
    assert(dialog);
    dialog.close();
  }

  /**
   * Remove bookmark star for history items with matching URLs.
   */
  private onRemoveBookmarkStars_(e: CustomEvent<string>) {
    const url = e.detail;

    if (this.historyData_ === undefined) {
      return;
    }

    this.historyData_.forEach(data => {
      if (data.url === url) {
        data.starred = false;
      }
    });
    this.requestUpdate();
  }

  /**
   * Requests the next batch of history results, unless loading is disabled or
   * a query is already in progress.
   */
  private loadMoreHistory_() {
    if (this.resultLoadingDisabled_ || this.queryState.querying) {
      return;
    }

    this.fire('query-history', true);
  }

  protected onViewportFilled_() {
    this.loadMoreIfListNotScrollable_();
  }

  /**
   * Each query returns a fixed number of visits, which can merge into only a
   * few entries. If the rendered list is too short to scroll, the user can't
   * trigger loading more by scrolling, so request more results directly.
   */
  private loadMoreIfListNotScrollable_() {
    if (!this.isActive || this.historyData_.length === 0) {
      return;
    }

    const listRect = this.$.infiniteList.getBoundingClientRect();
    if (listRect.height === 0) {
      // The list has not been laid out yet (e.g. it is hidden).
      return;
    }

    // Use on-screen positions, not scrollHeight. `scrollTarget` may be <html>
    // or <body>, which never scroll here, so scrollHeight would say the list
    // fits even when it doesn't. Limit the result to window.innerHeight so the
    // check doesn't rely on CSS sizing <html> to the screen. Without that CSS
    // (e.g. in tests), <html> grows with its content and we'd keep loading
    // results the user doesn't need.
    const viewportBottom = Math.min(
        this.scrollTarget.getBoundingClientRect().bottom, window.innerHeight);
    let contentBottom = listRect.bottom;
    if (this.collapsedDays_.size > 0) {
      const visibleItems = this.shadowRoot.querySelectorAll<HTMLElement>(
          'history-item:not([is-card-collapsed]), history-item[is-card-start]');
      const lastVisible = visibleItems[visibleItems.length - 1];
      if (lastVisible) {
        contentBottom = lastVisible.getBoundingClientRect().bottom;
      }
    }
    if (contentBottom > viewportBottom) {
      return;
    }

    this.loadMoreHistory_();
  }

  private onOpenMenu_(e: OpenMenuEvent) {
    const target = e.detail.target;
    this.actionMenuModel_ = e.detail;
    this.$.sharedMenu.get().showAt(target);
  }

  private deleteItems_(items: HistoryEntry[]): Promise<void> {
    const removalList = items.flatMap(item => {
      return Object.entries(item.allTimestamps).map(([
                                                      url,
                                                      timestamps,
                                                    ]) => ({url, timestamps}));
    });

    this.pendingDelete = true;
    return browserProxyFactory.getInstance().handler.removeVisits(removalList);
  }

  private recordContextMenuActionsHistogram_(action: VisitContextMenuAction) {
    BrowserProxyImpl.getInstance().recordHistogram(
        this.actionMenuModel_!.item.isActorVisit ?
            'HistoryPage.ActorContextMenuActions' :
            'HistoryPage.NonActorContextMenuActions',
        action, VisitContextMenuAction.MAX_VALUE);
  }

  protected onMoreFromSiteClick_() {
    BrowserProxyImpl.getInstance().recordAction('EntryMenuShowMoreFromSite');
    this.recordContextMenuActionsHistogram_(
        VisitContextMenuAction.MORE_FROM_THIS_SITE_CLICKED);


    assert(this.$.sharedMenu.getIfExists());
    if (this.isFilterByDomainEnabled_()) {
      this.fire(
          'domain-filter-selected',
          {domain: this.actionMenuModel_!.item.domain});
    } else {
      this.fire(
          'change-query',
          {search: 'host:' + this.actionMenuModel_!.item.domain});
    }
    this.actionMenuModel_ = null;
    this.closeMenu_();
  }

  protected onRemoveBookmarkClick_() {
    this.recordContextMenuActionsHistogram_(
        VisitContextMenuAction.REMOVE_BOOKMARK_CLICKED);

    browserProxyFactory.getInstance().handler.removeBookmark(
        this.actionMenuModel_!.item.url);
    this.fire('remove-bookmark-stars', this.actionMenuModel_!.item.url);
    this.closeMenu_();
  }

  private isFilterByDomainEnabled_(): boolean {
    return loadTimeData.getBoolean('isBrowsingHistoryFilterByDomainEnabled');
  }

  private isGlicEnabled_(): boolean {
    return loadTimeData.valueExists('isGlicEnabled') &&
        loadTimeData.getBoolean('isGlicEnabled');
  }

  private isCriticalActionsEnabled_(): boolean {
    return loadTimeData.getBoolean('isCriticalActionsEnabled');
  }

  private isChatLinkoutsEnabled_(): boolean {
    return loadTimeData.valueExists('isCriticalActionsChatLinkoutsEnabled') &&
        loadTimeData.getBoolean('isCriticalActionsChatLinkoutsEnabled');
  }

  private isActionLevelChatLinkoutsEnabled_(): boolean {
    return loadTimeData.getBoolean(
        'isCriticalActionsActionLevelChatLinkoutsEnabled');
  }

  protected canShowGoToGeminiChat_(): boolean {
    return this.isCriticalActionsEnabled_() && this.isChatLinkoutsEnabled_() &&
        !this.isActionLevelChatLinkoutsEnabled_() &&
        !!this.actionMenuModel_?.item.chatLinkoutActionId;
  }

  private async onOpenCriticalActionChat_(e: OpenCriticalActionChatEvent) {
    let result: OpenConversationResult;
    try {
      ({result} = await browserProxyFactory.getInstance()
                      .handler.openCriticalActionConversation(
                          e.detail.actionId,
                          OpenConversationSource.kCriticalActionRow));
    } catch {
      // The Mojo call rejects if the handler is disconnected. Treat that like
      // any other failure to open the conversation.
      result = OpenConversationResult.kErrorInternal;
    }
    if (result !== OpenConversationResult.kSuccess) {
      this.$.errorToast.show();
    }
  }

  protected async onGoToGeminiChatClick_() {
    BrowserProxyImpl.getInstance().recordAction('EntryMenuGoToGeminiChat');
    this.recordContextMenuActionsHistogram_(
        VisitContextMenuAction.GO_TO_GEMINI_CHAT_CLICKED);

    const actionId = this.actionMenuModel_?.item.chatLinkoutActionId;
    this.closeMenu_();

    if (actionId) {
      let result: OpenConversationResult;
      try {
        ({result} = await browserProxyFactory.getInstance()
                        .handler.openCriticalActionConversation(
                            actionId, OpenConversationSource.kEntryMenu));
      } catch {
        // The Mojo call rejects if the handler is disconnected. Treat that like
        // any other failure to open the conversation.
        result = OpenConversationResult.kErrorInternal;
      }
      if (result !== OpenConversationResult.kSuccess) {
        this.$.errorToast.show();
      }
    }
  }

  protected canShowReviewGeminiActivity_(): boolean {
    return this.isGlicEnabled_() && this.isCriticalActionsEnabled_() &&
        !this.isChatLinkoutsEnabled_() &&
        (!!this.actionMenuModel_?.item.isActorVisit ||
         (this.actionMenuModel_?.item.criticalActions?.length ?? 0) > 0);
  }

  protected onReviewGeminiActivityClick_(e: MouseEvent) {
    BrowserProxyImpl.getInstance().recordAction(
        'EntryMenuReviewGeminiActivity');
    this.recordContextMenuActionsHistogram_(
        VisitContextMenuAction.REVIEW_GEMINI_ACTIVITY_CLICKED);

    browserProxyFactory.getInstance().handler.navigateToUrl(
        loadTimeData.getString('myActivityGeminiAppsUrl'), true,
        eventToClickModifiers(e));
    this.closeMenu_();
  }

  protected onRemoveFromHistoryClick_() {
    BrowserProxyImpl.getInstance().recordAction('EntryMenuRemoveFromHistory');
    this.recordContextMenuActionsHistogram_(
        VisitContextMenuAction.REMOVE_FROM_HISTORY_CLICKED);

    assert(!this.pendingDelete);
    assert(this.$.sharedMenu.getIfExists());
    const itemData = this.actionMenuModel_!;

    this.deleteItems_([itemData.item]).then(() => {
      getAnnouncerInstance().announce(
          this.i18n('deleteSuccess', itemData.item.title));

      // This unselect-all resets the toolbar when deleting a selected item
      // and clears selection state which can be invalid if items move
      // around during deletion.
      // TODO(tsergeant): Make this automatic based on observing list
      // modifications.
      this.pendingDelete = false;
      this.fire('unselect-all');
      this.removeItemsByIndex_([itemData.index]);

      const index = itemData.index;
      if (index === undefined) {
        return;
      }

      if (this.historyData_.length > 0) {
        setTimeout(async () => {
          const item = await this.$.infiniteList.ensureItemRendered(
                           Math.min(this.historyData_.length - 1, index)) as
              HistoryItemElement;
          item.focusOnMenuButton();
        }, 1);
      }
    });
    this.closeMenu_();
  }

  private onItemSelected_(e: HistoryCheckboxSelectEvent) {
    const index = e.detail.index;
    const indices = [];

    // Handle shift selection. Change the selection state of all items between
    // |path| and |lastSelected| to the selection state of |item|.
    if (e.detail.shiftKey && this.lastSelectedIndex !== -1) {
      for (let i = Math.min(index, this.lastSelectedIndex);
           i <= Math.max(index, this.lastSelectedIndex); i++) {
        indices.push(i);
      }
    }

    if (indices.length === 0) {
      indices.push(index);
    }

    const selected = !this.selectedItems.has(index);
    this.changeSelections_(indices, selected);
    this.lastSelectedIndex = index;
  }

  private onToggleCardCollapse_(e: ToggleCollapseEvent) {
    if (!this.isCollapsibleDayCardsEnabled_()) {
      return;
    }
    const item = this.historyData_[e.detail.index];
    if (!item) {
      return;
    }
    const key = this.getCardKey_(item);
    if (this.collapsedDays_.has(key)) {
      this.collapsedDays_.delete(key);
    } else {
      this.collapsedDays_.add(key);
    }
    this.requestUpdate();
    this.updateComplete.then(() => {
      this.loadMoreIfListNotScrollable_();
    });
  }

  private isCollapsibleDayCardsEnabled_(): boolean {
    return loadTimeData.valueExists(
               'isBrowsingHistoryCollapsibleDayCardsEnabled') &&
        loadTimeData.getBoolean('isBrowsingHistoryCollapsibleDayCardsEnabled');
  }

  /////////////////////////////////////////////////////////////////////////////
  // Template helpers:

  private getCardKey_(item: HistoryEntry): string {
    return item.dateRelativeDay;
  }

  protected isCardCollapsed_(item: HistoryEntry): boolean {
    if (!item || !this.isCollapsibleDayCardsEnabled_()) {
      return false;
    }
    return this.collapsedDays_.has(this.getCardKey_(item));
  }

  /**
   * Check whether the time difference between the given history item and the
   * next one is large enough for a spacer to be required.
   */
  protected needsTimeGap_(_item: HistoryEntry, index: number): boolean {
    const length = this.historyData_.length;
    if (index === undefined || index >= length - 1 || length === 0) {
      return false;
    }

    const currentItem = this.historyData_[index]!;
    if (this.isCardCollapsed_(currentItem)) {
      return false;
    }

    const nextItem = this.historyData_[index + 1]!;

    if (this.searchedTerm) {
      return currentItem.dateShort !== nextItem.dateShort;
    }

    return currentItem.time - nextItem.time > BROWSING_GAP_TIME &&
        currentItem.dateRelativeDay === nextItem.dateRelativeDay;
  }

  /**
   * True if the given item is the beginning of a new card.
   * @param i Index of |item| within |historyData_|.
   */
  protected isCardStart_(_item: HistoryEntry, i: number): boolean {
    const length = this.historyData_.length;
    if (i === undefined || length === 0 || i > length - 1) {
      return false;
    }
    return i === 0 ||
        this.historyData_[i]!.dateRelativeDay !==
        this.historyData_[i - 1]!.dateRelativeDay;
  }

  /**
   * True if the given item is the end of a card.
   * @param i Index of |item| within |historyData_|.
   */
  protected isCardEnd_(_item: HistoryEntry, i: number): boolean {
    const length = this.historyData_.length;
    if (length === 0 || i > length - 1) {
      return false;
    }
    const currentItem = this.historyData_[i]!;
    if (this.isCardCollapsed_(currentItem)) {
      return this.isCardStart_(currentItem, i);
    }
    return i === length - 1 ||
        this.historyData_[i]!.dateRelativeDay !==
        this.historyData_[i + 1]!.dateRelativeDay;
  }

  /**
   * True if the visits at |i| and |i + 1| belong to the same browsing session:
   * the same day with at most BROWSING_GAP_TIME between them. Search results
   * are grouped by `dateShort` regardless of the time gap.
   */
  private isSameSession_(i: number): boolean {
    const visit = this.historyData_[i];
    const nextVisit = this.historyData_[i + 1];
    if (!visit || !nextVisit) {
      return false;
    }
    if (this.searchedTerm) {
      return visit.dateShort === nextVisit.dateShort;
    }
    return visit.dateRelativeDay === nextVisit.dateRelativeDay &&
        Math.abs(visit.time - nextVisit.time) <= BROWSING_GAP_TIME;
  }

  /** True if the visit at |i| is the first one of its browsing session. */
  protected isSessionStart_(i: number): boolean {
    return !this.isSameSession_(i - 1);
  }

  /** True if the visit at |i| is the last one of its browsing session. */
  protected isSessionEnd_(i: number): boolean {
    return !this.isSameSession_(i);
  }

  protected hasResults_(): boolean {
    return this.historyData_.length > 0;
  }

  private isHistoryFilteringEnabled_(): boolean {
    return loadTimeData.getBoolean('isBrowsingHistoryFilterByActorEnabled') ||
        loadTimeData.getBoolean('isBrowsingHistoryFilterByDeviceEnabled') ||
        loadTimeData.getBoolean('isBrowsingHistoryFilterByTimePeriodEnabled') ||
        this.isFilterByDomainEnabled_();
  }

  private computeHasActiveFilter_(): boolean {
    const hasActiveActorDropdownFilter =
        loadTimeData.getBoolean('isBrowsingHistoryFilterByActorEnabled') &&
        (!this.queryState.includeUserVisits ||
         !this.queryState.includeActorVisits);
    return hasActiveActorDropdownFilter ||
        this.queryState.clientIds.length > 0 ||
        this.queryState.timePeriodOptionId !== TimePeriodOptionId.kAllTime ||
        this.queryState.domain !== '';
  }

  protected showEmptyStateIllustration_(): boolean {
    // <if expr="is_android">
    return true;
    // </if>
    // <if expr="not is_android">
    // Show illustration only when history is empty.
    return loadTimeData.getBoolean('isHistoryPageRefreshEnabled') &&
        this.noResultsMessageId_() === 'noResults';
    // </if>
  }

  // The loadTimeData id of the message shown when the list is empty.
  private noResultsMessageId_(): string {
    if (this.isHistoryFilteringEnabled_()) {
      return this.searchedTerm !== '' || this.hasActiveFilter_ ?
          'noMatchingResults' :
          'noResults';
    }
    return this.searchedTerm !== '' ? 'noSearchResults' : 'noResults';
  }

  protected noResultsMessage_(): string {
    return loadTimeData.getString(this.noResultsMessageId_());
  }

  protected canSearchMoreFromSite_(): boolean {
    if (this.isFilterByDomainEnabled_()) {
      return this.queryState.domain === '' ||
          this.queryState.domain !== this.actionMenuModel_?.item.domain;
    }
    return this.searchedTerm === '' ||
        this.searchedTerm !== this.actionMenuModel_?.item.domain;
  }

  private initializeResults_(info: HistoryQuery, results: HistoryEntry[]) {
    if (results.length === 0) {
      return;
    }

    let currentDate = results[0]!.dateRelativeDay;

    for (const result of results) {
      // Sets the default values for these fields to prevent undefined types.
      result.selected = false;
      result.readableTimestamp =
          info.term === '' ? result.dateTimeOfDay : result.dateShort;

      if (result.dateRelativeDay !== currentDate) {
        currentDate = result.dateRelativeDay;
      }
    }
  }

  private onIsActiveChanged_() {
    if (this.isActive) {
      // Active changed from false to true. Add the scroll observer.
      this.scrollTarget.addEventListener('scroll', this.scrollListener_);
    } else {
      // Active changed from true to false. Remove scroll observer.
      this.scrollTarget.removeEventListener('scroll', this.scrollListener_);
    }
  }

  private onScrollTargetChanged_(oldTarget?: HTMLElement) {
    if (oldTarget) {
      this.resizeObserver_.disconnect();
      oldTarget.removeEventListener('scroll', this.scrollListener_);
    }
    if (this.scrollTarget) {
      this.lastOffsetHeight_ = this.scrollTarget.offsetHeight;
      this.resizeObserver_.observe(this.scrollTarget);
      this.scrollTarget.addEventListener('scroll', this.scrollListener_);
      this.fillCurrentViewport();
    }
  }

  setScrollDebounceForTest(debounce: number) {
    this.scrollDebounce_ = debounce;
  }

  private onScrollOrResize_() {
    // Debounce by 200ms.
    if (this.scrollTimeout_) {
      clearTimeout(this.scrollTimeout_);
    }
    this.scrollTimeout_ =
        setTimeout(() => this.onScrollTimeout_(), this.scrollDebounce_);
  }

  private onScrollTimeout_() {
    this.scrollTimeout_ = null;
    const lowerScroll = this.scrollTarget.scrollHeight -
        this.scrollTarget.scrollTop - this.scrollTarget.offsetHeight;
    if (lowerScroll < 500) {
      if (this.queryState.querying && this.queryState.incremental) {
        // A continuation is still pending, e.g. because the browser is waiting
        // to retry a failed Web History request. A user scroll asks it to
        // retry right away. Automatic loading never does this, so automatic
        // requests still wait out the retry delay.
        browserProxyFactory.getInstance().handler.retryPendingWebHistoryNow();
      } else {
        this.loadMoreHistory_();
      }
    }
    this.fire('scroll-timeout-for-test');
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

  private getSelectedEntries_(): HistoryEntry[] {
    // `selectedItems` is a Set<number> of row-indexes.
    return Array.from(this.selectedItems, idx => this.historyData_[idx]!);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'history-list': HistoryListElement;
  }
}

customElements.define(HistoryListElement.is, HistoryListElement);
