// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {Color, OrganizerListSectionItemIconType, OrganizerPanelAction, SectionId, TabGroupDotSize, tabGroupsBrowserProxyFactory, TabGroupsDelegate, TabGroupsOrganizerPageHandlerRemote} from 'chrome://organizer-panel.top-chrome/organizer_panel.js';
import type {OrganizerListSectionClient, OrganizerListSectionItem, OrganizerListSectionItemElement, TabGroup, TabGroupsOrganizerPageRemote} from 'chrome://organizer-panel.top-chrome/organizer_panel.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {assert} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {render} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

class TestClient implements OrganizerListSectionClient {
  items: Array<OrganizerListSectionItem<unknown>> = [];

  onItemsChanged(items: Array<OrganizerListSectionItem<unknown>>) {
    this.items = items;
  }
}

suite('TabGroupsDelegateTest', () => {
  let delegate: TabGroupsDelegate;
  let metrics: MetricsTracker;
  let mockHandler: TestMock<TabGroupsOrganizerPageHandlerRemote>&
      TabGroupsOrganizerPageHandlerRemote;
  let remotePage: TabGroupsOrganizerPageRemote;

  const sampleGroups: TabGroup[] = [
    {
      id: '1',
      color: Color.kBlue,
      title: 'Sample Group 1',
      isOpen: true,
      lastActiveElapsedText: '10m ago',
      lastActiveTime: {internalValue: 30n},
    },
    {
      id: '2',
      color: Color.kRed,
      title: 'Sample Group 2',
      isOpen: false,
      lastActiveElapsedText: '1h ago',
      lastActiveTime: {internalValue: 20n},
    },
    {
      id: '3',
      color: Color.kGreen,
      title: 'Sample Group 3',
      isOpen: true,
      lastActiveElapsedText: '',
      lastActiveTime: {internalValue: 10n},
    },
  ];

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();
    loadTimeData.resetForTesting({
      createTabGroup: 'Create tab group',
      openTabGroup: 'Open tab group',
      options: 'Options',
      savedTabGroup: 'Saved tab group',
      tabGroupMoreOptions: 'More options',
      tabGroupMoreOptionsWithTitle: 'More options for $1',
      tabGroups: 'Tab groups',
    });
    mockHandler = TestMock.fromClass(TabGroupsOrganizerPageHandlerRemote);
    mockHandler.setResultFor(
        'getTabGroups', Promise.resolve({tabGroups: [...sampleGroups]}));
    mockHandler.setResultFor('showContextMenu', Promise.resolve());
    const {instance, remote} =
        tabGroupsBrowserProxyFactory.createForTest(mockHandler);
    tabGroupsBrowserProxyFactory.setInstance(instance);
    remotePage = remote;

    delegate = new TabGroupsDelegate();
  });

  test('returns id and header', () => {
    assertEquals(SectionId.kTabGroups, delegate.getId());
    assertEquals('Tab groups', delegate.getHeader());
    assertEquals(
        OrganizerPanelAction.kOpenTabGroup, delegate.getItemClickAction());
  });

  test('returns tab groups', async () => {
    const items = await delegate.getItems();
    assertEquals(3, items.length);
    assertEquals('1', items[0]!.id);
    assertEquals('Sample Group 1', items[0]!.title[0]);
    assertEquals(undefined, items[0]!.ariaLabel);
    assertDeepEquals(
        [{text: '10m ago', matchable: false}], items[0]!.description);
    assertDeepEquals(['Open tab group', '10m ago'], items[0]!.ariaDescription);
    assertEquals('Sample Group 2', items[1]!.title[0]);
    assertEquals(undefined, items[1]!.ariaLabel);
    assertDeepEquals(
        [{text: '1h ago', matchable: false}], items[1]!.description);
    assertDeepEquals(['Saved tab group', '1h ago'], items[1]!.ariaDescription);
    assertEquals('Sample Group 3', items[2]!.title[0]);
    assertEquals(undefined, items[2]!.ariaLabel);
    assertEquals(undefined, items[2]!.description);
    assertDeepEquals(['Open tab group'], items[2]!.ariaDescription);
    assertEquals(undefined, items[0]!.size);
    assertEquals(1, mockHandler.getCallCount('getTabGroups'));

    assertTrue(!!items[0]!.hoveredActionButton);
    assertEquals('cr:more-vert', items[0]!.hoveredActionButton.icon);
    assertEquals(
        'More options for Sample Group 1',
        items[0]!.hoveredActionButton.ariaLabel);
    assertEquals('Options', items[0]!.hoveredActionButton.tooltip);

    const container = document.createElement('div');
    document.body.appendChild(container);
    const icon0 = items[0]!.prefixIcon;
    assert(icon0?.type === OrganizerListSectionItemIconType.ELEMENT);
    render(icon0.element, container);
    let dot = container.querySelector('tab-group-dot');
    assertTrue(!!dot);
    assertEquals(Color.kBlue, dot.color);
    assertTrue(dot.filled);
    assertEquals(TabGroupDotSize.LARGE, dot.size);

    const icon1 = items[1]!.prefixIcon;
    assert(icon1?.type === OrganizerListSectionItemIconType.ELEMENT);
    render(icon1.element, container);
    dot = container.querySelector('tab-group-dot');
    assertTrue(!!dot);
    assertEquals(Color.kRed, dot.color);
    assertFalse(dot.filled);
    assertEquals(TabGroupDotSize.LARGE, dot.size);
  });

  test('opens tab group when item is clicked', async () => {
    const items = await delegate.getItems();
    assertEquals(3, items.length);

    delegate.onItemClick(items[1]!);

    assertEquals(1, mockHandler.getCallCount('openTabGroup'));
    assertEquals(sampleGroups[1]!.id, mockHandler.getArgs('openTabGroup')[0]);
  });

  test('adds most recently active tab group to the top', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    const newGroup: TabGroup = {
      id: '4',
      color: Color.kYellow,
      title: 'Sample Group 4',
      isOpen: true,
      lastActiveElapsedText: 'just now',
      lastActiveTime: {internalValue: 40n},
    };

    remotePage.tabGroupAdded(newGroup);
    await microtasksFinished();

    assertEquals(4, client.items.length);
    assertEquals('Sample Group 4', client.items[0]!.title[0]);
    assertDeepEquals(
        [{text: 'just now', matchable: false}], client.items[0]!.description);
    assertEquals('Sample Group 1', client.items[1]!.title[0]);
    assertEquals('Sample Group 2', client.items[2]!.title[0]);
    assertEquals('Sample Group 3', client.items[3]!.title[0]);
  });

  test('adds tab group in last active time order', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    remotePage.tabGroupAdded({
      id: '4',
      color: Color.kYellow,
      title: 'Sample Group 4',
      isOpen: false,
      lastActiveElapsedText: '2h ago',
      lastActiveTime: {internalValue: 15n},
    });
    await microtasksFinished();

    assertDeepEquals(
        [
          'Sample Group 1',
          'Sample Group 2',
          'Sample Group 4',
          'Sample Group 3',
        ],
        client.items.map(item => item.title[0]));

    remotePage.tabGroupAdded({
      id: '5',
      color: Color.kPink,
      title: 'Sample Group 5',
      isOpen: true,
      lastActiveElapsedText: '5m ago',
      lastActiveTime: {internalValue: 35n},
    });
    await microtasksFinished();

    assertDeepEquals(
        [
          'Sample Group 5',
          'Sample Group 1',
          'Sample Group 2',
          'Sample Group 4',
          'Sample Group 3',
        ],
        client.items.map(item => item.title[0]));
  });

  test('removes tab group from list', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    remotePage.tabGroupRemoved('2');
    await microtasksFinished();

    assertEquals(2, client.items.length);
    assertEquals('Sample Group 1', client.items[0]!.title[0]);
    assertEquals('Sample Group 3', client.items[1]!.title[0]);
  });

  test('updates tab group in place when order is unchanged', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    const updatedGroup: TabGroup = {
      id: '2',
      color: Color.kCyan,
      title: 'Updated Group 2',
      isOpen: true,
      lastActiveElapsedText: '5m ago',
      lastActiveTime: {internalValue: 20n},
    };

    remotePage.tabGroupUpdated(updatedGroup);
    await microtasksFinished();

    assertEquals(3, client.items.length);
    assertEquals('Sample Group 1', client.items[0]!.title[0]);
    assertEquals('Updated Group 2', client.items[1]!.title[0]);
    assertDeepEquals(
        [{text: '5m ago', matchable: false}], client.items[1]!.description);
    assertEquals('Sample Group 3', client.items[2]!.title[0]);

    const container = document.createElement('div');
    document.body.appendChild(container);
    const icon = client.items[1]!.prefixIcon;
    assert(icon?.type === OrganizerListSectionItemIconType.ELEMENT);
    render(icon.element, container);
    const dot = container.querySelector('tab-group-dot');
    assertTrue(!!dot);
    assertEquals(Color.kCyan, dot.color);
    assertTrue(dot.filled);
  });

  test('reorders tab groups when last active time changes', async () => {
    const client = new TestClient();
    delegate.init(client);

    await delegate.getItems();

    remotePage.tabGroupUpdated({
      ...sampleGroups[2]!,
      lastActiveElapsedText: 'just now',
      lastActiveTime: {internalValue: 40n},
    });
    await microtasksFinished();

    assertDeepEquals(
        ['Sample Group 3', 'Sample Group 1', 'Sample Group 2'],
        client.items.map(item => item.title[0]));
    assertDeepEquals(
        [{text: 'just now', matchable: false}], client.items[0]!.description);

    remotePage.tabGroupUpdated({
      ...sampleGroups[0]!,
      lastActiveTime: {internalValue: 5n},
    });
    await microtasksFinished();

    assertDeepEquals(
        ['Sample Group 3', 'Sample Group 2', 'Sample Group 1'],
        client.items.map(item => item.title[0]));
  });

  test('calls showContextMenu on action button click', async () => {
    const items = await delegate.getItems();
    const button = document.createElement('button');
    button.getBoundingClientRect = () => {
      return {
        x: 10,
        y: 20,
        width: 30,
        height: 40,
        top: 20,
        right: 40,
        bottom: 60,
        left: 10,
        toJSON: () => {},
      };
    };

    delegate.onItemActionButtonClicked(items[0]!, button);

    const args = await mockHandler.whenCalled('showContextMenu');
    assertDeepEquals(sampleGroups[0]!.id, args[0]);
    assertDeepEquals({x: 10, y: 20, width: 30, height: 40}, args[1]);
    assertEquals(1, metrics.count('OrganizerPanel.OpenTabGroupMenu'));
  });

  test('rounds edge-aligned anchor rect without 1px overflow', async () => {
    const items = await delegate.getItems();
    const button = document.createElement('button');
    const right = window.innerWidth;
    const bottom = window.innerHeight;
    button.getBoundingClientRect = () =>
        new DOMRect(right - 32.5, bottom - 32.5, 32.5, 32.5);

    delegate.onItemActionButtonClicked(items[0]!, button);

    const args = await mockHandler.whenCalled('showContextMenu');
    assertDeepEquals(
        {x: right - 32, y: bottom - 32, width: 32, height: 32}, args[1]);
  });

  test('clamps partially visible but not offscreen anchor rects', async () => {
    const items = await delegate.getItems();
    const button = document.createElement('button');
    const bottom = window.innerHeight;
    const cases: Array<
        [DOMRect, {x: number, y: number, width: number, height: number}]> =
        [
          [
            new DOMRect(-10, bottom - 20, 32, 32),
            {x: 0, y: bottom - 20, width: 22, height: 20},
          ],
          [
            new DOMRect(10, bottom + 10, 32, 32),
            {x: 10, y: bottom + 10, width: 32, height: 32},
          ],
        ];

    for (const [rect, expected] of cases) {
      mockHandler.resetResolver('showContextMenu');
      button.getBoundingClientRect = () => rect;
      delegate.onItemActionButtonClicked(items[0]!, button);
      const args = await mockHandler.whenCalled('showContextMenu');
      assertDeepEquals(expected, args[1]);
    }
  });

  test('calls showContextMenu on context menu click', async () => {
    const items = await delegate.getItems();

    delegate.onItemContextMenuClicked(items[0]!, 15, 25);

    const args = await mockHandler.whenCalled('showContextMenu');
    assertDeepEquals(sampleGroups[0]!.id, args[0]);
    assertDeepEquals({x: 15, y: 25, width: 0, height: 0}, args[1]);
    assertEquals(1, metrics.count('OrganizerPanel.OpenTabGroupMenu'));
  });

  test('returns zero state and creates new tab group on click', () => {
    assertTrue(delegate.shouldAlwaysShowZeroState());
    const zeroState = delegate.getZeroState();
    assertTrue(!!zeroState);

    const container = document.createElement('div');
    document.body.appendChild(container);
    render(zeroState, container);

    const item = container.querySelector<OrganizerListSectionItemElement>(
        'organizer-list-section-item');
    assertTrue(!!item);
    assertDeepEquals(['Create tab group'], item.item.title);

    const icon = item.item.prefixIcon;
    assert(icon?.type === OrganizerListSectionItemIconType.ELEMENT);

    const iconContainer = document.createElement('div');
    document.body.appendChild(iconContainer);
    render(icon.element, iconContainer);
    const crIcon = iconContainer.querySelector<CrIconElement>('cr-icon');
    assertTrue(!!crIcon);
    assertEquals('organizer-panel:library-add', crIcon.icon);

    item.click();
    assertEquals(1, mockHandler.getCallCount('createNewTabGroup'));
  });

  test(
      'uses fallback accessibility labels for untitled tab groups',
      async () => {
        mockHandler.setResultFor('getTabGroups', Promise.resolve({
          tabGroups: [
            {
              id: 'open-untitled',
              color: Color.kBlue,
              title: '',
              isOpen: true,
              lastActiveElapsedText: '5m ago',
              lastActiveTime: {internalValue: 2n},
            },
            {
              id: 'saved-untitled',
              color: Color.kRed,
              title: '   ',
              isOpen: false,
              lastActiveElapsedText: '',
              lastActiveTime: {internalValue: 1n},
            },
          ],
        }));

        const items = await delegate.getItems();
        assertEquals(2, items.length);

        assertDeepEquals(['Open tab group'], items[0]!.ariaLabel);
        assertEquals(undefined, items[0]!.ariaDescription);
        assertEquals('More options', items[0]!.hoveredActionButton?.ariaLabel);

        assertDeepEquals(['Saved tab group'], items[1]!.ariaLabel);
        assertEquals(undefined, items[1]!.ariaDescription);
        assertEquals('More options', items[1]!.hoveredActionButton?.ariaLabel);
      });

  test('destroy removes listeners and supports re-init', async () => {
    const client = new TestClient();
    delegate.init(client);

    remotePage.tabGroupAdded(sampleGroups[0]!);
    await microtasksFinished();
    assertEquals(1, client.items.length);

    delegate.destroy();
    remotePage.tabGroupAdded(sampleGroups[1]!);
    remotePage.tabGroupUpdated({...sampleGroups[0]!, title: 'Updated'});
    remotePage.tabGroupRemoved(sampleGroups[0]!.id);
    await microtasksFinished();
    assertEquals(1, client.items.length);
    assertEquals('Sample Group 1', client.items[0]!.title[0]);

    const newClient = new TestClient();
    delegate.init(newClient);
    remotePage.tabGroupAdded(sampleGroups[1]!);
    await microtasksFinished();
    assertEquals(2, newClient.items.length);
    assertEquals(1, client.items.length);
  });
});
