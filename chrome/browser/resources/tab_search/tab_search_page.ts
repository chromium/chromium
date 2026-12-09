// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import './selectable_lazy_list.js';
import '/strings.m.js';
import './tab_search_group_item.js';
import './tab_search_item.js';
import './tab_search_split_item.js';
import './title_item.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import type {SearchOptions} from '/tab_group_shared/search.js';
import {search} from '/tab_group_shared/search.js';
import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {CrSearchFieldMixinLit} from 'chrome://resources/cr_elements/cr_search_field/cr_search_field_mixin_lit.js';
import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {MetricsReporter} from 'chrome://resources/js/metrics_reporter/metrics_reporter.js';
import {MetricsReporterImpl} from 'chrome://resources/js/metrics_reporter/metrics_reporter.js';
import {listenOnce} from 'chrome://resources/js/util.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Token} from 'chrome://resources/mojo/mojo/public/mojom/base/token.mojom-webui.js';

import type {SelectableLazyListElement} from './selectable_lazy_list.js';
import {NO_SELECTION, selectorNavigationKeys} from './selectable_lazy_list.js';
import {ariaLabel, getDisplayHostnameForUrl, getHostname, getTabGroupTitle, getTitle, normalizeURL, SplitViewData, TabData, TabGroupData, TabItemType, tokenEquals, tokenToString} from './tab_data.js';
import type {ItemData} from './tab_data.js';
import type {BrowserProxy, ProfileData, RecentlyClosedTab, Tab, TabGroup, TabsRemovedInfo, TabUpdateInfo} from './tab_search.mojom-webui.js';
import {browserProxyFactory} from './tab_search.mojom-webui.js';
import type {TabSearchApiProxy} from './tab_search_api_proxy.js';
import {TabSearchApiProxyImpl} from './tab_search_api_proxy.js';
import type {TabSearchGroupItemElement} from './tab_search_group_item.js';
import type {TabSearchItemElement} from './tab_search_item.js';
import {getCss} from './tab_search_page.css.js';
import {getHtml} from './tab_search_page.html.js';
import type {TabSearchSplitItemElement} from './tab_search_split_item.js';
import {tabHasMediaAlerts} from './tab_search_utils.js';
import {TitleItem} from './title_item.js';

// The minimum number of list items we allow viewing regardless of browser
// height. Includes a half row that hints to the user the capability to scroll.
const MINIMUM_AVAILABLE_HEIGHT_LIST_ITEM_COUNT: number = 5.5;

// A maximum limit for search queries, to prevent  errors like
// "SyntaxError: Invalid regular expression: ..."
export const SEARCH_QUERY_MAX_LENGTH: number = 400;

const TabSearchSearchFieldBase = CrSearchFieldMixinLit(CrLitElement);

// LINT.IfChange(TabSearchTabSwitchAction)
/**
 * These values are persisted to logs and should not be renumbered or reused.
 * See tools/metrics/histograms/metadata/tab/enums.xml.
 */
export enum TabSwitchAction {
  WITHOUT_SEARCH = 0,
  WITH_SEARCH = 1,
  COUNT = WITH_SEARCH + 1,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:TabSearchTabSwitchAction)

// LINT.IfChange(TabSearchUserAction)
/**
 * These values are persisted to logs and should not be renumbered or reused.
 * See tools/metrics/histograms/metadata/tab/enums.xml.
 */
export enum TabSearchUserAction {
  IN_FILTERED_LIST_OPEN_RECENTLY_CLOSED = 0,
  IN_FILTERED_LIST_SWITCHED_TAB = 1,
  IN_FILTERED_LIST_CLOSED_TAB = 2,
  IN_UNFILTERED_LIST_OPEN_RECENTLY_CLOSED = 3,
  IN_UNFILTERED_LIST_SWITCHED_TAB = 4,
  IN_UNFILTERED_LIST_CLOSED_TAB = 5,
  IN_FILTERED_LIST_SWITCHED_OTHER_WINDOW_TAB = 6,
  IN_UNFILTERED_LIST_SWITCHED_OTHER_WINDOW_TAB = 7,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:TabSearchWebUIAction)

export type TabSearchAction =
    'SwitchTab'|'SwitchTabOtherWindow'|'CloseTab'|'OpenRecentlyClosedEntry';

export interface TabSearchPageElement {
  $: {
    divider: HTMLElement,
    searchField: HTMLElement,
    searchInput: HTMLInputElement,
    searchWrapper: HTMLElement,
    tabsList: SelectableLazyListElement<TitleItem|TabData|TabGroupData>,
  };
}

export class TabSearchPageElement extends TabSearchSearchFieldBase {
  static get is() {
    return 'tab-search-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // Text that describes the resulting tabs currently present in the list.
      searchResultText_: {type: String},
      availableHeight: {type: Number},
      shortcut_: {type: String},
      searchText_: {type: String},
      filteredItems_: {type: Array},
      listMaxHeight_: {type: Number},
      listItemSize_: {type: Number},
      searchQueryMaxLength_: {type: Number},

      activeDescendantEnabled_: {type: Boolean},

      /**
       * Options for search. Controls how heavily weighted fields are relative
       * to each other in the scoring via field weights.
       */
      searchOptions_: {type: Object},
      recentlyClosedDefaultItemDisplayCount_: {type: Number},
      activeSelectionId_: {type: String},
    };
  }

  accessor availableHeight: number|undefined;
  private accessor searchText_: string = '';
  protected accessor listMaxHeight_: number|undefined;
  protected accessor listItemSize_: number|undefined;
  protected accessor searchQueryMaxLength_: number = SEARCH_QUERY_MAX_LENGTH;
  private accessor activeDescendantEnabled_: boolean = false;
  protected accessor filteredItems_:
      Array<TitleItem|TabData|TabGroupData|SplitViewData> = [];
  private accessor searchOptions_:
      SearchOptions<TabData|TabGroupData|SplitViewData> = {
        distance: 200,
        keys:
            [
              {
                name: 'tab.title',
                getter: getTitle,
                weight: 2,
              },
              {
                name: 'hostname',
                getter: getHostname,
                weight: 1,
              },
              {
                name: 'tabGroup.title',
                getter: getTabGroupTitle,
                weight: 1.5,
              },
            ],
      };
  private accessor recentlyClosedDefaultItemDisplayCount_: number =
      loadTimeData.getValue('recentlyClosedDefaultItemDisplayCount');
  protected accessor searchResultText_: string = '';
  private accessor activeSelectionId_: string|undefined;
  protected accessor shortcut_: string = loadTimeData.getString('shortcutText');
  protected readonly webuiRoundedIconsEnabled_: boolean =
      loadTimeData.getBoolean('webuiRoundedIconsEnabled');
  override autofocus: boolean = false;

  private apiProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private tabSearchApiProxy_: TabSearchApiProxy =
      TabSearchApiProxyImpl.getInstance();
  private metricsReporter_: MetricsReporter|null = null;
  private listenerIds_: number[] = [];
  private tabGroupsMap_: Map<string, TabGroup> = new Map();
  private recentlyClosedTabGroups_: TabGroupData[] = [];
  private openTabs_: Array<TabData|SplitViewData> = [];
  private recentlyClosedTabs_: Array<TabData|SplitViewData> = [];
  private windowShownTimestamp_: number = Date.now();
  private mediaTabsTitleItem_: TitleItem;
  private openTabsTitleItem_: TitleItem;
  private recentlyClosedTitleItem_: TitleItem;
  private filteredOpenTabsCount_: number = 0;
  private filteredOpenHeaderIndices_: number[] = [];
  private initiallySelectedIndex_: number = NO_SELECTION;
  private documentVisibilityChangedListener_: () => void;

  constructor() {
    super();
    ColorChangeUpdater.forDocument().start();

    this.documentVisibilityChangedListener_ = () => {
      if (document.visibilityState === 'visible') {
        this.windowShownTimestamp_ = Date.now();
        this.activeDescendantEnabled_ = false;
        if (loadTimeData.getBoolean('tabSearchPerformanceImprovements')) {
          listenOnce(
              this.$.tabsList, 'viewport-filled',
              () => this.apiProxy_.handler.maybeShowUI());
          this.updateFilteredTabs_();
        } else {
          this.updateTabs_();
        }
      } else {
        this.onDocumentHidden_();
      }
    };

    this.mediaTabsTitleItem_ =
        new TitleItem(loadTimeData.getString('mediaTabs'));

    this.openTabsTitleItem_ = new TitleItem(loadTimeData.getString('openTabs'));

    this.recentlyClosedTitleItem_ = new TitleItem(
        loadTimeData.getString('recentlyClosed'), true /*expandable*/,
        true /*expanded*/);
  }

  get metricsReporter(): MetricsReporter {
    if (!this.metricsReporter_) {
      this.metricsReporter_ = MetricsReporterImpl.getInstance();
    }
    return this.metricsReporter_;
  }

  override connectedCallback() {
    super.connectedCallback();

    document.addEventListener(
        'visibilitychange', this.documentVisibilityChangedListener_);

    const callbackRouter = this.apiProxy_.callbackRouter;
    this.listenerIds_.push(
        callbackRouter.tabsChanged.addListener(this.tabsChanged_.bind(this)),
        callbackRouter.tabUpdated.addListener(this.onTabUpdated_.bind(this)),
        callbackRouter.tabsRemoved.addListener(this.onTabsRemoved_.bind(this)));

    // If added in a visible state update current tabs.
    if (document.visibilityState === 'visible') {
      this.updateTabs_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    this.listenerIds_.forEach(
        id => this.apiProxy_.callbackRouter.removeListener(id));

    document.removeEventListener(
        'visibilitychange', this.documentVisibilityChangedListener_);
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.listItemSize_ = this.getStylePropertyPixelValue_('--mwb-item-height');
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('availableHeight')) {
      assert(this.availableHeight !== undefined);

      /**
       * Calculate the list's available height by subtracting the height used by
       * the search and feedback fields.
       */
      this.listMaxHeight_ = Math.max(
          this.availableHeight - this.$.searchField.offsetHeight -
              this.$.divider.offsetHeight,
          Math.round(
              MINIMUM_AVAILABLE_HEIGHT_LIST_ITEM_COUNT *
              this.getStylePropertyPixelValue_('--mwb-item-height')));
    }
  }

  override getSearchInput(): HTMLInputElement {
    return this.$.searchInput;
  }

  /**
   * Do not schedule the timer from CrSearchFieldMixin to make search more
   * responsive.
   */
  override onSearchTermInput() {
    this.activeDescendantEnabled_ = false;
    this.hasSearchText = this.getSearchInput().value !== '';
    this.searchText_ = this.getSearchInput().value;
    // Reset the selected item whenever a search query is provided.
    // updateFilteredTabs_ will set the correct tab index for initial selection.
    const tabsList = this.$.tabsList;
    tabsList.resetSelected();

    this.updateFilteredTabs_();

    // http://crbug.com/40072096: Dispatch the search event to update the
    // internal value to make CrSearchFieldMixin function correctly.
    this.getSearchInput().dispatchEvent(
        new CustomEvent('search', {composed: true, detail: this.searchText_}));
  }

  /**
   * @param name A property whose value is specified in pixels.
   */
  private getStylePropertyPixelValue_(name: string): number {
    const pxValue = getComputedStyle(this).getPropertyValue(name);
    assert(pxValue);

    return Number.parseInt(pxValue.trim().slice(0, -2), 10);
  }

  private onDocumentHidden_() {
    this.filteredItems_ = [];

    this.setValue('');
    this.$.searchInput.focus();
  }

  private updateTabs_() {
    const isMarkOverlap =
        this.metricsReporter.hasLocalMark('TabListDataReceived');
    chrome.metricsPrivate.recordBoolean(
        'Tabs.TabSearch.WebUI.TabListDataReceived2.IsOverlap', isMarkOverlap);
    if (!isMarkOverlap) {
      this.metricsReporter.mark('TabListDataReceived');
    }

    this.apiProxy_.handler.getProfileData().then(({profileData}) => {
      this.metricsReporter.measure('TabListDataReceived')
          .then(
              e => this.metricsReporter.umaReportTime(
                  'Tabs.TabSearch.WebUI.TabListDataReceived2', e))
          .then(() => this.metricsReporter.clearMark('TabListDataReceived'))
          // Ignore silently if mark 'TabListDataReceived' is missing.
          .catch(() => {});

      // In rare cases there is no browser window. I suspect this happens during
      // browser shutdown. Don't show Tab Search when this happens.
      if (!profileData.windows) {
        console.warn('Tab Search: no browser window.');
        return;
      }

      // The selectable-list produces viewport-filled events whenever a data
      // or scroll position change triggers the viewport fill logic.
      listenOnce(
          this.$.tabsList, 'viewport-filled',
          () => this.apiProxy_.handler.maybeShowUI());

      this.tabsChanged_(profileData);
    });
  }

  private onTabUpdated_(tabUpdateInfo: TabUpdateInfo) {
    const {tab, inActiveWindow} = tabUpdateInfo;
    const tabData = this.tabData_(
        tab, inActiveWindow, TabItemType.OPEN_TAB, this.tabGroupsMap_);
    // Replace the tab with the same tabId and trigger rerender.
    let foundTab = false;
    for (let i = 0; i < this.openTabs_.length && !foundTab; ++i) {
      const item = this.openTabs_[i]!;
      if (item instanceof TabData && item.tab.tabId === tab.tabId) {
        this.openTabs_[i] = tabData;
        this.updateFilteredTabs_();
        foundTab = true;
      } else if (item instanceof SplitViewData && item.tabs) {
        const tabIndex = item.tabs.findIndex(t => t.tabId === tab.tabId);
        if (tabIndex !== -1) {
          const tabs: [Tab, Tab] = [item.tabs[0], item.tabs[1]];
          tabs[tabIndex] = tab;
          const newSplitViewData = new SplitViewData({tabs});
          newSplitViewData.inActiveWindow = item.inActiveWindow;
          this.updateSplitViewTabGroup_(newSplitViewData, this.tabGroupsMap_);
          this.openTabs_[i] = newSplitViewData;
          this.updateFilteredTabs_();
          foundTab = true;
        }
      }
    }

    // If the updated tab's id is not found in the existing open tabs, add it
    // to the list.
    if (!foundTab) {
      this.openTabs_.push(tabData);
      this.updateFilteredTabs_();
    }

    // Check if we need to group any tabs into a new SplitViewData locally.
    if (tab.splitId) {
      const matchingIndices: number[] = [];
      for (let i = 0; i < this.openTabs_.length; ++i) {
        const item = this.openTabs_[i]!;
        if (item instanceof TabData && item.tab.splitId &&
            tokenEquals(item.tab.splitId, tab.splitId)) {
          matchingIndices.push(i);
        }
      }

      if (matchingIndices.length === 2) {
        const splitViewData = new SplitViewData({
          tabs: [
            (this.openTabs_[matchingIndices[0]!] as TabData).tab as Tab,
            (this.openTabs_[matchingIndices[1]!] as TabData).tab as Tab,
          ],
        });
        const idx0 = matchingIndices[0]!;
        const idx1 = matchingIndices[1]!;
        splitViewData.inActiveWindow = this.openTabs_[idx0]!.inActiveWindow;
        this.updateSplitViewTabGroup_(splitViewData, this.tabGroupsMap_);
        this.openTabs_[idx0] = splitViewData;
        this.openTabs_.splice(idx1, 1);
        this.updateFilteredTabs_();
      }
    }

    this.metricsReporter.measure('TabUpdated')
        .then(
            e => this.metricsReporter.umaReportTime(
                'Tabs.TabSearch.Mojo.TabUpdated', e))
        .then(() => this.metricsReporter.clearMark('TabUpdated'))
        // Ignore silently if mark 'TabUpdated' is missing.
        .catch(() => {});
  }

  private onTabsRemoved_(tabsRemovedInfo: TabsRemovedInfo) {
    if (this.openTabs_.length === 0) {
      return;
    }

    const ids = new Set(tabsRemovedInfo.tabIds);

    // Splicing in descending index order to avoid affecting preceding indices
    // that are to be removed.
    for (let i = this.openTabs_.length - 1; i >= 0; i--) {
      const item = this.openTabs_[i]!;
      if (item instanceof TabData && ids.has(item.tab.tabId)) {
        this.openTabs_.splice(i, 1);
      } else if (item instanceof SplitViewData && item.tabs) {
        const tab0Closed = ids.has(item.tabs[0].tabId);
        const tab1Closed = ids.has(item.tabs[1].tabId);
        if (tab0Closed && tab1Closed) {
          // Both tabs in split closed, remove entire row.
          this.openTabs_.splice(i, 1);
        } else if (tab0Closed || tab1Closed) {
          // One tab closed. Convert the remaining tab into standard TabData.
          const survivingTab = tab0Closed ? item.tabs[1] : item.tabs[0];
          const tabData = this.tabData_(
              survivingTab, item.inActiveWindow, TabItemType.OPEN_TAB,
              this.tabGroupsMap_);
          this.openTabs_[i] = tabData;
        }
      }
    }

    tabsRemovedInfo.recentlyClosedTabs.forEach(tab => {
      this.recentlyClosedTabs_.unshift(this.tabData_(
          tab, false, TabItemType.RECENTLY_CLOSED_TAB, this.tabGroupsMap_));
    });

    this.updateFilteredTabs_();
  }

  protected itemIndexToTabIndex_(itemIndex: number) {
    // Note: the array being searched has length at most 3.
    const numPreviousHeaders =
        this.filteredOpenHeaderIndices_.findLastIndex(idx => idx < itemIndex) +
        1;
    return itemIndex - numPreviousHeaders;
  }

  getSelectedTabIndex(): number {
    return this.itemIndexToTabIndex_(this.$.tabsList.selected);
  }

  private getA11ySearchResultText_(): string {
    // TODO(romanarora): Screen readers' list item number announcement will
    // not match as it counts the title items too. Investigate how to
    // programmatically control announcements to avoid this.

    const itemCount = this.selectableItemCount_();
    let text;
    if (this.searchText_.length > 0) {
      text = loadTimeData.getStringF(
          itemCount === 1 ? 'a11yFoundTabFor' : 'a11yFoundTabsFor', itemCount,
          this.searchText_);
    } else {
      text = loadTimeData.getStringF(
          itemCount === 1 ? 'a11yFoundTab' : 'a11yFoundTabs', itemCount);
    }
    return text;
  }

  /**
   * @return The number of selectable list items, excludes non
   *     selectable items such as section title items.
   */
  protected selectableItemCount_(): number {
    return this.filteredItems_.reduce((acc, item) => {
      return acc + (item instanceof TitleItem ? 0 : 1);
    }, 0);
  }

  /**
   * @return The last selectable list item, excludes non
   *     selectable items such as section title items.
   */
  private lastSelectableIndex_(): number {
    return this.filteredItems_.findLastIndex(
               item => !(item instanceof TitleItem)) ||
        -1;
  }

  protected onItemClick_(e: Event) {
    const target =
        e.currentTarget as TabSearchItemElement | TabSearchGroupItemElement;
    const tabItem = target.data;
    const tabIndex = this.itemIndexToTabIndex_(Number(target.dataset['index']));
    this.tabItemAction_(tabItem, tabIndex);
  }

  private recordMetricsForAction(action: TabSearchAction, tabIndex: number) {
    const withSearch = !!this.searchText_;
    if (action === 'SwitchTab' || action === 'SwitchTabOtherWindow') {
      chrome.metricsPrivate.recordEnumerationValue(
          'Tabs.TabSearch.WebUI.TabSwitchAction',
          withSearch ? TabSwitchAction.WITH_SEARCH :
                       TabSwitchAction.WITHOUT_SEARCH,
          TabSwitchAction.COUNT);
    }

    switch (action) {
      case 'OpenRecentlyClosedEntry':
        chrome.metricsPrivate.recordEnumerationValue(
            'Tabs.TabSearch.WebUI.Action',
            withSearch ?
                TabSearchUserAction.IN_FILTERED_LIST_OPEN_RECENTLY_CLOSED :
                TabSearchUserAction.IN_UNFILTERED_LIST_OPEN_RECENTLY_CLOSED,
            8);
        break;
      case 'SwitchTab':
        chrome.metricsPrivate.recordEnumerationValue(
            'Tabs.TabSearch.WebUI.Action',
            withSearch ? TabSearchUserAction.IN_FILTERED_LIST_SWITCHED_TAB :
                         TabSearchUserAction.IN_UNFILTERED_LIST_SWITCHED_TAB,
            8);
        break;
      case 'SwitchTabOtherWindow':
        chrome.metricsPrivate.recordEnumerationValue(
            'Tabs.TabSearch.WebUI.Action',
            withSearch ?
                TabSearchUserAction.IN_FILTERED_LIST_SWITCHED_OTHER_WINDOW_TAB :
                TabSearchUserAction
                    .IN_UNFILTERED_LIST_SWITCHED_OTHER_WINDOW_TAB,
            8);
        break;
      case 'CloseTab':
        chrome.metricsPrivate.recordEnumerationValue(
            'Tabs.TabSearch.WebUI.Action',
            withSearch ? TabSearchUserAction.IN_FILTERED_LIST_CLOSED_TAB :
                         TabSearchUserAction.IN_UNFILTERED_LIST_CLOSED_TAB,
            8);
        break;
      default:
        assertNotReachedCase(action);
    }

    if (action === 'SwitchTabOtherWindow') {
      action = 'SwitchTab';
    }
    chrome.metricsPrivate.recordSmallCount(
        withSearch ? `Tabs.TabSearch.WebUI.IndexOf${action}InFilteredList` :
                     `Tabs.TabSearch.WebUI.IndexOf${action}InUnfilteredList`,
        tabIndex);
  }

  /**
   * Trigger the click/press action associated with the given Tab item type.
   */
  private tabItemAction_(itemData: ItemData, tabIndex: number) {
    const state = this.searchText_ ? 'Filtered' : 'Unfiltered';
    let action;
    switch (itemData.type) {
      case TabItemType.OPEN_TAB:
        const isMarkOverlap = this.metricsReporter.hasLocalMark('SwitchToTab');
        chrome.metricsPrivate.recordBoolean(
            'Tabs.TabSearch.Mojo.SwitchToTab.IsOverlap', isMarkOverlap);
        if (!isMarkOverlap) {
          this.metricsReporter.mark('SwitchToTab');
        }

        this.recordMetricsForAction(
            itemData.inActiveWindow ? 'SwitchTab' : 'SwitchTabOtherWindow',
            tabIndex);
        this.switchToTab_((itemData as TabData).tab.tabId);
        action = 'SwitchTab';
        break;
      case TabItemType.OPEN_SPLIT:
        this.recordMetricsForAction(
            itemData.inActiveWindow ? 'SwitchTab' : 'SwitchTabOtherWindow',
            tabIndex);
        this.switchToTab_((itemData as SplitViewData).tabs![0].tabId);
        action = 'SwitchTab';
        break;
      case TabItemType.RECENTLY_CLOSED_TAB:
        this.recordMetricsForAction(
            'OpenRecentlyClosedEntry', tabIndex - this.filteredOpenTabsCount_);
        this.openRecentlyClosedEntry_((itemData as TabData).tab.tabId, true);
        action = 'OpenRecentlyClosedEntry';
        break;
      case TabItemType.RECENTLY_CLOSED_TAB_GROUP:
        this.recordMetricsForAction(
            'OpenRecentlyClosedEntry', tabIndex - this.filteredOpenTabsCount_);
        this.openRecentlyClosedEntry_(
            ((itemData as TabGroupData).tabGroup).sessionId, false);
        action = 'OpenRecentlyClosedEntry';
        break;
      case TabItemType.RECENTLY_CLOSED_SPLIT:
        this.recordMetricsForAction(
            'OpenRecentlyClosedEntry', tabIndex - this.filteredOpenTabsCount_);
        this.openRecentlyClosedEntry_(
            (itemData as SplitViewData).sessionId, false);
        action = 'OpenRecentlyClosedEntry';
        break;
      default:
        assertNotReachedCase(itemData.type, 'ItemData is of invalid type.');
    }
    chrome.metricsPrivate.recordTime(
        `Tabs.TabSearch.WebUI.TimeTo${action}In${state}List`,
        Math.round(Date.now() - this.windowShownTimestamp_));
  }

  private switchToTab_(tabId: number) {
    // Ignore rejections if the pipe closes before the reply arrives.
    this.apiProxy_.handler.switchToTab({tabId}).catch(() => {});
  }

  private openRecentlyClosedEntry_(id: number, isTab: boolean) {
    this.tabSearchApiProxy_.recordRecentlyClosedItemOpenAction(
        !!this.searchText_, isTab);
    // Ignore rejections if the pipe closes before the reply arrives.
    this.apiProxy_.handler.openRecentlyClosedEntry(id).catch(() => {});
  }

  protected onItemClose_(e: Event) {
    performance.mark('tab_search:close_tab:metric_begin');
    const target =
        e.currentTarget as TabSearchItemElement | TabSearchSplitItemElement;
    const tabItem = target.data;
    const tabIndex = this.itemIndexToTabIndex_(Number(target.dataset['index']));
    this.recordMetricsForAction('CloseTab', tabIndex);
    if (tabItem instanceof SplitViewData && tabItem.tabs) {
      this.apiProxy_.handler.closeTabs(
          [tabItem.tabs[0].tabId, tabItem.tabs[1].tabId]);
      this.announceA11y_(loadTimeData.getString('a11ySplitViewClosed'));
    } else if (tabItem instanceof TabData) {
      this.apiProxy_.handler.closeTab(tabItem.tab.tabId);
      this.announceA11y_(loadTimeData.getString('a11yTabClosed'));
    }
    listenOnce(this.$.tabsList, 'rendered-items-changed', () => {
      performance.mark('tab_search:close_tab:metric_end');
    });
  }

  protected onItemKeydown_(e: KeyboardEvent) {
    if (e.key !== 'Enter' && e.key !== ' ') {
      return;
    }

    e.stopPropagation();
    e.preventDefault();

    const target =
        e.currentTarget as TabSearchItemElement | TabSearchGroupItemElement;
    const itemData = target.data;
    const tabIndex = this.itemIndexToTabIndex_(Number(target.dataset['index']));
    this.tabItemAction_(itemData, tabIndex);
  }

  private tabsChanged_(profileData: ProfileData) {
    this.tabGroupsMap_ = profileData.tabGroups.reduce((map, tabGroup) => {
      map.set(tokenToString(tabGroup.id), tabGroup);
      return map;
    }, new Map());

    const openTabsList: Array<TabData|SplitViewData> = [];
    for (const window of profileData.windows) {
      const splitTabsMap = new Map<string, Tab[]>();
      const nonSplitTabs: Tab[] = [];

      for (const tab of window.tabs) {
        if (tab.splitId) {
          const splitIdStr = tokenToString(tab.splitId);
          if (!splitTabsMap.has(splitIdStr)) {
            splitTabsMap.set(splitIdStr, []);
          }
          splitTabsMap.get(splitIdStr)!.push(tab);
        } else {
          nonSplitTabs.push(tab);
        }
      }

      for (const [_, tabs] of splitTabsMap) {
        if (tabs.length === 2) {
          const splitViewData = new SplitViewData({
            tabs: [tabs[0]!, tabs[1]!],
          });
          splitViewData.inActiveWindow = window.active;
          this.updateSplitViewTabGroup_(splitViewData, this.tabGroupsMap_);
          openTabsList.push(splitViewData);
        } else {
          for (const tab of tabs) {
            nonSplitTabs.push(tab);
          }
        }
      }

      for (const tab of nonSplitTabs) {
        openTabsList.push(this.tabData_(
            tab, window.active, TabItemType.OPEN_TAB, this.tabGroupsMap_));
      }
    }
    this.openTabs_ = openTabsList;

    const recentlyClosedSplitViews =
        (profileData.recentlyClosedSplitViews || []).map(splitView => {
          const splitViewData = new SplitViewData({splitView});
          this.updateSplitViewTabGroup_(splitViewData, this.tabGroupsMap_);
          return splitViewData;
        });

    const recentlyClosedTabsFiltered =
        profileData.recentlyClosedTabs.filter(tab => !tab.splitId);

    this.recentlyClosedTabs_ = [
      ...recentlyClosedTabsFiltered.map(
          tab => this.tabData_(
              tab, false, TabItemType.RECENTLY_CLOSED_TAB, this.tabGroupsMap_)),
      ...recentlyClosedSplitViews,
    ];

    this.recentlyClosedTabGroups_ =
        profileData.recentlyClosedTabGroups.map(tabGroup => {
          const tabGroupData = new TabGroupData(tabGroup);
          tabGroupData.a11yTypeText =
              loadTimeData.getString('a11yRecentlyClosedTabGroup');
          return tabGroupData;
        });
    this.recentlyClosedTitleItem_.expanded =
        profileData.recentlyClosedSectionExpanded;

    this.$.tabsList.expandedList = profileData.recentlyClosedSectionExpanded;

    this.updateFilteredTabs_();
  }

  protected getAriaActivedescendant_() {
    if (this.activeDescendantEnabled_) {
      return this.activeSelectionId_;
    }

    return undefined;
  }

  protected onItemFocus_(e: Event) {
    // Ensure that when a TabSearchItem receives focus, it becomes the selected
    // item in the list.
    const target =
        e.currentTarget as TabSearchItemElement | TabSearchGroupItemElement;
    const index = Number(target.dataset['index']);
    this.$.tabsList.setSelected(index);
  }

  private getTitleItemFromTitle_(title: string): TitleItem {
    const item = [
      this.mediaTabsTitleItem_,
      this.openTabsTitleItem_,
      this.recentlyClosedTitleItem_,
    ].find(item => item.title === title);
    assert(item);
    return item;
  }

  protected async onTitleExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    // Instead of relying on two-way binding to update the `expanded` property,
    // we update the value directly as the `expanded-changed` event takes place
    // before a two way bound property update and we need the TitleItem
    // instance to reflect the updated state prior to calling the
    // updateFilteredTabs_ function.
    const expanded = e.detail.value;
    const target = e.currentTarget as HTMLElement;
    const title = target.dataset['title'];
    const index = Number(target.dataset['index']);
    assert(title);
    const titleItem = this.getTitleItemFromTitle_(title);
    if (titleItem.expanded === expanded) {
      return;
    }
    titleItem.expanded = expanded;
    this.apiProxy_.handler.saveRecentlyClosedExpandedPref(expanded);

    this.$.tabsList.toggleAttribute('expanded-list', expanded);

    e.stopPropagation();
    await this.updateFilteredTabs_();

    // If a section's title item is the last visible element in the list and the
    // list's height is at its maximum, it will not be evident to the user that
    // on expanding the section there are now section tab items available. By
    // ensuring the first element of the section is visible, we can avoid this
    // confusion.
    if (expanded) {
      this.$.tabsList.scrollIndexIntoView(index + 1);
    }
  }

  /**
   * Handles key events when the search field has focus.
   */
  protected onSearchKeydown_(e: KeyboardEvent) {
    // In the event the search field has focus and the first item in the list is
    // selected and we receive a Shift+Tab navigation event, ensure All DOM
    // items are available so that the focus can transfer to the last item in
    // the list.
    if (e.shiftKey && e.key === 'Tab' && this.getSelectedTabIndex() === 0) {
      this.$.tabsList.ensureAllDomItemsAvailable();
      return;
    }

    // Do not interfere with the search field's management of text selection
    // that relies on the Shift key.
    if (e.shiftKey) {
      return;
    }

    if (this.$.tabsList.selected === -1) {
      // No tabs matching the search text criteria.
      return;
    }

    if (e.key === 'ArrowRight' || e.key === 'ArrowLeft') {
      this.activeDescendantEnabled_ = false;
    }

    // <if expr="is_macosx">
    const lowerKey = e.key.toLowerCase();

    if (e.ctrlKey && (lowerKey === 'n' || lowerKey === 'p')) {
      const mappedKey = lowerKey === 'n' ? 'ArrowDown' : 'ArrowUp';

      this.activeDescendantEnabled_ = true;
      this.$.tabsList.navigate(mappedKey);

      e.stopPropagation();
      e.preventDefault();
      return;
    }
    // </if>

    if (selectorNavigationKeys.includes(e.key)) {
      this.activeDescendantEnabled_ = true;
      this.$.tabsList.navigate(e.key);

      e.stopPropagation();
      e.preventDefault();

    } else if (e.key === 'Enter') {
      const selectedItem =
          this.$.tabsList.selectedItem as TabSearchItemElement |
          TabSearchGroupItemElement | TabSearchSplitItemElement | null;
      if (selectedItem?.data) {
        this.tabItemAction_(selectedItem.data, this.getSelectedTabIndex());
      }
      e.stopPropagation();
    }
  }

  private announceA11y_(text: string) {
    getAnnouncerInstance().announce(text);
  }

  protected ariaLabel_(tabData: TabData|TabGroupData|SplitViewData): string {
    return ariaLabel(tabData);
  }

  private tabData_(
      tab: Tab|RecentlyClosedTab, inActiveWindow: boolean, type: TabItemType,
      tabGroupsMap: Map<string, TabGroup>): TabData {
    const tabData = new TabData(
        tab, type, getDisplayHostnameForUrl(new URL(normalizeURL(tab.url))));

    if (tab.groupId) {
      tabData.tabGroup = tabGroupsMap.get(tokenToString(tab.groupId));
    }
    if (type === TabItemType.OPEN_TAB) {
      tabData.inActiveWindow = inActiveWindow;
    }

    tabData.a11yTypeText = loadTimeData.getString(
        type === TabItemType.OPEN_TAB ? 'a11yOpenTab' :
                                        'a11yRecentlyClosedTab');

    return tabData;
  }

  private updateSplitViewTabGroup_(
      splitViewData: SplitViewData, tabGroupsMap: Map<string, TabGroup>) {
    let groupId = null;
    if (splitViewData.tabs) {
      groupId = splitViewData.tabs[0].groupId || splitViewData.tabs[1].groupId;
    } else if (splitViewData.splitView) {
      groupId = splitViewData.splitView.groupId;
    }
    if (groupId) {
      splitViewData.tabGroup = tabGroupsMap.get(tokenToString(groupId));
    } else {
      splitViewData.tabGroup = undefined;
    }
  }

  private getRecentlyClosedItemLastActiveTime_(itemData: ItemData) {
    if (itemData instanceof SplitViewData &&
        itemData.type === TabItemType.RECENTLY_CLOSED_SPLIT) {
      return itemData.splitView!.lastActiveTime;
    }

    if (itemData.type === TabItemType.RECENTLY_CLOSED_TAB &&
        itemData instanceof TabData) {
      return (itemData.tab as RecentlyClosedTab).lastActiveTime;
    }

    if (itemData.type === TabItemType.RECENTLY_CLOSED_TAB_GROUP &&
        itemData instanceof TabGroupData) {
      return (itemData.tabGroup).lastActiveTime;
    }

    throw new Error('ItemData provided is invalid.');
  }

  private async updateFilteredTabs_() {
    this.openTabs_.sort((a, b) => {
      const tabA = (a instanceof TabData ? a.tab : a.tabs![0]) as Tab;
      const tabB = (b instanceof TabData ? b.tab : b.tabs![0]) as Tab;
      // Move the visible tab(s) to the bottom of the list
      // because it's not likely users want to click on it.
      if (a.inActiveWindow && tabA.visible) {
        return 1;
      }
      if (b.inActiveWindow && tabB.visible) {
        return -1;
      }
      return (tabB.lastActiveTimeTicks && tabA.lastActiveTimeTicks) ?
          Number(
              tabB.lastActiveTimeTicks.internalValue -
              tabA.lastActiveTimeTicks.internalValue) :
          0;
    });

    let mediaTabs: Array<TabData|SplitViewData> = [];
    // Audio & Video section will not be added when search criteria is applied.
    // Show media tabs in Open Tabs.
    if (this.searchText_.length === 0) {
      mediaTabs = this.openTabs_.filter(tabData => {
        if (tabData instanceof TabData) {
          return tabHasMediaAlerts(tabData.tab as Tab);
        }
        if (tabData instanceof SplitViewData && tabData.tabs) {
          return tabHasMediaAlerts(tabData.tabs[0]) ||
              tabHasMediaAlerts(tabData.tabs[1]);
        }
        return false;
      });
    }

    const filteredMediaTabs = await search<TabData|SplitViewData>(
        this.searchText_, mediaTabs, this.searchOptions_);

    let filteredOpenTabs = await search<TabData|SplitViewData>(
        this.searchText_, this.openTabs_, this.searchOptions_);

    // The MRU tab that is not the active tab is either the first tab in the
    // Audio and Video section (if it exists) or the first tab in the Open Tabs
    // section.
    if (filteredOpenTabs.length > 0) {
      const firstTab = filteredOpenTabs[0]!;
      const isMedia = firstTab instanceof TabData ?
          tabHasMediaAlerts(firstTab.tab as Tab) :
          (firstTab instanceof SplitViewData && firstTab.tabs ?
               (tabHasMediaAlerts(firstTab.tabs[0]) ||
                tabHasMediaAlerts(firstTab.tabs[1])) :
               false);
      this.initiallySelectedIndex_ =
          (isMedia || filteredMediaTabs.length === 0) ?
          1 :
          filteredMediaTabs.length + 2;
    } else {
      this.initiallySelectedIndex_ = 1;
    }

    if (this.searchText_.length === 0) {
      filteredOpenTabs = filteredOpenTabs.filter(tabData => {
        if (tabData instanceof TabData) {
          return !tabHasMediaAlerts(tabData.tab as Tab);
        }
        if (tabData instanceof SplitViewData && tabData.tabs) {
          return !(
              tabHasMediaAlerts(tabData.tabs[0]) ||
              tabHasMediaAlerts(tabData.tabs[1]));
        }
        return true;
      });
    }

    this.filteredOpenTabsCount_ =
        filteredOpenTabs.length + filteredMediaTabs.length;

    const recentlyClosedItems: Array<TabData|TabGroupData|SplitViewData> =
        [...this.recentlyClosedTabs_, ...this.recentlyClosedTabGroups_];
    recentlyClosedItems.sort((a, b) => {
      const aTime = this.getRecentlyClosedItemLastActiveTime_(a);
      const bTime = this.getRecentlyClosedItemLastActiveTime_(b);

      return (bTime && aTime) ?
          Number(bTime.internalValue - aTime.internalValue) :
          0;
    });
    let filteredRecentlyClosedItems =
        await search<TabData|TabGroupData|SplitViewData>(
            this.searchText_, recentlyClosedItems, this.searchOptions_);

    // Limit the number of recently closed items to the default display count
    // when no search text has been specified. Filter out recently closed tabs
    // that belong to a recently closed tab group by default.
    const recentlyClosedTabGroupIds = this.recentlyClosedTabGroups_.reduce(
        (acc, tabGroupData) => acc.concat(tabGroupData.tabGroup.id),
        [] as Token[]);
    if (!this.searchText_.length) {
      filteredRecentlyClosedItems =
          filteredRecentlyClosedItems
              .filter(recentlyClosedItem => {
                if (recentlyClosedItem instanceof TabGroupData) {
                  return true;
                }
                if (recentlyClosedItem instanceof SplitViewData) {
                  return true;
                }

                const recentlyClosedTab = recentlyClosedItem.tab;
                return (
                    !recentlyClosedTab.groupId ||
                    !recentlyClosedTabGroupIds.some(
                        groupId =>
                            tokenEquals(groupId, recentlyClosedTab.groupId!)));
              })
              .slice(0, this.recentlyClosedDefaultItemDisplayCount_);
    }

    this.filteredOpenHeaderIndices_ = [];
    let numItems = 0;
    [filteredMediaTabs, filteredOpenTabs, filteredRecentlyClosedItems].forEach(
        list => {
          if (list.length > 0) {
            this.filteredOpenHeaderIndices_.push(numItems);
            numItems += list.length + 1;
          }
        });

    this.filteredItems_ =
        ([
          [this.mediaTabsTitleItem_, filteredMediaTabs],
          [this.openTabsTitleItem_, filteredOpenTabs],
          [this.recentlyClosedTitleItem_, filteredRecentlyClosedItems],
        ] as Array<[TitleItem, Array<TabData|TabGroupData|SplitViewData>]>)
            .reduce((acc, [sectionTitle, sectionItems]) => {
              if (sectionItems.length !== 0) {
                acc.push(sectionTitle);
                if (!sectionTitle.expandable ||
                    sectionTitle.expandable && sectionTitle.expanded) {
                  acc.push(...sectionItems);
                }
              }
              return acc;
            }, [] as Array<TitleItem|TabData|TabGroupData|SplitViewData>);
    this.searchResultText_ = this.getA11ySearchResultText_();

    // If there was no previously selected index, set the selected index to be
    // the tab index specified for initial selection; else retain the currently
    // selected index. If the list shrunk above the selected index, select the
    // last index in the list. If there are no matching results, set the
    // selected index value to none.
    await this.updateComplete;
    const tabsList = this.$.tabsList;
    await tabsList.updateComplete;
    // Only update the selection after the tab list has a chance to render
    // the newly filtered list.
    let selectedIndex = this.$.tabsList.selected;
    if (selectedIndex === NO_SELECTION) {
      selectedIndex = this.initiallySelectedIndex_;
    }
    tabsList.setSelected(
        Math.min(Math.max(selectedIndex, 0), this.lastSelectableIndex_()));
  }

  protected onSelectedChange_(
      e: CustomEvent<
          {item: (TabSearchItemElement | TabSearchGroupItemElement | null)}>) {
    const itemData = e.detail.item ? e.detail.item.data : null;
    this.activeSelectionId_ = (itemData && itemData instanceof TabData) ?
        itemData.tab.tabId.toString() :
        undefined;
  }

  protected isTitleItem_(item: TitleItem|TabData|TabGroupData|SplitViewData):
      item is TitleItem {
    return item instanceof TitleItem;
  }

  protected isTabData_(item: TitleItem|TabData|TabGroupData|SplitViewData):
      item is TabData {
    return item instanceof TabData;
  }

  protected isTabGroupData_(item: TitleItem|TabData|TabGroupData|SplitViewData):
      item is TabGroupData {
    return item instanceof TabGroupData;
  }

  protected isSplitViewData_(
      item: TitleItem|TabData|TabGroupData|
      SplitViewData): item is SplitViewData {
    return item instanceof SplitViewData;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'tab-search-page': TabSearchPageElement;
  }
}

customElements.define(TabSearchPageElement.is, TabSearchPageElement);
