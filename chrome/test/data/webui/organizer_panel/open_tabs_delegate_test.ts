// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {browserProxyFactory, Color, isActive, isSplitTab, OpenTabsDelegate, OpenTabsItemType, OrganizerListSectionItemIconType, OrganizerPanelAction, PageHandlerRemote, SectionId, SplitTabLayout, TabAlertState, TabGroupDotSize} from 'chrome://organizer-panel.top-chrome/organizer_panel.js';
import type {OrganizerListSectionClient, OrganizerListSectionItem, PageRemote, ProfileData, Tab} from 'chrome://organizer-panel.top-chrome/organizer_panel.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {render} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createTab(overrides: Partial<Tab>): Tab {
  return Object.assign(
      {
        active: false,
        visible: false,
        faviconUrl: null,
        isDefaultFavicon: false,
        tabId: 0,
        groupId: null,
        splitId: null,
        split: false,
        splitLayout: null,
        title: '',
        url: '',
        lastActiveTime: {internalValue: 0n},
        lastActiveElapsedText: '',
        lastActiveTimeTicks: null,
        alertStates: [],
        showGroupTitle: false,
        isPinned: false,
      },
      overrides);
}

function createProfileData(tabs: Tab[]): ProfileData {
  return {
    windows: [{
      active: true,
      isHostWindow: true,
      height: WINDOW_HEIGHT,
      tabs,
    }],
    recentlyClosedTabs: [],
    recentlyClosedTabGroups: [],
    recentlyClosedSplitViews: [],
    recentlyClosedSectionExpanded: false,
    tabGroups: [],
  };
}

class TestClient implements OrganizerListSectionClient {
  items: Array<OrganizerListSectionItem<unknown>> = [];

  onItemsChanged(items: Array<OrganizerListSectionItem<unknown>>) {
    this.items = items;
  }
}

const SPLIT_TOKEN = {
  high: 10n,
  low: 20n,
};
const SPLIT_TAB_1_ID = 10;
const SPLIT_TAB_1_TITLE = 'Docs';
const SPLIT_TAB_1_URL = 'https://docs.google.com';
const SPLIT_TAB_2_ID = 11;
const SPLIT_TAB_2_TITLE = 'Sheets';
const SPLIT_TAB_2_URL = 'https://sheets.google.com';
const WINDOW_HEIGHT = 600;
const AUDIO_ICON = 'organizer-panel:volume-up';
const FAVICON_URL_1 = 'data:image/png;base64,AAAA';
const FAVICON_URL_2 = 'data:image/png;base64,BBBB';

suite('OpenTabsDelegateTest', () => {
  let mockPageHandler: PageHandlerRemote&TestMock<PageHandlerRemote>;
  let remotePage: PageRemote;
  let delegate: OpenTabsDelegate;

  const googleTab: Tab = createTab({
    tabId: 1,
    title: 'Google',
    url: 'https://www.google.com',
    lastActiveTimeTicks: {internalValue: 100n},
    lastActiveElapsedText: '10m ago',
  });

  const youtubeTab: Tab = createTab({
    tabId: 2,
    title: 'YouTube',
    url: 'https://www.youtube.com',
    lastActiveTimeTicks: {internalValue: 300n},
    lastActiveElapsedText: '1m ago',
  });

  const chromiumTab: Tab = createTab({
    tabId: 3,
    title: 'Chromium',
    url: 'https://www.chromium.org',
    lastActiveTimeTicks: {internalValue: 200n},
    lastActiveElapsedText: '5m ago',
  });

  const gmailTab: Tab = createTab({
    tabId: 4,
    title: 'Gmail',
    url: 'https://mail.google.com',
    lastActiveTimeTicks: {internalValue: 400n},
    lastActiveElapsedText: 'just now',
  });

  const musicTab: Tab = createTab({
    tabId: 5,
    title: 'Music',
    url: 'https://music.youtube.com',
    lastActiveTimeTicks: {internalValue: 50n},
    lastActiveElapsedText: '15m ago',
    alertStates: [TabAlertState.kAudioPlaying],
  });

  const mutedTab: Tab = createTab({
    tabId: 6,
    title: 'Muted video',
    url: 'https://www.netflix.com',
    lastActiveTimeTicks: {internalValue: 75n},
    lastActiveElapsedText: '12m ago',
    alertStates: [TabAlertState.kAudioMuting],
  });

  const activeTab: Tab = createTab({
    tabId: 7,
    title: 'Active Tab',
    url: 'https://active.google.com',
    lastActiveTimeTicks: {internalValue: 500n},
    lastActiveElapsedText: 'just now',
    active: true,
  });

  const mockProfileData: ProfileData = {
    windows: [
      {
        active: true,
        isHostWindow: true,
        height: WINDOW_HEIGHT,
        tabs: [googleTab, youtubeTab],
      },
      {
        active: false,
        isHostWindow: false,
        height: WINDOW_HEIGHT,
        tabs: [chromiumTab],
      },
    ],
    recentlyClosedTabs: [],
    recentlyClosedTabGroups: [],
    recentlyClosedSplitViews: [],
    recentlyClosedSectionExpanded: false,
    tabGroups: [],
  };

  setup(() => {
    loadTimeData.resetForTesting({
      audioMuted: 'Audio muted',
      closeSplitView: 'Close split view: $1, $2',
      closeTab: 'Close $1',
      closeTabTooltip: 'Close tab',
      currentlyPlaying: 'Currently playing',
      isIncognitoMode: false,
      oneTab: '1 tab',
      recentlyVisited: 'Recently visited',
      splitView: 'Split view',
      tabCount: '$1 tabs',
    });
    mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    const {instance, remote} =
        browserProxyFactory.createForTest(mockPageHandler);
    browserProxyFactory.setInstance(instance);
    remotePage = remote;

    mockPageHandler.setResultFor(
        'getProfileData', Promise.resolve({profileData: mockProfileData}));

    delegate = new OpenTabsDelegate();
  });

  test('returns id and header', () => {
    assertEquals(SectionId.kOpenTabs, delegate.getId());
    assertEquals('Recently visited', delegate.getHeader());
    assertEquals(
        OrganizerPanelAction.kSwitchTab, delegate.getItemClickAction());
    assertEquals(
        OrganizerPanelAction.kCloseTab, delegate.getActionButtonClickAction());
  });

  test('returns tabs sorted by MRU across windows', async () => {
    const items = await delegate.getItems();
    assertDeepEquals(
        [youtubeTab.title, chromiumTab.title, googleTab.title],
        items.map(item => item.title[0]));
  });

  test('populates section item fields for a tab', async () => {
    const items = await delegate.getItems();
    const item = items[0]!;
    assertEquals(youtubeTab.tabId.toString(), item.id);
    assertDeepEquals([youtubeTab.title], item.title);
    assertDeepEquals(
        [{text: youtubeTab.lastActiveElapsedText, matchable: false}],
        item.description);
    assertDeepEquals(['www.youtube.com'], item.extraSearchTerms);
    assertDeepEquals(
        {type: OrganizerListSectionItemIconType.FAVICON, url: youtubeTab.url},
        item.prefixIcon);
    assertEquals('cr:close', item.hoveredActionButton?.icon);
    assertEquals(
        `Close ${youtubeTab.title}`, item.hoveredActionButton?.ariaLabel);
    assertEquals('Close tab', item.hoveredActionButton?.tooltip);
    assertDeepEquals({type: OpenTabsItemType.TAB, tab: youtubeTab}, item.data);
  });

  test('ignores tab favicon URLs for regular tabs', async () => {
    const tab = createTab({
      tabId: 1,
      url: 'https://www.google.com',
      faviconUrl: FAVICON_URL_1,
      lastActiveTimeTicks: {internalValue: 200n},
    });
    const internalTab = createTab({
      tabId: 2,
      url: 'chrome://crashes/',
      faviconUrl: FAVICON_URL_1,
      lastActiveTimeTicks: {internalValue: 150n},
    });
    const blankTab = createTab({
      tabId: 3,
      url: 'about:blank',
      faviconUrl: FAVICON_URL_1,
      isDefaultFavicon: true,
      lastActiveTimeTicks: {internalValue: 100n},
    });
    const splitTab1 = createTab({
      tabId: SPLIT_TAB_1_ID,
      url: SPLIT_TAB_1_URL,
      faviconUrl: FAVICON_URL_1,
      split: true,
      splitId: SPLIT_TOKEN,
      splitLayout: SplitTabLayout.kSideBySide,
      lastActiveTimeTicks: {internalValue: 50n},
    });
    const splitTab2 = createTab({
      tabId: SPLIT_TAB_2_ID,
      url: SPLIT_TAB_2_URL,
      faviconUrl: FAVICON_URL_2,
      split: true,
      splitId: SPLIT_TOKEN,
      splitLayout: SplitTabLayout.kSideBySide,
    });
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData:
          createProfileData([tab, internalTab, blankTab, splitTab1, splitTab2]),
    }));

    const items = await delegate.getItems();
    assertEquals(4, items.length);
    assertDeepEquals(
        {type: OrganizerListSectionItemIconType.FAVICON, url: tab.url},
        items[0]!.prefixIcon);
    assertDeepEquals(
        {type: OrganizerListSectionItemIconType.FAVICON, url: internalTab.url},
        items[1]!.prefixIcon);
    assertDeepEquals(
        {type: OrganizerListSectionItemIconType.FAVICON, url: blankTab.url},
        items[2]!.prefixIcon);
    assertDeepEquals(
        {
          type: OrganizerListSectionItemIconType.STACKED_FAVICONS,
          urls: [SPLIT_TAB_1_URL, SPLIT_TAB_2_URL],
          stackVertically: false,
        },
        items[3]!.prefixIcon);
  });

  test(
      'passes tab favicon URL for about:blank tabs with a non-default favicon',
      async () => {
        const uncommittedNtp = createTab({
          tabId: 1,
          url: 'about:blank',
          faviconUrl: FAVICON_URL_1,
          isDefaultFavicon: false,
        });
        mockPageHandler.setResultFor('getProfileData', Promise.resolve({
          profileData: createProfileData([uncommittedNtp]),
        }));

        const items = await delegate.getItems();
        assertEquals(1, items.length);
        assertDeepEquals(
            {
              type: OrganizerListSectionItemIconType.FAVICON,
              url: FAVICON_URL_1,
            },
            items[0]!.prefixIcon);
      });

  test('passes tab favicon URLs to prefix icons in Incognito', async () => {
    loadTimeData.overrideValues({isIncognitoMode: true});
    const tab = createTab({
      tabId: 1,
      url: 'https://www.google.com',
      faviconUrl: FAVICON_URL_1,
    });
    const splitTab1 = createTab({
      tabId: SPLIT_TAB_1_ID,
      url: SPLIT_TAB_1_URL,
      split: true,
      splitId: SPLIT_TOKEN,
      splitLayout: SplitTabLayout.kSideBySide,
      lastActiveTimeTicks: {internalValue: 100n},
    });
    const splitTab2 = createTab({
      tabId: SPLIT_TAB_2_ID,
      url: SPLIT_TAB_2_URL,
      faviconUrl: FAVICON_URL_2,
      split: true,
      splitId: SPLIT_TOKEN,
      splitLayout: SplitTabLayout.kSideBySide,
    });
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData: createProfileData([tab, splitTab1, splitTab2]),
    }));

    const items = await delegate.getItems();
    assertEquals(2, items.length);
    assertDeepEquals(
        {
          type: OrganizerListSectionItemIconType.STACKED_FAVICONS,
          urls: [SPLIT_TAB_1_URL, FAVICON_URL_2],
          stackVertically: false,
        },
        items[0]!.prefixIcon);
    assertDeepEquals(
        {
          type: OrganizerListSectionItemIconType.FAVICON,
          url: FAVICON_URL_1,
        },
        items[1]!.prefixIcon);
  });

  test('uses the tab URL for NTP prefix icons in Incognito', async () => {
    loadTimeData.overrideValues({isIncognitoMode: true});
    const ntpTab = createTab({
      tabId: 1,
      url: 'chrome://newtab/',
      faviconUrl: FAVICON_URL_1,
    });
    const splitNtpUrl =
        'chrome://tab-search.top-chrome/split_new_tab_page.html';
    const splitTab1 = createTab({
      tabId: SPLIT_TAB_1_ID,
      url: splitNtpUrl,
      faviconUrl: FAVICON_URL_1,
      split: true,
      splitId: SPLIT_TOKEN,
      splitLayout: SplitTabLayout.kSideBySide,
      lastActiveTimeTicks: {internalValue: 100n},
    });
    const splitTab2 = createTab({
      tabId: SPLIT_TAB_2_ID,
      url: SPLIT_TAB_2_URL,
      faviconUrl: FAVICON_URL_2,
      split: true,
      splitId: SPLIT_TOKEN,
      splitLayout: SplitTabLayout.kSideBySide,
    });
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData: createProfileData([ntpTab, splitTab1, splitTab2]),
    }));

    const items = await delegate.getItems();
    assertEquals(2, items.length);
    assertDeepEquals(
        {
          type: OrganizerListSectionItemIconType.STACKED_FAVICONS,
          urls: [splitNtpUrl, FAVICON_URL_2],
          stackVertically: false,
        },
        items[0]!.prefixIcon);
    assertDeepEquals(
        {type: OrganizerListSectionItemIconType.FAVICON, url: ntpTab.url},
        items[1]!.prefixIcon);
  });

  test(
      'passes favicon URL of the split view tab with a URL in Incognito',
      async () => {
        loadTimeData.overrideValues({isIncognitoMode: true});
        const splitTab1 = createTab({
          tabId: SPLIT_TAB_1_ID,
          faviconUrl: FAVICON_URL_1,
          split: true,
          splitId: SPLIT_TOKEN,
        });
        const splitTab2 = createTab({
          tabId: SPLIT_TAB_2_ID,
          url: SPLIT_TAB_2_URL,
          faviconUrl: FAVICON_URL_2,
          split: true,
          splitId: SPLIT_TOKEN,
        });
        mockPageHandler.setResultFor('getProfileData', Promise.resolve({
          profileData: createProfileData([splitTab1, splitTab2]),
        }));

        const items = await delegate.getItems();
        assertEquals(1, items.length);
        assertDeepEquals(
            {
              type: OrganizerListSectionItemIconType.FAVICON,
              url: FAVICON_URL_2,
            },
            items[0]!.prefixIcon);
      });

  test('sorts tabs with audio alerts first with an audio icon', async () => {
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData:
          createProfileData([googleTab, musicTab, youtubeTab, mutedTab]),
    }));

    const items = await delegate.getItems();
    assertEquals(4, items.length);

    // Audio tabs come first, ordered by MRU within the audio group.
    assertDeepEquals([mutedTab.title], items[0]!.title);
    assertEquals(AUDIO_ICON, items[0]!.trailingIcon);
    assertTrue(!!items[0]!.alwaysShow);
    assertDeepEquals(
        [{text: 'Audio muted', matchable: false}], items[0]!.description);
    assertDeepEquals([musicTab.title], items[1]!.title);
    assertEquals(AUDIO_ICON, items[1]!.trailingIcon);
    assertTrue(!!items[1]!.alwaysShow);
    assertDeepEquals(
        [{text: 'Currently playing', matchable: false}], items[1]!.description);

    // Remaining tabs keep their MRU order and have no trailing icon.
    assertDeepEquals([youtubeTab.title], items[2]!.title);
    assertEquals(undefined, items[2]!.trailingIcon);
    assertFalse(!!items[2]!.alwaysShow);
    assertDeepEquals([googleTab.title], items[3]!.title);
    assertEquals(undefined, items[3]!.trailingIcon);
    assertFalse(!!items[3]!.alwaysShow);
  });

  test('shows the audio icon when one split view tab plays audio', async () => {
    const splitTab1 = createTab({
      tabId: SPLIT_TAB_1_ID,
      title: SPLIT_TAB_1_TITLE,
      url: SPLIT_TAB_1_URL,
      split: true,
      splitId: SPLIT_TOKEN,
      lastActiveTimeTicks: {internalValue: 10n},
      lastActiveElapsedText: '7m ago',
    });
    const splitTab2 = createTab({
      tabId: SPLIT_TAB_2_ID,
      title: SPLIT_TAB_2_TITLE,
      url: SPLIT_TAB_2_URL,
      split: true,
      splitId: SPLIT_TOKEN,
      lastActiveTimeTicks: {internalValue: 20n},
      lastActiveElapsedText: '3m ago',
      alertStates: [TabAlertState.kAudioPlaying],
    });

    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData: createProfileData([googleTab, splitTab1, splitTab2]),
    }));

    const items = await delegate.getItems();
    assertEquals(2, items.length);

    assertTrue(isSplitTab(items[0]!.data!));
    assertEquals(AUDIO_ICON, items[0]!.trailingIcon);
    assertDeepEquals(
        [
          {text: 'Currently playing', matchable: false},
          {text: SPLIT_TAB_1_TITLE},
          {text: SPLIT_TAB_2_TITLE},
        ],
        items[0]!.description);
    assertDeepEquals([googleTab.title], items[1]!.title);
    assertEquals(undefined, items[1]!.trailingIcon);
  });

  test('sorts currently active tab to the end of the list', async () => {
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData:
          createProfileData([googleTab, activeTab, youtubeTab, chromiumTab]),
    }));

    const items = await delegate.getItems();
    assertEquals(4, items.length);

    // Other tabs are sorted by MRU recency.
    assertDeepEquals([youtubeTab.title], items[0]!.title);
    assertDeepEquals([chromiumTab.title], items[1]!.title);
    assertDeepEquals([googleTab.title], items[2]!.title);

    // The currently active tab is at the end despite being the most recent.
    assertDeepEquals([activeTab.title], items[3]!.title);
    assertDeepEquals(
        {type: OpenTabsItemType.TAB, tab: activeTab}, items[3]!.data);
    assertTrue(isActive(items[3]!.data!));
  });

  test('sorts active split view tab to the end of the list', async () => {
    const splitTab1 = createTab({
      tabId: SPLIT_TAB_1_ID,
      title: SPLIT_TAB_1_TITLE,
      url: SPLIT_TAB_1_URL,
      split: true,
      splitId: SPLIT_TOKEN,
      lastActiveTimeTicks: {internalValue: 500n},
      active: true,
    });
    const splitTab2 = createTab({
      tabId: SPLIT_TAB_2_ID,
      title: SPLIT_TAB_2_TITLE,
      url: SPLIT_TAB_2_URL,
      split: true,
      splitId: SPLIT_TOKEN,
      lastActiveTimeTicks: {internalValue: 450n},
    });

    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData:
          createProfileData([googleTab, youtubeTab, splitTab1, splitTab2]),
    }));

    const items = await delegate.getItems();
    assertEquals(3, items.length);

    assertDeepEquals([youtubeTab.title], items[0]!.title);
    assertDeepEquals([googleTab.title], items[1]!.title);
    assertDeepEquals([loadTimeData.getString('splitView')], items[2]!.title);
    assertTrue(isSplitTab(items[2]!.data!));
    assertTrue(isActive(items[2]!.data));
  });

  test(
      'sorts active tab with audio alert to the top of the list', async () => {
        const activeAudioTab = createTab({
          tabId: 8,
          title: 'Active Audio Tab',
          url: 'https://active.youtube.com',
          lastActiveTimeTicks: {internalValue: 600n},
          active: true,
          alertStates: [TabAlertState.kAudioPlaying],
        });

        mockPageHandler.setResultFor('getProfileData', Promise.resolve({
          profileData: createProfileData(
              [googleTab, musicTab, youtubeTab, activeAudioTab]),
        }));

        const items = await delegate.getItems();
        assertEquals(4, items.length);

        // Audio tabs come first, ordered by MRU. Active audio tab is the most
        // recent so it comes first.
        assertDeepEquals([activeAudioTab.title], items[0]!.title);
        assertEquals(AUDIO_ICON, items[0]!.trailingIcon);
        assertTrue(isActive(items[0]!.data!));

        assertDeepEquals([musicTab.title], items[1]!.title);
        assertEquals(AUDIO_ICON, items[1]!.trailingIcon);

        // Remaining non-active tabs in MRU order.
        assertDeepEquals([youtubeTab.title], items[2]!.title);
        assertDeepEquals([googleTab.title], items[3]!.title);
      });

  test(
      'sorts active split view tab with audio alert to the top of the list',
      async () => {
        const splitTab1 = createTab({
          tabId: SPLIT_TAB_1_ID,
          title: SPLIT_TAB_1_TITLE,
          url: SPLIT_TAB_1_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          lastActiveTimeTicks: {internalValue: 500n},
          active: true,
          alertStates: [TabAlertState.kAudioPlaying],
        });
        const splitTab2 = createTab({
          tabId: SPLIT_TAB_2_ID,
          title: SPLIT_TAB_2_TITLE,
          url: SPLIT_TAB_2_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          lastActiveTimeTicks: {internalValue: 450n},
        });

        mockPageHandler.setResultFor('getProfileData', Promise.resolve({
          profileData:
              createProfileData([googleTab, youtubeTab, splitTab1, splitTab2]),
        }));

        const items = await delegate.getItems();
        assertEquals(3, items.length);

        // Active split view tab with audio comes first.
        assertDeepEquals(
            [loadTimeData.getString('splitView')], items[0]!.title);
        assertEquals(AUDIO_ICON, items[0]!.trailingIcon);
        assertTrue(isSplitTab(items[0]!.data!));
        assertTrue(isActive(items[0]!.data));

        // Remaining non-active tabs in MRU order.
        assertDeepEquals([youtubeTab.title], items[1]!.title);
        assertDeepEquals([googleTab.title], items[2]!.title);
      });

  test('notifies client when tabs are changed', async () => {
    const client = new TestClient();
    delegate.init(client);

    // Initial fetch to populate delegate tabs
    await delegate.getItems();

    const updatedProfileData: ProfileData = {
      windows: [
        {
          active: true,
          isHostWindow: true,
          height: 600,
          tabs: [googleTab, gmailTab],
        },
      ],
      recentlyClosedTabs: [],
      recentlyClosedTabGroups: [],
      recentlyClosedSplitViews: [],
      recentlyClosedSectionExpanded: false,
      tabGroups: [],
    };

    remotePage.tabsChanged(updatedProfileData);
    await microtasksFinished();

    assertEquals(2, client.items.length);
    assertDeepEquals([gmailTab.title], client.items[0]!.title);
    assertDeepEquals([googleTab.title], client.items[1]!.title);
  });

  test('notifies client when a tab is updated', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    const updatedTab = createTab({
      tabId: 1,
      title: 'Google Search Updated',
      url: 'https://www.google.com/search?q=test',
      lastActiveTimeTicks: {internalValue: 100n},
      lastActiveElapsedText: 'just now',
    });

    remotePage.tabUpdated({
      inActiveWindow: true,
      inHostWindow: true,
      tab: updatedTab,
    });
    await microtasksFinished();

    assertEquals(3, client.items.length);
    assertDeepEquals([updatedTab.title], client.items[2]!.title);
    assertDeepEquals(
        {text: updatedTab.lastActiveElapsedText, matchable: false},
        client.items[2]!.description?.[0]);
  });

  test('notifies client when tabs are removed', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    remotePage.tabsRemoved({
      tabIds: [youtubeTab.tabId],
      recentlyClosedTabs: [],
    });
    await microtasksFinished();

    assertEquals(2, client.items.length);
    assertDeepEquals([chromiumTab.title], client.items[0]!.title);
    assertDeepEquals([googleTab.title], client.items[1]!.title);
  });

  test('switches to tab when an item is clicked', async () => {
    const client = new TestClient();
    delegate.init(client);

    const items = await delegate.getItems();
    assertEquals(3, items.length);

    delegate.onItemClick(items[1]!);

    assertEquals(1, mockPageHandler.getCallCount('switchToTab'));
    const args = mockPageHandler.getArgs('switchToTab')[0];
    assertEquals(chromiumTab.tabId, args.tabId);
  });

  test('closes tab when action button is clicked', async () => {
    const client = new TestClient();
    delegate.init(client);

    const items = await delegate.getItems();
    assertEquals(3, items.length);

    delegate.onItemActionButtonClicked(items[1]!);

    assertEquals(1, mockPageHandler.getCallCount('closeTab'));
    const args = mockPageHandler.getArgs('closeTab')[0];
    assertEquals(chromiumTab.tabId, args);
  });

  test('changes split view item ID when a tab is swapped', async () => {
    const splitTab1 =
        createTab({tabId: SPLIT_TAB_1_ID, split: true, splitId: SPLIT_TOKEN});
    const splitTab2 =
        createTab({tabId: SPLIT_TAB_2_ID, split: true, splitId: SPLIT_TOKEN});
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData: createProfileData([splitTab1, splitTab2]),
    }));
    const [item] = await delegate.getItems();
    assertTrue(!!item);

    const swappedTab = createTab({
      tabId: SPLIT_TAB_2_ID + 1,
      split: true,
      splitId: SPLIT_TOKEN,
    });
    mockPageHandler.setResultFor('getProfileData', Promise.resolve({
      profileData: createProfileData([splitTab1, swappedTab]),
    }));
    const [swappedItem] = await delegate.getItems();
    assertTrue(!!swappedItem);

    assertNotEquals(item.id, swappedItem.id);
  });

  test(
      'returns split view tabs with stacked favicons icon and orientation',
      async () => {
        const splitTab1ElapsedText = '3m ago';
        const splitTab2ElapsedText = '7m ago';

        const splitTab1 = createTab({
          tabId: SPLIT_TAB_1_ID,
          title: SPLIT_TAB_1_TITLE,
          url: SPLIT_TAB_1_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          splitLayout: SplitTabLayout.kSideBySide,
          lastActiveTimeTicks: {internalValue: 250n},
          lastActiveElapsedText: splitTab1ElapsedText,
        });
        const splitTab2 = createTab({
          tabId: SPLIT_TAB_2_ID,
          title: SPLIT_TAB_2_TITLE,
          url: SPLIT_TAB_2_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          splitLayout: SplitTabLayout.kSideBySide,
          lastActiveTimeTicks: {internalValue: 150n},
          lastActiveElapsedText: splitTab2ElapsedText,
        });

        const splitProfileData: ProfileData =
            createProfileData([splitTab1, splitTab2]);

        mockPageHandler.setResultFor(
            'getProfileData', Promise.resolve({profileData: splitProfileData}));

        const items = await delegate.getItems();
        assertEquals(1, items.length);

        const item = items[0]!;
        assertEquals(`${SPLIT_TAB_1_ID}#${SPLIT_TAB_2_ID}`, item.id);
        assertDeepEquals([loadTimeData.getString('splitView')], item.title);
        assertDeepEquals(
            [
              loadTimeData.getString('splitView'),
              SPLIT_TAB_1_TITLE,
              SPLIT_TAB_2_TITLE,
            ],
            item.ariaLabel);
        assertEquals(3, item.description?.length);
        assertDeepEquals(
            {text: splitTab1ElapsedText, matchable: false},
            item.description?.[0]);
        assertDeepEquals({text: SPLIT_TAB_1_TITLE}, item.description?.[1]);
        assertDeepEquals({text: SPLIT_TAB_2_TITLE}, item.description?.[2]);
        assertDeepEquals([splitTab1ElapsedText], item.ariaDescription);
        assertDeepEquals(
            ['docs.google.com', 'sheets.google.com'], item.extraSearchTerms);
        assertDeepEquals(
            {
              type: OrganizerListSectionItemIconType.STACKED_FAVICONS,
              urls: [SPLIT_TAB_1_URL, SPLIT_TAB_2_URL],
              stackVertically: false,
            },
            item.prefixIcon);

        assertTrue(isSplitTab(item.data!));
        assertDeepEquals(
            {
              type: OpenTabsItemType.SPLIT_TAB,
              tabs: [splitTab1, splitTab2],
            },
            item.data);
      });

  test(
      'passes vertical stacking orientation for stacked split view tabs',
      async () => {
        const splitTab1 = createTab({
          tabId: SPLIT_TAB_1_ID,
          title: SPLIT_TAB_1_TITLE,
          url: SPLIT_TAB_1_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          splitLayout: SplitTabLayout.kStacked,
        });
        const splitTab2 = createTab({
          tabId: SPLIT_TAB_2_ID,
          title: SPLIT_TAB_2_TITLE,
          url: SPLIT_TAB_2_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          splitLayout: SplitTabLayout.kStacked,
        });

        const splitProfileData: ProfileData =
            createProfileData([splitTab1, splitTab2]);

        mockPageHandler.setResultFor(
            'getProfileData', Promise.resolve({profileData: splitProfileData}));

        const items = await delegate.getItems();
        assertEquals(1, items.length);

        assertDeepEquals(
            {
              type: OrganizerListSectionItemIconType.STACKED_FAVICONS,
              urls: [SPLIT_TAB_1_URL, SPLIT_TAB_2_URL],
              stackVertically: true,
            },
            items[0]!.prefixIcon);
      });

  test('switches to first tab when split view item is clicked', async () => {
    const splitTab1 = createTab({
      tabId: SPLIT_TAB_1_ID,
      title: SPLIT_TAB_1_TITLE,
      url: SPLIT_TAB_1_URL,
      split: true,
      splitId: SPLIT_TOKEN,
    });
    const splitTab2 = createTab({
      tabId: SPLIT_TAB_2_ID,
      title: SPLIT_TAB_2_TITLE,
      url: SPLIT_TAB_2_URL,
      split: true,
      splitId: SPLIT_TOKEN,
    });

    const splitProfileData: ProfileData =
        createProfileData([splitTab1, splitTab2]);

    mockPageHandler.setResultFor(
        'getProfileData', Promise.resolve({profileData: splitProfileData}));

    const items = await delegate.getItems();
    assertEquals(1, items.length);

    delegate.onItemClick(items[0]!);

    assertEquals(1, mockPageHandler.getCallCount('switchToTab'));
    const args = mockPageHandler.getArgs('switchToTab')[0];
    assertEquals(SPLIT_TAB_1_ID, args.tabId);
  });

  test(
      'closes both tabs when split view action button is clicked', async () => {
        const splitTab1 = createTab({
          tabId: SPLIT_TAB_1_ID,
          title: SPLIT_TAB_1_TITLE,
          url: SPLIT_TAB_1_URL,
          split: true,
          splitId: SPLIT_TOKEN,
        });
        const splitTab2 = createTab({
          tabId: SPLIT_TAB_2_ID,
          title: SPLIT_TAB_2_TITLE,
          url: SPLIT_TAB_2_URL,
          split: true,
          splitId: SPLIT_TOKEN,
        });

        const splitProfileData: ProfileData =
            createProfileData([splitTab1, splitTab2]);

        mockPageHandler.setResultFor(
            'getProfileData', Promise.resolve({profileData: splitProfileData}));

        const items = await delegate.getItems();
        assertEquals(1, items.length);
        assertEquals('cr:close', items[0]!.hoveredActionButton?.icon);
        assertEquals(
            `Close split view: ${SPLIT_TAB_1_TITLE}, ${SPLIT_TAB_2_TITLE}`,
            items[0]!.hoveredActionButton?.ariaLabel);
        assertEquals('Close tab', items[0]!.hoveredActionButton?.tooltip);

        delegate.onItemActionButtonClicked(items[0]!);

        assertEquals(1, mockPageHandler.getCallCount('closeTabs'));
        const args = mockPageHandler.getArgs('closeTabs')[0];
        assertDeepEquals([SPLIT_TAB_1_ID, SPLIT_TAB_2_ID], args);
      });

  test(
      'includes tab group dot and title as the last description part',
      async () => {
        const groupId = {high: 1n, low: 2n};
        const groupedTab = createTab({
          tabId: 20,
          groupId,
          title: 'Grouped Tab',
          url: 'https://www.example.com',
          lastActiveTimeTicks: {internalValue: 500n},
          lastActiveElapsedText: '2m ago',
        });

        const profileData: ProfileData = {
          ...createProfileData([groupedTab]),
          tabGroups: [{
            id: groupId,
            color: Color.kBlue,
            title: 'Work Group',
          }],
        };
        mockPageHandler.setResultFor(
            'getProfileData', Promise.resolve({profileData}));

        const items = await delegate.getItems();
        assertEquals(1, items.length);

        const description = items[0]!.description;
        assertEquals(2, description?.length);
        assertDeepEquals({text: '2m ago', matchable: false}, description?.[0]);
        assertEquals('Work Group', description?.[1]!.text);

        const container = document.createElement('div');
        document.body.appendChild(container);
        render(description![1]!.prefixElement!, container);
        const dot = container.querySelector('tab-group-dot');
        assertTrue(!!dot);
        assertEquals(Color.kBlue, dot.color);
        assertTrue(dot.filled);
        assertEquals(TabGroupDotSize.SMALL, dot.size);
      });

  test(
      'includes tab group dot and title for grouped split view tabs',
      async () => {
        const groupId = {high: 3n, low: 4n};
        const splitTab1 = createTab({
          tabId: SPLIT_TAB_1_ID,
          groupId,
          title: SPLIT_TAB_1_TITLE,
          url: SPLIT_TAB_1_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          lastActiveTimeTicks: {internalValue: 250n},
          lastActiveElapsedText: '3m ago',
        });
        const splitTab2 = createTab({
          tabId: SPLIT_TAB_2_ID,
          groupId,
          title: SPLIT_TAB_2_TITLE,
          url: SPLIT_TAB_2_URL,
          split: true,
          splitId: SPLIT_TOKEN,
          lastActiveTimeTicks: {internalValue: 150n},
          lastActiveElapsedText: '7m ago',
        });

        const profileData: ProfileData = {
          ...createProfileData([splitTab1, splitTab2]),
          tabGroups: [{
            id: groupId,
            color: Color.kGreen,
            title: 'Split Group',
          }],
        };
        mockPageHandler.setResultFor(
            'getProfileData', Promise.resolve({profileData}));

        const items = await delegate.getItems();
        assertEquals(1, items.length);

        const description = items[0]!.description;
        assertEquals(4, description?.length);
        assertDeepEquals({text: '3m ago', matchable: false}, description?.[0]);
        assertEquals('Split Group', description?.[1]!.text);
        assertDeepEquals({text: SPLIT_TAB_1_TITLE}, description?.[2]);
        assertDeepEquals({text: SPLIT_TAB_2_TITLE}, description?.[3]);

        const container = document.createElement('div');
        document.body.appendChild(container);
        render(description![1]!.prefixElement!, container);
        const dot = container.querySelector('tab-group-dot');
        assertTrue(!!dot);
        assertEquals(Color.kGreen, dot.color);
        assertTrue(dot.filled);
        assertEquals(TabGroupDotSize.SMALL, dot.size);
      });

  test('uses tab count label when tab group has no title', async () => {
    const singleTabGroupId = {high: 5n, low: 6n};
    const multiTabGroupId = {high: 7n, low: 8n};

    const singleGroupTab = createTab({
      tabId: 30,
      groupId: singleTabGroupId,
      title: 'Single Grouped Tab',
      url: 'https://www.single.com',
      lastActiveTimeTicks: {internalValue: 500n},
      lastActiveElapsedText: '1m ago',
    });

    const multiGroupTab1 = createTab({
      tabId: 31,
      groupId: multiTabGroupId,
      title: 'Multi Grouped Tab 1',
      url: 'https://www.multi1.com',
      lastActiveTimeTicks: {internalValue: 400n},
      lastActiveElapsedText: '2m ago',
    });

    const multiGroupTab2 = createTab({
      tabId: 32,
      groupId: multiTabGroupId,
      title: 'Multi Grouped Tab 2',
      url: 'https://www.multi2.com',
      lastActiveTimeTicks: {internalValue: 300n},
      lastActiveElapsedText: '3m ago',
    });

    const profileData: ProfileData = {
      ...createProfileData([singleGroupTab, multiGroupTab1, multiGroupTab2]),
      tabGroups: [
        {
          id: singleTabGroupId,
          color: Color.kBlue,
          title: '',
        },
        {
          id: multiTabGroupId,
          color: Color.kRed,
          title: '',
        },
      ],
    };
    mockPageHandler.setResultFor(
        'getProfileData', Promise.resolve({profileData}));

    const items = await delegate.getItems();
    assertEquals(3, items.length);

    assertEquals('1 tab', items[0]!.description?.[1]!.text);
    assertEquals('2 tabs', items[1]!.description?.[1]!.text);
    assertEquals('2 tabs', items[2]!.description?.[1]!.text);
  });

  test(
      'prefers audioMuted over currentlyPlaying when both alerts are set',
      async () => {
        const mutedAndPlayingTab = createTab({
          tabId: 50,
          title: 'Muted Playing Tab',
          url: 'https://www.example.com',
          alertStates:
              [TabAlertState.kAudioPlaying, TabAlertState.kAudioMuting],
        });
        mockPageHandler.setResultFor('getProfileData', Promise.resolve({
          profileData: createProfileData([mutedAndPlayingTab]),
        }));

        const items = await delegate.getItems();
        assertEquals(1, items.length);
        assertDeepEquals(
            [{text: 'Audio muted', matchable: false}], items[0]!.description);
      });

  test('destroy removes listeners and supports re-init', async () => {
    const client = new TestClient();
    delegate.init(client);

    remotePage.tabsChanged(createProfileData([googleTab]));
    await microtasksFinished();
    assertEquals(1, client.items.length);

    delegate.destroy();
    remotePage.tabsChanged(createProfileData([googleTab, youtubeTab]));
    remotePage.tabUpdated({
      inActiveWindow: true,
      inHostWindow: true,
      tab: {...googleTab, title: 'Updated'},
    });
    remotePage.tabsRemoved({
      tabIds: [googleTab.tabId],
      recentlyClosedTabs: [],
    });
    await microtasksFinished();
    assertEquals(1, client.items.length);
    assertDeepEquals([googleTab.title], client.items[0]!.title);

    const newClient = new TestClient();
    delegate.init(newClient);
    remotePage.tabsChanged(createProfileData([googleTab, youtubeTab]));
    await microtasksFinished();
    assertEquals(2, newClient.items.length);
    assertEquals(1, client.items.length);
  });
});
