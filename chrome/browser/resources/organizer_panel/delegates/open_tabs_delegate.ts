// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../icons.html.js';
import '/tab_group_shared/tab_group_dot.js';

import {assert} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {html} from '//resources/lit/v3_0/lit.rollup.js';

import {isNtpUrl} from '../organizer_favicon.js';
import type {OrganizerListSectionClient, OrganizerListSectionDelegate} from '../organizer_list_section_delegate.js';
import type {OrganizerListSectionItem, OrganizerListSectionItemIcon} from '../organizer_list_section_item.js';
import type {OrganizerListSectionItemDescriptionPart} from '../organizer_list_section_item_description.js';
import {Action, SectionId} from '../organizer_panel.mojom-webui.js';
import type {BrowserProxy, ProfileData, Tab, TabGroup, TabsRemovedInfo, TabUpdateInfo} from '../tab_search.mojom-webui.js';
import {browserProxyFactory} from '../tab_search.mojom-webui.js';
import {TabAlertState} from '../tabs.mojom-webui.js';

import {compareTimeDescending, getHostnameOrUrl, getSplitViewPrefixIcon, getTabCountText, getTabPrefixIcon, removeListeners, tokenToString} from './tab_delegate_utils.js';

// Trailing icon shown for tabs that are playing or muting audio.
const AUDIO_ICON = 'organizer-panel:volume-up';

export enum OpenTabsItemType {
  TAB = 'tab',
  SPLIT_TAB = 'split_tab',
}

interface SingleTabItem {
  type: OpenTabsItemType.TAB;
  tab: Tab;
}

interface SplitTabItem {
  type: OpenTabsItemType.SPLIT_TAB;
  tabs: [Tab, Tab];
}

export type OpenTabsItem = SingleTabItem|SplitTabItem;

export function isSplitTab(item: OpenTabsItem): item is SplitTabItem {
  return item.type === OpenTabsItemType.SPLIT_TAB;
}

function getMostRecentTab(item: OpenTabsItem): Tab {
  if (!isSplitTab(item)) {
    return item.tab;
  }
  return compareTimeDescending(
             item.tabs[0].lastActiveTimeTicks,
             item.tabs[1].lastActiveTimeTicks) > 0 ?
      item.tabs[1] :
      item.tabs[0];
}

function matchesAnyTab(
    item: OpenTabsItem, predicate: (tab: Tab) => boolean): boolean {
  return isSplitTab(item) ? item.tabs.some(predicate) : predicate(item.tab);
}

function hasAlertState(item: OpenTabsItem, state: TabAlertState): boolean {
  return matchesAnyTab(item, tab => tab.alertStates.includes(state));
}

function hasAudioAlert(item: OpenTabsItem): boolean {
  return hasAlertState(item, TabAlertState.kAudioPlaying) ||
      hasAlertState(item, TabAlertState.kAudioMuting);
}

export function isActive(item: OpenTabsItem): boolean {
  return matchesAnyTab(item, tab => tab.active);
}

export class OpenTabsDelegate implements
    OrganizerListSectionDelegate<OpenTabsItem> {
  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private client_?: OrganizerListSectionClient;
  private listenerIds_: number[] = [];
  private tabs_: Tab[] = [];
  private tabGroupsMap_: Map<string, TabGroup> = new Map();

  init(sectionClient: OrganizerListSectionClient) {
    assert(this.listenerIds_.length === 0);
    this.client_ = sectionClient;
    const callbackRouter = this.browserProxy_.callbackRouter;
    this.listenerIds_.push(
        callbackRouter.tabsChanged.addListener((profileData: ProfileData) => {
          this.onTabsChanged_(profileData);
        }),
        callbackRouter.tabUpdated.addListener(
            (tabUpdateInfo: TabUpdateInfo) => {
              this.onTabUpdated_(tabUpdateInfo);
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
    return SectionId.kOpenTabs;
  }

  getHeader(): string {
    return loadTimeData.getString('recentlyVisited');
  }

  async getItems(): Promise<Array<OrganizerListSectionItem<OpenTabsItem>>> {
    await this.updateTabs_();
    return this.getOpenTabsItems_().map(item => this.toSectionItem_(item));
  }

  onItemClick(item: OrganizerListSectionItem<OpenTabsItem>): Promise<void> {
    chrome.metricsPrivate.recordUserAction('OrganizerPanel.SwitchToTab');
    const data = item.data;
    assert(data);
    const tabId = isSplitTab(data) ? data.tabs[0].tabId : data.tab.tabId;
    return this.browserProxy_.handler.switchToTab({tabId});
  }

  getItemClickAction(): Action {
    return Action.kSwitchTab;
  }

  onItemActionButtonClicked(item: OrganizerListSectionItem<OpenTabsItem>) {
    chrome.metricsPrivate.recordUserAction('OrganizerPanel.CloseTab');
    const data = item.data;
    assert(data);
    if (isSplitTab(data)) {
      const tabIds = [data.tabs[0].tabId, data.tabs[1].tabId];
      this.browserProxy_.handler.closeTabs(tabIds);
    } else {
      this.browserProxy_.handler.closeTab(data.tab.tabId);
    }
  }

  getActionButtonClickAction(): Action {
    return Action.kCloseTab;
  }

  private async updateTabs_() {
    const startTime = performance.now();
    const {profileData} = await this.browserProxy_.handler.getProfileData();
    chrome.metricsPrivate.recordTime(
        'Tabs.Organizer.WebUI.OpenTabsDataReceived',
        Math.round(performance.now() - startTime));
    this.updateFromProfileData_(profileData);
  }

  private updateFromProfileData_(profileData: ProfileData) {
    this.tabs_ = this.extractTabs_(profileData);
    this.tabGroupsMap_ = new Map(
        profileData.tabGroups.map(group => [tokenToString(group.id), group]));
  }

  private notifyClient_() {
    this.client_?.onItemsChanged(
        this.getOpenTabsItems_().map(item => this.toSectionItem_(item)));
  }

  private onTabsChanged_(profileData: ProfileData) {
    this.updateFromProfileData_(profileData);
    this.notifyClient_();
  }

  private async onTabUpdated_(tabUpdateInfo: TabUpdateInfo) {
    const updatedTab = tabUpdateInfo.tab;
    const index = this.tabs_.findIndex(t => t.tabId === updatedTab.tabId);
    if (index !== -1) {
      this.tabs_[index] = updatedTab;
    } else {
      await this.updateTabs_();
    }
    this.notifyClient_();
  }

  private onTabsRemoved_(tabsRemovedInfo: TabsRemovedInfo) {
    const removedIds = new Set(tabsRemovedInfo.tabIds);
    this.tabs_ = this.tabs_.filter(t => !removedIds.has(t.tabId));
    this.notifyClient_();
  }

  private extractTabs_(profileData: ProfileData): Tab[] {
    const allTabs: Tab[] = [];
    for (const window of profileData.windows) {
      for (const tab of window.tabs) {
        allTabs.push(tab);
      }
    }
    return allTabs;
  }

  private getTabGroupFromItem_(item: OpenTabsItem): TabGroup|null {
    const groupId = isSplitTab(item) ?
        (item.tabs[0].groupId ?? item.tabs[1].groupId) :
        item.tab.groupId;
    if (!groupId) {
      return null;
    }
    return this.tabGroupsMap_.get(tokenToString(groupId)) ?? null;
  }

  private getTabGroupTitle_(tabGroup: TabGroup): string {
    if (tabGroup.title) {
      return tabGroup.title;
    }
    const groupIdStr = tokenToString(tabGroup.id);
    const tabCount =
        this.tabs_
            .filter(
                tab => tab.groupId && tokenToString(tab.groupId) === groupIdStr)
            .length;
    return getTabCountText(tabCount);
  }

  private getOpenTabsItems_(): OpenTabsItem[] {
    const items: OpenTabsItem[] = [];
    const splitTabsMap = new Map<string, Tab[]>();
    const nonSplitTabs: Tab[] = [];

    for (const tab of this.tabs_) {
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

    for (const tabs of splitTabsMap.values()) {
      if (tabs.length === 2) {
        items.push({
          type: OpenTabsItemType.SPLIT_TAB,
          tabs: [tabs[0]!, tabs[1]!],
        });
      } else {
        // If one tab of a split view was removed via `onTabsRemoved_`, the
        // remaining tab may still have a `splitId` until the browser clears it
        // in a subsequent update. Render any unmatched tab as a single tab.
        for (const tab of tabs) {
          items.push({
            type: OpenTabsItemType.TAB,
            tab,
          });
        }
      }
    }

    for (const tab of nonSplitTabs) {
      items.push({
        type: OpenTabsItemType.TAB,
        tab,
      });
    }

    // Tabs playing or muting audio are surfaced first, ordered by most recently
    // used. For non-audio tabs, the currently active tab is placed at the end
    // of the list so that users can more easily navigate to their other tabs,
    // and items are ordered by most recently used.
    items.sort((a, b) => {
      const audioA = hasAudioAlert(a);
      const audioB = hasAudioAlert(b);
      if (audioA !== audioB) {
        return audioA ? -1 : 1;
      }
      if (!audioA) {
        const activeA = isActive(a);
        const activeB = isActive(b);
        if (activeA !== activeB) {
          return activeA ? 1 : -1;
        }
      }
      return compareTimeDescending(
          getMostRecentTab(a).lastActiveTimeTicks,
          getMostRecentTab(b).lastActiveTimeTicks);
    });

    return items;
  }

  private toSectionItem_(item: OpenTabsItem):
      OrganizerListSectionItem<OpenTabsItem> {
    let id: string;
    let title: string[];
    let ariaLabel: string[]|undefined;
    let closeAriaLabel: string;
    let extraSearchTerms: string[];
    let prefixIcon: OrganizerListSectionItemIcon|undefined;

    if (isSplitTab(item)) {
      id = `${item.tabs[0].tabId}#${item.tabs[1].tabId}`;
      title = [loadTimeData.getString('splitView')];
      ariaLabel = [
        loadTimeData.getString('splitView'),
        item.tabs[0].title,
        item.tabs[1].title,
      ];
      closeAriaLabel = loadTimeData.getStringF(
          'closeSplitView', item.tabs[0].title, item.tabs[1].title);
      extraSearchTerms = item.tabs.map(tab => getHostnameOrUrl(tab.url));
      prefixIcon = getSplitViewPrefixIcon(
          [
            this.getFaviconUrl_(item.tabs[0]),
            this.getFaviconUrl_(item.tabs[1]),
          ],
          item.tabs[0].splitLayout);
    } else {
      id = item.tab.tabId.toString();
      title = [item.tab.title];
      closeAriaLabel = loadTimeData.getStringF('closeTab', item.tab.title);
      extraSearchTerms = [getHostnameOrUrl(item.tab.url)];
      prefixIcon = getTabPrefixIcon(this.getFaviconUrl_(item.tab));
    }

    const description: OrganizerListSectionItemDescriptionPart[] = [];
    let statusText = getMostRecentTab(item).lastActiveElapsedText;
    if (hasAlertState(item, TabAlertState.kAudioMuting)) {
      statusText = loadTimeData.getString('audioMuted');
    } else if (hasAlertState(item, TabAlertState.kAudioPlaying)) {
      statusText = loadTimeData.getString('currentlyPlaying');
    }
    if (statusText) {
      description.push({text: statusText, matchable: false});
    }

    const tabGroup = this.getTabGroupFromItem_(item);
    if (tabGroup) {
      description.push({
        text: this.getTabGroupTitle_(tabGroup),
        prefixElement: html`<tab-group-dot .color="${tabGroup.color}">
            </tab-group-dot>`,
      });
    }

    const ariaDescription =
        isSplitTab(item) ? description.map(part => part.text) : undefined;
    if (isSplitTab(item)) {
      description.push({text: item.tabs[0].title}, {text: item.tabs[1].title});
    }

    const hasAudio = hasAudioAlert(item);
    return {
      id,
      title,
      ariaLabel,
      description,
      ariaDescription,
      extraSearchTerms,
      prefixIcon,
      trailingIcon: hasAudio ? AUDIO_ICON : undefined,
      alwaysShow: hasAudio,
      hoveredActionButton: {
        icon: 'cr:close',
        ariaLabel: closeAriaLabel,
        tooltip: loadTimeData.getString('closeTabTooltip'),
      },
      data: item,
    };
  }

  // Returns the encoded tab favicon in Incognito (where chrome://favicon2
  // cannot read Incognito tab favicons) and for hidden-URL tabs like
  // uncommitted NTPs that fall back to about:blank with a non-default favicon.
  // Committed NTPs and other tabs return the tab URL so NTPs show the product
  // logo.
  private getFaviconUrl_(tab: Tab): string {
    if (!tab.url || isNtpUrl(tab.url)) {
      return tab.url;
    }
    if (tab.faviconUrl &&
        (loadTimeData.getBoolean('isIncognitoMode') ||
         (tab.url === 'about:blank' && !tab.isDefaultFavicon))) {
      return tab.faviconUrl;
    }
    return tab.url;
  }
}
