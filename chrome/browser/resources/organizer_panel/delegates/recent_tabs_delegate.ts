// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../organizer_zero_state.js';

import {assert} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {TemplateResult} from '//resources/lit/v3_0/lit.rollup.js';
import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {OrganizerListSectionClient, OrganizerListSectionDelegate} from '../organizer_list_section_delegate.js';
import type {OrganizerListSectionItem} from '../organizer_list_section_item.js';
import type {OrganizerListSectionItemDescriptionPart} from '../organizer_list_section_item_description.js';
import {Action, SectionId} from '../organizer_panel.mojom-webui.js';
import type {BrowserProxy, ProfileData, RecentlyClosedSplitView, RecentlyClosedTab, RecentlyClosedTabGroup, TabsRemovedInfo} from '../tab_search.mojom-webui.js';
import {browserProxyFactory} from '../tab_search.mojom-webui.js';

import {compareTimeDescending, getHostnameOrUrl, getSplitViewPrefixIcon, getTabCountText, getTabPrefixIcon, removeListeners, tokenToString} from './tab_delegate_utils.js';

// Union type to represent all possible recently closed items (tabs, tab groups,
// split views).
export type RecentlyClosedItem =
    RecentlyClosedTab|RecentlyClosedTabGroup|RecentlyClosedSplitView;

function isTabGroup(item: RecentlyClosedItem): item is RecentlyClosedTabGroup {
  return 'color' in item;
}

function isSplitView(item: RecentlyClosedItem):
    item is RecentlyClosedSplitView {
  return 'tabUrls' in item;
}

export class RecentTabsDelegate implements
    OrganizerListSectionDelegate<RecentlyClosedItem> {
  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private client_?: OrganizerListSectionClient;
  private listenerIds_: number[] = [];
  private tabs_: RecentlyClosedTab[] = [];
  private tabGroups_: RecentlyClosedTabGroup[] = [];
  private splitViews_: RecentlyClosedSplitView[] = [];
  private items_: RecentlyClosedItem[] = [];

  init(sectionClient: OrganizerListSectionClient) {
    assert(this.listenerIds_.length === 0);
    this.client_ = sectionClient;
    const callbackRouter = this.browserProxy_.callbackRouter;
    this.listenerIds_.push(
        callbackRouter.tabsChanged.addListener((profileData: ProfileData) => {
          this.onTabsChanged_(profileData);
        }),
        callbackRouter.tabsRemoved.addListener(
            (tabsRemovedInfo: TabsRemovedInfo) => {
              this.onTabsRemoved_(tabsRemovedInfo);
            }));
  }

  destroy() {
    removeListeners(this.browserProxy_.callbackRouter, this.listenerIds_);
    this.client_ = undefined;
  }

  getId(): SectionId {
    return SectionId.kRecentlyClosed;
  }

  getHeader(): string {
    return loadTimeData.getString('recentlyClosed');
  }

  async getItems():
      Promise<Array<OrganizerListSectionItem<RecentlyClosedItem>>> {
    await this.updateItems_();
    return this.items_.map(item => this.toSectionItem_(item));
  }

  getZeroState(): TemplateResult {
    return html`<organizer-zero-state>
      ${loadTimeData.getString('noRecentlyClosedTabs')}
    </organizer-zero-state>`;
  }

  onItemClick(item: OrganizerListSectionItem<RecentlyClosedItem>):
      Promise<void> {
    const data = item.data;
    assert(data);
    if (isTabGroup(data)) {
      chrome.metricsPrivate.recordUserAction(
          'OrganizerPanel.OpenRecentlyClosedTabGroup');
    } else if (isSplitView(data)) {
      chrome.metricsPrivate.recordUserAction(
          'OrganizerPanel.OpenRecentlyClosedSplitView');
    } else {
      chrome.metricsPrivate.recordUserAction(
          'OrganizerPanel.OpenRecentlyClosedTab');
    }
    const id =
        isTabGroup(data) || isSplitView(data) ? data.sessionId : data.tabId;
    return this.browserProxy_.handler.openRecentlyClosedEntry(id);
  }

  getItemClickAction(): Action {
    return Action.kOpenRecentlyClosedEntry;
  }

  private async updateItems_() {
    const {profileData} = await this.browserProxy_.handler.getProfileData();
    this.updateFromProfileData_(profileData);
  }

  private updateFromProfileData_(profileData: ProfileData) {
    this.tabs_ = profileData.recentlyClosedTabs;
    this.tabGroups_ = profileData.recentlyClosedTabGroups;
    this.splitViews_ = profileData.recentlyClosedSplitViews;
    this.items_ = this.extractAndSortItems_();
  }

  private notifyClient_() {
    this.client_?.onItemsChanged(
        this.items_.map(item => this.toSectionItem_(item)));
  }

  private onTabsChanged_(profileData: ProfileData) {
    this.updateFromProfileData_(profileData);
    this.notifyClient_();
  }

  private onTabsRemoved_(tabsRemovedInfo: TabsRemovedInfo) {
    if (tabsRemovedInfo.recentlyClosedTabs.length === 0) {
      return;
    }

    const newTabIds =
        new Set(tabsRemovedInfo.recentlyClosedTabs.map(t => t.tabId));
    this.tabs_ = [
      ...tabsRemovedInfo.recentlyClosedTabs,
      ...this.tabs_.filter(t => !newTabIds.has(t.tabId)),
    ];

    this.items_ = this.extractAndSortItems_();
    this.notifyClient_();
  }

  private extractAndSortItems_(): RecentlyClosedItem[] {
    const groupIds =
        new Set(this.tabGroups_.map(group => tokenToString(group.id)));
    const splitViewIds =
        new Set(this.splitViews_.map(split => tokenToString(split.id)));
    const filteredTabs = this.tabs_.filter(tab => {
      return (!tab.groupId || !groupIds.has(tokenToString(tab.groupId))) &&
          (!tab.splitId || !splitViewIds.has(tokenToString(tab.splitId)));
    });

    const allItems: RecentlyClosedItem[] =
        [...filteredTabs, ...this.tabGroups_, ...this.splitViews_];
    return this.sortItems_(allItems);
  }

  private sortItems_(items: RecentlyClosedItem[]): RecentlyClosedItem[] {
    items.sort(
        (a, b) => compareTimeDescending(a.lastActiveTime, b.lastActiveTime));

    return items;
  }

  private toSectionItem_(item: RecentlyClosedItem):
      OrganizerListSectionItem<RecentlyClosedItem> {
    if (isTabGroup(item)) {
      return this.tabGroupToSectionItem_(item);
    }
    if (isSplitView(item)) {
      return this.splitViewToSectionItem_(item);
    }
    return this.tabToSectionItem_(item);
  }

  private tabToSectionItem_(tab: RecentlyClosedTab):
      OrganizerListSectionItem<RecentlyClosedItem> {
    return {
      id: tab.tabId.toString(),
      title: [tab.title],
      description: tab.lastActiveElapsedText ?
          [{text: tab.lastActiveElapsedText, matchable: false}] :
          [],
      extraSearchTerms: [getHostnameOrUrl(tab.url)],
      prefixIcon: getTabPrefixIcon(tab.url),
      data: tab,
    };
  }

  private splitViewToSectionItem_(splitView: RecentlyClosedSplitView):
      OrganizerListSectionItem<RecentlyClosedItem> {
    const description: OrganizerListSectionItemDescriptionPart[] = [];
    if (splitView.lastActiveElapsedText) {
      description.push({
        text: splitView.lastActiveElapsedText,
        matchable: false,
      });
    }
    const ariaDescription = splitView.lastActiveElapsedText ?
        [splitView.lastActiveElapsedText] :
        [];
    description.push(
        {text: splitView.tabTitles[0]!}, {text: splitView.tabTitles[1]!});

    return {
      id: splitView.sessionId.toString(),
      title: [loadTimeData.getString('splitView')],
      ariaLabel: [
        loadTimeData.getString('splitView'),
        splitView.tabTitles[0]!,
        splitView.tabTitles[1]!,
      ],
      description,
      ariaDescription,
      extraSearchTerms: splitView.tabUrls.map(url => getHostnameOrUrl(url)),
      prefixIcon: getSplitViewPrefixIcon(
          [splitView.tabUrls[0]!, splitView.tabUrls[1]!], splitView.layout),
      data: splitView,
    };
  }

  private tabGroupToSectionItem_(tabGroup: RecentlyClosedTabGroup):
      OrganizerListSectionItem<RecentlyClosedItem> {
    const tabCountText = getTabCountText(tabGroup.tabCount);
    const hasTitle = Boolean(tabGroup.title.trim());
    const title = hasTitle ? tabGroup.title : tabCountText;
    const ariaDescription: string[] = [];
    if (hasTitle) {
      ariaDescription.push(tabCountText);
    }
    if (tabGroup.lastActiveElapsedText) {
      ariaDescription.push(tabGroup.lastActiveElapsedText);
    }
    return {
      id: tabGroup.sessionId.toString(),
      title: [title],
      ariaLabel: [loadTimeData.getString('tabGroup'), title],
      description: tabGroup.lastActiveElapsedText ?
          [{text: tabGroup.lastActiveElapsedText, matchable: false}] :
          [],
      ariaDescription,
      data: tabGroup,
    };
  }
}
