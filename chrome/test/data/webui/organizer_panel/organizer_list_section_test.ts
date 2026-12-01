// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://organizer-panel.top-chrome/organizer_panel.js';

import {INITIAL_ITEM_COUNT, OrganizerPanelAction, organizerPanelBrowserProxyFactory, OrganizerPanelPageHandlerRemote, OrganizerSectionMenuOption, OrganizerSectionToggleAction, SearchApiProxyImpl, SectionId} from 'chrome://organizer-panel.top-chrome/organizer_panel.js';
import type {OrganizerListSectionElement, OrganizerListSectionItem, OrganizerListSectionItemElement, OrganizerPanelPageRemote} from 'chrome://organizer-panel.top-chrome/organizer_panel.js';
import type {CrCollapseElement} from 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestSearchApiProxy} from './test_search_api_proxy.js';
import {TestSectionDelegate} from './test_section_delegate.js';

suite('OrganizerListSectionTest', () => {
  let listSection: OrganizerListSectionElement;
  let mockHandler: TestMock<OrganizerPanelPageHandlerRemote>&
      OrganizerPanelPageHandlerRemote;
  let remotePage: OrganizerPanelPageRemote;
  let testSearchProxy: TestSearchApiProxy;
  let metrics: MetricsTracker;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();
    mockHandler = TestMock.fromClass(OrganizerPanelPageHandlerRemote);
    mockHandler.setPromiseResolveFor(
        'getSectionState', {state: {expanded: true, showAll: false}});
    const {instance, remote} =
        organizerPanelBrowserProxyFactory.createForTest(mockHandler);
    organizerPanelBrowserProxyFactory.setInstance(instance);
    remotePage = remote;
    testSearchProxy = new TestSearchApiProxy();
    SearchApiProxyImpl.setInstance(testSearchProxy);
    listSection = document.createElement('organizer-list-section');
    document.body.appendChild(listSection);
    await microtasksFinished();
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  class DeferredClickDelegate extends TestSectionDelegate {
    private clickResolver_ = new PromiseResolver<void>();

    override onItemClick(item: OrganizerListSectionItem<unknown>) {
      super.onItemClick(item);
      return this.clickResolver_.promise;
    }

    resolveClick() {
      this.clickResolver_.resolve();
      this.clickResolver_ = new PromiseResolver<void>();
    }

    rejectClick(reason?: unknown) {
      this.clickResolver_.reject(reason);
      this.clickResolver_ = new PromiseResolver<void>();
    }
  }

  test('renders header and items from delegate', async () => {
    const items: Array<OrganizerListSectionItem<unknown>> = [
      {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
      {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
    ];
    listSection.delegate = new TestSectionDelegate('Open Tabs', items);
    await microtasksFinished();

    const header = listSection.$.header;
    assertTrue(!!header);
    assertEquals('Open Tabs', header.$.expandButton.textContent.trim());

    const listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(2, listItems.length);
    assertDeepEquals(['Tab 1'], listItems[0]!.item.title);
    assertDeepEquals(['Tab 2'], listItems[1]!.item.title);
  });

  test(
      'updates items and renders when a remote update is triggered',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate('Open Tabs', items);
        await microtasksFinished();

        let listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);

        listSection.onItemsChanged([
          {
            title: ['Tab 1 Updated'],
            description: [{text: 'tab1.com'}, {text: 'updated'}],
          },
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
        ]);
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(2, listItems.length);
        assertDeepEquals(['Tab 1 Updated'], listItems[0]!.item.title);
        assertDeepEquals(
            [{text: 'tab1.com'}, {text: 'updated'}],
            listItems[0]!.$.description.descriptionParts);
        assertDeepEquals(['Tab 2'], listItems[1]!.item.title);
      });

  test('collapses and expands section when header is clicked', async () => {
    const items: Array<OrganizerListSectionItem<unknown>> = [
      {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
      {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
      {title: ['Tab 3'], description: [{text: 'tab3.com'}]},
      {title: ['Tab 4'], description: [{text: 'tab4.com'}]},
    ];
    listSection.delegate = new TestSectionDelegate(
        'Open Tabs', items, undefined, SectionId.kOpenTabs);
    await microtasksFinished();

    const header = listSection.$.header;
    const itemsContainer =
        listSection.shadowRoot.querySelector<CrCollapseElement>('#items')!;

    const renderedItems =
        itemsContainer.querySelectorAll<OrganizerListSectionItemElement>(
            'organizer-list-section-item');
    assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);
    assertTrue(header.expanded);
    assertTrue(itemsContainer.opened);
    assertEquals(0, mockHandler.getCallCount('setSectionExpanded'));

    header.$.expandButton.click();
    await microtasksFinished();

    assertFalse(header.expanded);
    assertFalse(itemsContainer.opened);
    assertEquals(1, mockHandler.getCallCount('setSectionExpanded'));
    assertDeepEquals(
        [SectionId.kOpenTabs, false],
        mockHandler.getArgs('setSectionExpanded')[0]);

    header.$.expandButton.click();
    await microtasksFinished();

    assertTrue(header.expanded);
    assertTrue(itemsContainer.opened);
    assertEquals(2, mockHandler.getCallCount('setSectionExpanded'));
    assertDeepEquals(
        [SectionId.kOpenTabs, true],
        mockHandler.getArgs('setSectionExpanded')[1]);
  });

  test(
      'initializes collapsed when getSectionState returns expanded false',
      async () => {
        mockHandler.setPromiseResolveFor(
            'getSectionState', {state: {expanded: false, showAll: false}});
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', items, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        const header = listSection.$.header;
        const itemsContainer =
            listSection.shadowRoot.querySelector<CrCollapseElement>('#items')!;
        assertEquals(
            SectionId.kOpenTabs, mockHandler.getArgs('getSectionState')[0]);
        assertFalse(header.expanded);
        assertFalse(itemsContainer.opened);
        assertEquals(0, mockHandler.getCallCount('setSectionExpanded'));
      });

  test(
      'updates expanded state when onSectionsStateChanged is called',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', items, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        const header = listSection.$.header;
        const itemsContainer =
            listSection.shadowRoot.querySelector<CrCollapseElement>('#items')!;
        assertTrue(header.expanded);
        assertTrue(itemsContainer.opened);

        remotePage.onSectionsStateChanged(
            {[SectionId.kOpenTabs]: {expanded: false, showAll: false}});
        await microtasksFinished();

        assertFalse(header.expanded);
        assertFalse(itemsContainer.opened);
        assertEquals(0, mockHandler.getCallCount('setSectionExpanded'));

        remotePage.onSectionsStateChanged(
            {[SectionId.kOpenTabs]: {expanded: true, showAll: false}});
        await microtasksFinished();

        assertTrue(header.expanded);
        assertTrue(itemsContainer.opened);
        assertEquals(0, mockHandler.getCallCount('setSectionExpanded'));
      });

  test(
      'shows some or all items when header menu options are clicked',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
          {title: ['Tab 3'], description: [{text: 'tab3.com'}]},
          {title: ['Tab 4'], description: [{text: 'tab4.com'}]},
          {title: ['Tab 5'], description: [{text: 'tab5.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', items, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        const header = listSection.$.header;
        let renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);
        assertDeepEquals(['Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Tab 2'], renderedItems[1]!.item.title);
        assertDeepEquals(['Tab 3'], renderedItems[2]!.item.title);
        assertEquals(0, mockHandler.getCallCount('setSectionShowAll'));
        assertFalse(header.showAll);

        header.$.menuButton.click();
        await microtasksFinished();
        header.$.showAllButton.click();
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(5, renderedItems.length);
        assertEquals(1, mockHandler.getCallCount('setSectionShowAll'));
        assertDeepEquals(
            [SectionId.kOpenTabs, true],
            mockHandler.getArgs('setSectionShowAll')[0]);
        assertTrue(header.showAll);

        header.$.menuButton.click();
        await microtasksFinished();
        header.$.showSomeButton.click();
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);
        assertEquals(2, mockHandler.getCallCount('setSectionShowAll'));
        assertDeepEquals(
            [SectionId.kOpenTabs, false],
            mockHandler.getArgs('setSectionShowAll')[1]);
        assertFalse(header.showAll);

        listSection.searchQuery = 'Tab';
        await microtasksFinished();
        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(5, renderedItems.length);

        listSection.searchQuery = '';
        await microtasksFinished();
        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);
      });

  test(
      'bumps initial count by 1 and prioritizes alwaysShow items up to 4',
      async () => {
        // 2 audio tabs and 5 regular tabs -> shows 2 audio and 2 regular.
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Audio Tab 1'], alwaysShow: true},
          {title: ['Audio Tab 2'], alwaysShow: true},
          {title: ['Tab 1']},
          {title: ['Tab 2']},
          {title: ['Tab 3']},
          {title: ['Tab 4']},
          {title: ['Tab 5']},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', items, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        let renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, renderedItems.length);
        assertDeepEquals(['Audio Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Audio Tab 2'], renderedItems[1]!.item.title);
        assertDeepEquals(['Tab 1'], renderedItems[2]!.item.title);
        assertDeepEquals(['Tab 2'], renderedItems[3]!.item.title);

        // 1 audio tab and 5 regular tabs -> shows 1 audio and 3 regular.
        const oneAudioItems: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Audio Tab 1'], alwaysShow: true},
          {title: ['Tab 1']},
          {title: ['Tab 2']},
          {title: ['Tab 3']},
          {title: ['Tab 4']},
          {title: ['Tab 5']},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', oneAudioItems, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, renderedItems.length);
        assertDeepEquals(['Audio Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Tab 1'], renderedItems[1]!.item.title);
        assertDeepEquals(['Tab 2'], renderedItems[2]!.item.title);
        assertDeepEquals(['Tab 3'], renderedItems[3]!.item.title);

        // 4 audio tabs and 5 regular tabs -> shows just the 4 audio tabs.
        const fourAudioItems: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Audio Tab 1'], alwaysShow: true},
          {title: ['Audio Tab 2'], alwaysShow: true},
          {title: ['Audio Tab 3'], alwaysShow: true},
          {title: ['Audio Tab 4'], alwaysShow: true},
          {title: ['Tab 1']},
          {title: ['Tab 2']},
          {title: ['Tab 3']},
          {title: ['Tab 4']},
          {title: ['Tab 5']},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', fourAudioItems, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, renderedItems.length);
        assertDeepEquals(['Audio Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Audio Tab 2'], renderedItems[1]!.item.title);
        assertDeepEquals(['Audio Tab 3'], renderedItems[2]!.item.title);
        assertDeepEquals(['Audio Tab 4'], renderedItems[3]!.item.title);

        // 5 audio tabs and 1 regular tab -> caps at 4 audio tabs.
        const fiveAudioItems: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Audio Tab 1'], alwaysShow: true},
          {title: ['Audio Tab 2'], alwaysShow: true},
          {title: ['Audio Tab 3'], alwaysShow: true},
          {title: ['Audio Tab 4'], alwaysShow: true},
          {title: ['Audio Tab 5'], alwaysShow: true},
          {title: ['Tab 1']},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', fiveAudioItems, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, renderedItems.length);
        assertDeepEquals(['Audio Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Audio Tab 2'], renderedItems[1]!.item.title);
        assertDeepEquals(['Audio Tab 3'], renderedItems[2]!.item.title);
        assertDeepEquals(['Audio Tab 4'], renderedItems[3]!.item.title);

        // 3 regular tabs followed by 1 audio tab -> keeps all 4 in order.
        const trailingAudioItems: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1']},
          {title: ['Tab 2']},
          {title: ['Tab 3']},
          {title: ['Audio Tab 1'], alwaysShow: true},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', trailingAudioItems, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, renderedItems.length);
        assertDeepEquals(['Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Tab 2'], renderedItems[1]!.item.title);
        assertDeepEquals(['Tab 3'], renderedItems[2]!.item.title);
        assertDeepEquals(['Audio Tab 1'], renderedItems[3]!.item.title);

        // Interleaved audio tabs past INITIAL_ITEM_COUNT -> prioritizes audio
        // tabs while preserving original relative order.
        const interleavedItems: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1']},
          {title: ['Audio Tab 1'], alwaysShow: true},
          {title: ['Tab 2']},
          {title: ['Tab 3']},
          {title: ['Audio Tab 2'], alwaysShow: true},
          {title: ['Tab 4']},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', interleavedItems, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, renderedItems.length);
        assertDeepEquals(['Tab 1'], renderedItems[0]!.item.title);
        assertDeepEquals(['Audio Tab 1'], renderedItems[1]!.item.title);
        assertDeepEquals(['Tab 2'], renderedItems[2]!.item.title);
        assertDeepEquals(['Audio Tab 2'], renderedItems[3]!.item.title);
      });

  test(
      'initializes with all items when getSectionState returns showAll true',
      async () => {
        mockHandler.setPromiseResolveFor(
            'getSectionState', {state: {expanded: true, showAll: true}});
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
          {title: ['Tab 3'], description: [{text: 'tab3.com'}]},
          {title: ['Tab 4'], description: [{text: 'tab4.com'}]},
          {title: ['Tab 5'], description: [{text: 'tab5.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', items, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        const renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(
            SectionId.kOpenTabs, mockHandler.getArgs('getSectionState')[0]);
        assertEquals(5, renderedItems.length);
        assertEquals(0, mockHandler.getCallCount('setSectionShowAll'));
        assertTrue(listSection.$.header.showAll);
      });

  test(
      'updates showAll state when onSectionsStateChanged is called',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
          {title: ['Tab 3'], description: [{text: 'tab3.com'}]},
          {title: ['Tab 4'], description: [{text: 'tab4.com'}]},
          {title: ['Tab 5'], description: [{text: 'tab5.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', items, undefined, SectionId.kOpenTabs);
        await microtasksFinished();

        let renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);
        assertFalse(listSection.$.header.showAll);

        remotePage.onSectionsStateChanged(
            {[SectionId.kOpenTabs]: {expanded: true, showAll: true}});
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(5, renderedItems.length);
        assertEquals(0, mockHandler.getCallCount('setSectionShowAll'));
        assertTrue(listSection.$.header.showAll);

        remotePage.onSectionsStateChanged(
            {[SectionId.kOpenTabs]: {expanded: true, showAll: false}});
        await microtasksFinished();

        renderedItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);
        assertEquals(0, mockHandler.getCallCount('setSectionShowAll'));
        assertFalse(listSection.$.header.showAll);
      });

  test(
      'notifies delegate and closes panel when an item is clicked',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
        ];
        const delegate = new TestSectionDelegate('Open Tabs', items);
        listSection.delegate = delegate;
        await microtasksFinished();

        const listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(2, listItems.length);

        listItems[1]!.click();
        await microtasksFinished();
        assertEquals(1, delegate.getClickCount());
        assertEquals(items[1], delegate.getLastClickedItem());
        assertEquals(1, mockHandler.getCallCount('closePanel'));
      });

  test(
      'waits for onItemClick before closing and ignores duplicate clicks',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
        ];
        const delegate = new DeferredClickDelegate('Open Tabs', items);
        listSection.delegate = delegate;
        await microtasksFinished();

        const listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(2, listItems.length);

        listItems[1]!.click();
        await microtasksFinished();
        assertEquals(1, delegate.getClickCount());
        assertEquals(1, mockHandler.getCallCount('recordTimeToAction'));
        assertEquals(0, mockHandler.getCallCount('closePanel'));

        // A second click while the first action is still pending is ignored.
        listItems[0]!.click();
        await microtasksFinished();
        assertEquals(1, delegate.getClickCount());
        assertEquals(items[1], delegate.getLastClickedItem());
        assertEquals(1, mockHandler.getCallCount('recordTimeToAction'));
        assertEquals(0, mockHandler.getCallCount('closePanel'));

        delegate.resolveClick();
        await microtasksFinished();
        assertEquals(1, mockHandler.getCallCount('closePanel'));

        // Subsequent sessions can click again once the previous click settled.
        listItems[0]!.click();
        await microtasksFinished();
        assertEquals(2, delegate.getClickCount());
        assertEquals(1, mockHandler.getCallCount('closePanel'));

        delegate.resolveClick();
        await microtasksFinished();
        assertEquals(2, mockHandler.getCallCount('closePanel'));
      });

  test('does not close panel if onItemClick rejects', async () => {
    const items: Array<OrganizerListSectionItem<unknown>> = [
      {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
    ];
    const delegate = new DeferredClickDelegate('Open Tabs', items);
    listSection.delegate = delegate;
    await microtasksFinished();

    const listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);

    listItems[0]!.click();
    await microtasksFinished();
    assertEquals(0, mockHandler.getCallCount('closePanel'));

    delegate.rejectClick(new Error('Pipe closed'));
    await microtasksFinished();
    assertEquals(0, mockHandler.getCallCount('closePanel'));

    // Click handling recovers cleanly after a rejected action.
    listItems[0]!.click();
    await microtasksFinished();
    assertEquals(2, delegate.getClickCount());

    delegate.resolveClick();
    await microtasksFinished();
    assertEquals(1, mockHandler.getCallCount('closePanel'));
  });

  test(
      'does not close panel if reloaded while item click is pending',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
        ];
        const delegate = new DeferredClickDelegate('Open Tabs', items);
        listSection.delegate = delegate;
        await microtasksFinished();

        const listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);

        listItems[0]!.click();
        await microtasksFinished();
        assertEquals(0, mockHandler.getCallCount('closePanel'));

        const reloadPromise = listSection.reload();
        delegate.resolveClick();
        await reloadPromise;
        await microtasksFinished();
        assertEquals(0, mockHandler.getCallCount('closePanel'));
      });

  test('notifies delegate when an item action button is clicked', async () => {
    const items: Array<OrganizerListSectionItem<unknown>> = [
      {
        title: ['Tab 1'],
        description: [{text: 'tab1.com'}],
        hoveredActionButton: {
          icon: 'cr:close',
          ariaLabel: 'Close tab',
        },
      },
      {
        title: ['Tab 2'],
        description: [{text: 'tab2.com'}],
        hoveredActionButton: {
          icon: 'cr:close',
          ariaLabel: 'Close tab',
        },
      },
    ];
    const delegate = new TestSectionDelegate('Open Tabs', items);
    listSection.delegate = delegate;
    await microtasksFinished();

    const listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(2, listItems.length);

    const actionButton =
        listItems[1]!.shadowRoot.querySelector<HTMLElement>('#actionButton')!;
    assertTrue(!!actionButton);

    actionButton.click();
    await microtasksFinished();

    assertEquals(1, delegate.getActionButtonClickCount());
    assertEquals(items[1], delegate.getLastActionButtonClickedItem());
    assertEquals(actionButton, delegate.getLastActionButtonElement());
    assertEquals(0, delegate.getClickCount());
  });

  test('notifies delegate when an item is right-clicked', async () => {
    const items: Array<OrganizerListSectionItem<unknown>> = [
      {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
      {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
    ];
    const delegate = new TestSectionDelegate('Open Tabs', items);
    listSection.delegate = delegate;
    await microtasksFinished();

    const listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(2, listItems.length);

    listItems[1]!.$.crUrlListItem.dispatchEvent(new MouseEvent('contextmenu', {
      bubbles: true,
      cancelable: true,
      clientX: 42,
      clientY: 84,
    }));
    await microtasksFinished();

    assertEquals(1, delegate.getContextMenuClickCount());
    assertEquals(items[1], delegate.getLastContextMenuClickedItem());
    assertDeepEquals({x: 42, y: 84}, delegate.getLastContextMenuCoordinates());
    assertEquals(0, delegate.getClickCount());
    assertEquals(0, mockHandler.getCallCount('closePanel'));
  });

  test('filters items based on searchQuery', async () => {
    const delegateItems: Array<OrganizerListSectionItem<unknown>> = [
      {title: ['Google'], description: [{text: 'google.com'}]},
      {title: ['YouTube'], description: [{text: 'youtube.com'}]},
    ];
    listSection.delegate = new TestSectionDelegate('Open Tabs', delegateItems);
    await microtasksFinished();

    let listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(2, listItems.length);
    assertFalse(listSection.hidden);

    async function setSearchQuery(query: string) {
      listSection.searchQuery = query;
      await microtasksFinished();
    }

    await setSearchQuery('You');
    listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);
    assertDeepEquals(['YouTube'], listItems[0]!.item.title);
    assertFalse(listSection.hidden);

    await setSearchQuery('google.com');
    listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);
    assertDeepEquals(['Google'], listItems[0]!.item.title);
    assertFalse(listSection.hidden);

    await setSearchQuery('nomatch');
    listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(0, listItems.length);
    assertTrue(listSection.hidden);

    await setSearchQuery('');
    listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(2, listItems.length);
    assertFalse(listSection.hidden);
  });

  test('matches items based on extraSearchTerms', async () => {
    const delegateItems: Array<OrganizerListSectionItem<unknown>> = [
      {
        title: ['Google'],
        description: [{text: 'Search engine'}],
        extraSearchTerms: ['www.google.com'],
      },
      {
        title: ['Split view'],
        description: [{text: 'Docs'}, {text: 'Sheets'}],
        extraSearchTerms: ['docs.google.com', 'sheets.google.com'],
      },
    ];
    listSection.delegate = new TestSectionDelegate('Open Tabs', delegateItems);
    await microtasksFinished();

    listSection.searchQuery = 'sheets.google.com';
    await microtasksFinished();

    let listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);
    assertDeepEquals(['Split view'], listItems[0]!.item.title);
    assertDeepEquals([[]], listItems[0]!.$.title.highlightRanges);
    assertDeepEquals([[], []], listItems[0]!.$.description.highlightRanges);

    listSection.searchQuery = 'www.google.com';
    await microtasksFinished();

    listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);
    assertDeepEquals(['Google'], listItems[0]!.item.title);
    assertDeepEquals([[]], listItems[0]!.$.title.highlightRanges);
    assertDeepEquals([[]], listItems[0]!.$.description.highlightRanges);
  });

  test('ignores description parts with matchable set to false', async () => {
    const delegateItems: Array<OrganizerListSectionItem<unknown>> = [
      {
        title: ['Google'],
        description: [
          {text: '10m ago', matchable: false},
          {text: 'Work Group'},
        ],
      },
      {
        title: ['YouTube'],
        description: [
          {text: '5m ago', matchable: false},
          {text: 'Media', matchable: true},
        ],
      },
    ];
    listSection.delegate = new TestSectionDelegate('Open Tabs', delegateItems);
    await microtasksFinished();

    listSection.searchQuery = 'ago';
    await microtasksFinished();

    let listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(0, listItems.length);
    assertTrue(listSection.hidden);

    listSection.searchQuery = 'm';
    await microtasksFinished();

    listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);
    assertDeepEquals(['YouTube'], listItems[0]!.item.title);
    assertDeepEquals(
        [[], [{start: 0, length: 1}]],
        listItems[0]!.$.description.highlightRanges);
  });

  test(
      'ignores item updates while searching until searchQuery changes',
      async () => {
        const delegateItems: Array<OrganizerListSectionItem<unknown>> = [
          {id: '1', title: ['Google'], description: [{text: 'google.com'}]},
          {id: '2', title: ['YouTube'], description: [{text: 'youtube.com'}]},
        ];
        listSection.delegate =
            new TestSectionDelegate('Open Tabs', delegateItems);
        await microtasksFinished();

        listSection.searchQuery = 'You';
        await microtasksFinished();

        let listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube'], listItems[0]!.item.title);

        listSection.onItemsChanged([
          {
            id: '1',
            title: ['Updated Title'],
            description: [{text: 'example.com'}],
          },
          {
            id: '2',
            title: ['YouTube Music'],
            description: [{text: 'music.youtube.com'}],
          },
        ]);
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube'], listItems[0]!.item.title);

        listSection.searchQuery = 'YouTube';
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube Music'], listItems[0]!.item.title);

        listSection.searchQuery = '';
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(2, listItems.length);
        assertDeepEquals(['Updated Title'], listItems[0]!.item.title);
        assertDeepEquals(['YouTube Music'], listItems[1]!.item.title);
      });

  test(
      'updates filtered items while searching when items are added or removed',
      async () => {
        const delegateItems: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Google'], description: [{text: 'google.com'}]},
          {title: ['YouTube'], description: [{text: 'youtube.com'}]},
        ];
        listSection.delegate =
            new TestSectionDelegate('Open Tabs', delegateItems);
        await microtasksFinished();

        listSection.searchQuery = 'You';
        await microtasksFinished();

        let listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube'], listItems[0]!.item.title);
        assertFalse(listSection.hidden);

        listSection.onItemsChanged([
          {title: ['Google'], description: [{text: 'google.com'}]},
        ]);
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(0, listItems.length);
        assertTrue(listSection.hidden);

        listSection.onItemsChanged([
          {title: ['Google'], description: [{text: 'google.com'}]},
          {title: ['YouTube'], description: [{text: 'youtube.com'}]},
          {
            title: ['YouTube Music'],
            description: [{text: 'music.youtube.com'}],
          },
        ]);
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(2, listItems.length);
        assertDeepEquals(['YouTube'], listItems[0]!.item.title);
        assertDeepEquals(['YouTube Music'], listItems[1]!.item.title);
        assertFalse(listSection.hidden);
      });

  test(
      'updates filtered items while searching only when item ids change',
      async () => {
        listSection.delegate = new TestSectionDelegate('Open Tabs', [
          {id: '1', title: ['Google']},
          {id: '2', title: ['YouTube']},
        ]);
        await microtasksFinished();

        listSection.searchQuery = 'You';
        await microtasksFinished();

        let listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube'], listItems[0]!.item.title);

        listSection.onItemsChanged([
          {id: '2', title: ['Vimeo']},
          {id: '1', title: ['Google']},
        ]);
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube'], listItems[0]!.item.title);

        listSection.onItemsChanged([
          {id: '3', title: ['YouTube Music']},
          {id: '1', title: ['Google']},
        ]);
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube Music'], listItems[0]!.item.title);
      });

  test(
      'updates filtered items while searching for items without IDs',
      async () => {
        listSection.delegate = new TestSectionDelegate(
            'Open Tabs', [{title: ['Google']}, {title: ['YouTube']}]);
        await microtasksFinished();

        listSection.searchQuery = 'You';
        await microtasksFinished();

        listSection.onItemsChanged(
            [{title: ['Google']}, {title: ['YouTube Music']}]);
        await microtasksFinished();

        const listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);
        assertDeepEquals(['YouTube Music'], listItems[0]!.item.title);
      });

  test('ignores results of outdated searches', async () => {
    const pendingSearches: Array<PromiseResolver<void>> = [];
    const getRanges =
        testSearchProxy.getRangesIgnoringCaseAndAccents.bind(testSearchProxy);
    testSearchProxy.getRangesIgnoringCaseAndAccents =
        async (searchText: string, targets: string[]) => {
      const pendingSearch = new PromiseResolver<void>();
      pendingSearches.push(pendingSearch);
      await pendingSearch.promise;
      return getRanges(searchText, targets);
    };

    listSection.delegate = new TestSectionDelegate(
        'Open Tabs', [{title: ['Google']}, {title: ['YouTube']}]);
    await microtasksFinished();

    listSection.searchQuery = 'You';
    await microtasksFinished();
    listSection.onItemsChanged([{title: ['Google']}]);
    await microtasksFinished();
    assertEquals(2, pendingSearches.length);

    pendingSearches[1]!.resolve();
    await microtasksFinished();
    assertEquals(
        0,
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item')
            .length);
    assertTrue(listSection.hidden);

    pendingSearches[0]!.resolve();
    await microtasksFinished();
    assertEquals(
        0,
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item')
            .length);
    assertTrue(listSection.hidden);
  });

  test('hides section only when search query has no matches', async () => {
    listSection.delegate = new TestSectionDelegate('Open Tabs', []);
    await microtasksFinished();

    assertFalse(listSection.hidden);
    assertEquals('block', getComputedStyle(listSection).display);

    listSection.searchQuery = 'query';
    await microtasksFinished();

    assertTrue(listSection.hidden);
    assertEquals('none', getComputedStyle(listSection).display);
  });

  test('hides section when delegate is null', async () => {
    assertTrue(listSection.hidden);

    listSection.delegate = new TestSectionDelegate('Open Tabs', []);
    await microtasksFinished();
    assertFalse(listSection.hidden);

    listSection.delegate = null;
    await microtasksFinished();
    assertTrue(listSection.hidden);
  });

  test('hides section based on delegate shouldHide', async () => {
    const delegate = new TestSectionDelegate('Open Tabs', []);
    listSection.delegate = delegate;
    await microtasksFinished();
    assertFalse(listSection.hidden);

    const hidingDelegate = new TestSectionDelegate('Open Tabs', []);
    hidingDelegate.shouldHide = () => true;
    listSection.delegate = hidingDelegate;
    await microtasksFinished();
    assertTrue(listSection.hidden);

    const showingDelegate = new TestSectionDelegate('Open Tabs', []);
    showingDelegate.shouldHide = () => false;
    listSection.delegate = showingDelegate;
    await microtasksFinished();
    assertFalse(listSection.hidden);
  });

  test(
      'force-expands section and disables header toggle when searching',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab 1'], description: [{text: 'tab1.com'}]},
          {title: ['Tab 2'], description: [{text: 'tab2.com'}]},
          {title: ['Tab 3'], description: [{text: 'tab3.com'}]},
          {title: ['Tab 4'], description: [{text: 'tab4.com'}]},
        ];
        listSection.delegate = new TestSectionDelegate('Open Tabs', items);
        await microtasksFinished();

        const header = listSection.$.header;
        const itemsContainer =
            listSection.shadowRoot.querySelector<CrCollapseElement>('#items')!;

        header.$.expandButton.click();
        await microtasksFinished();

        assertFalse(header.expanded);
        assertFalse(header.disabled);
        assertFalse(itemsContainer.opened);

        listSection.searchQuery = 'Tab';
        await microtasksFinished();

        assertTrue(header.expanded);
        assertTrue(header.disabled);
        assertTrue(itemsContainer.opened);
        const listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(4, listItems.length);

        listSection.searchQuery = '';
        await microtasksFinished();

        assertFalse(header.expanded);
        assertFalse(header.disabled);
        assertFalse(itemsContainer.opened);
      });

  test('highlights matching text when searching', async () => {
    const delegateItems = [
      {
        title: ['Google Search'],
        description: [{text: 'google.com'}],
      },
      {
        title: ['YouTube Music'],
        description: [{text: 'music.youtube.com'}],
      },
    ];
    listSection.delegate = new TestSectionDelegate('Open Tabs', delegateItems);
    await microtasksFinished();

    listSection.searchQuery = 'Music';
    await microtasksFinished();

    const listItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(1, listItems.length);
    assertDeepEquals(
        [[{start: 8, length: 5}]], listItems[0]!.$.title.highlightRanges);

    assertDeepEquals(
        [[{start: 0, length: 5}]], listItems[0]!.$.description.highlightRanges);

    listSection.searchQuery = '';
    await microtasksFinished();

    const clearedItems =
        listSection.shadowRoot.querySelectorAll('organizer-list-section-item');
    assertEquals(2, clearedItems.length);
    assertDeepEquals([[]], clearedItems[0]!.$.title.highlightRanges);
    assertDeepEquals([[]], clearedItems[1]!.$.title.highlightRanges);
    assertDeepEquals([[]], clearedItems[0]!.$.description.highlightRanges);
    assertDeepEquals([[]], clearedItems[1]!.$.description.highlightRanges);
  });

  test('renders zero state from delegate when there are no items', async () => {
    const zeroState = html`<div id="zeroState">Create tab group</div>`;
    listSection.delegate = new TestSectionDelegate('Tab groups', [], zeroState);
    await microtasksFinished();

    const itemsContainer =
        listSection.shadowRoot.querySelector<CrCollapseElement>('#items');
    assertTrue(!!itemsContainer);
    assertTrue(itemsContainer.opened);
    const zeroStateElement = itemsContainer.querySelector('#zeroState');
    assertTrue(!!zeroStateElement);
    assertEquals('Create tab group', zeroStateElement.textContent.trim());
    assertEquals(
        0,
        itemsContainer.querySelectorAll('organizer-list-section-item').length);
    assertFalse(listSection.hidden);
  });

  test(
      'does not render zero state when items exist or when searching',
      async () => {
        const zeroState = html`<div id="zeroState">Create tab group</div>`;
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab Group 1']},
        ];
        listSection.delegate =
            new TestSectionDelegate('Tab groups', items, zeroState);
        await microtasksFinished();

        assertEquals(null, listSection.shadowRoot.querySelector('#zeroState'));
        assertEquals(
            1,
            listSection.shadowRoot
                .querySelectorAll('organizer-list-section-item')
                .length);

        // Searching with no matches should hide the section, not show zero
        // state.
        listSection.searchQuery = 'nomatch';
        await microtasksFinished();

        assertEquals(null, listSection.shadowRoot.querySelector('#zeroState'));
        assertTrue(listSection.hidden);
      });

  test(
      'renders zero state when items are cleared on a delegate with zero state',
      async () => {
        const zeroState = html`<div id="zeroState">Create tab group</div>`;
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab Group 1']},
        ];
        listSection.delegate =
            new TestSectionDelegate('Tab groups', items, zeroState);
        await microtasksFinished();

        assertEquals(null, listSection.shadowRoot.querySelector('#zeroState'));

        listSection.onItemsChanged([]);
        await microtasksFinished();

        const zeroStateElement =
            listSection.shadowRoot.querySelector('#zeroState');
        assertTrue(!!zeroStateElement);
        assertEquals('Create tab group', zeroStateElement.textContent.trim());
      });

  test(
      'always renders zero state when shouldAlwaysShowZeroState is true',
      async () => {
        const zeroState = html`<div id="zeroState">Create tab group</div>`;
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {title: ['Tab Group 1']},
          {title: ['Tab Group 2']},
          {title: ['Tab Group 3']},
          {title: ['Tab Group 4']},
        ];
        listSection.delegate = new TestSectionDelegate(
            'Tab groups', items, zeroState, SectionId.kTabGroups, true);
        await microtasksFinished();

        const itemsContainer =
            listSection.shadowRoot.querySelector<CrCollapseElement>('#items')!;
        assertTrue(!!itemsContainer);
        assertTrue(itemsContainer.opened);

        const zeroStateElement = itemsContainer.querySelector('#zeroState');
        assertTrue(!!zeroStateElement);
        assertEquals('Create tab group', zeroStateElement.textContent.trim());
        assertEquals(zeroStateElement, itemsContainer.firstElementChild);

        const renderedItems =
            itemsContainer.querySelectorAll('organizer-list-section-item');
        assertEquals(INITIAL_ITEM_COUNT, renderedItems.length);

        // Searching hides zero state even when shouldAlwaysShowZeroState is
        // true.
        listSection.searchQuery = 'Tab Group 1';
        await microtasksFinished();

        assertEquals(null, listSection.shadowRoot.querySelector('#zeroState'));
        assertEquals(
            1,
            listSection.shadowRoot
                .querySelectorAll('organizer-list-section-item')
                .length);

        // Clearing search restores zero state at the top.
        listSection.searchQuery = '';
        await microtasksFinished();

        assertTrue(!!listSection.shadowRoot.querySelector('#zeroState'));
        assertEquals(
            INITIAL_ITEM_COUNT,
            listSection.shadowRoot
                .querySelectorAll('organizer-list-section-item')
                .length);
      });

  test('evaluates delegate getZeroState once per render', async () => {
    const zeroState = html`<div id="zeroState">Create tab group</div>`;
    let zeroStateCallCount = 0;
    const delegate = new TestSectionDelegate('Tab groups', [], zeroState);
    delegate.getZeroState = () => {
      zeroStateCallCount++;
      return zeroState;
    };
    listSection.delegate = delegate;
    await microtasksFinished();

    zeroStateCallCount = 0;
    listSection.$.header.$.expandButton.click();
    await microtasksFinished();

    assertEquals(1, zeroStateCallCount);
  });

  test('records ToggleAction and MenuAction histograms', async () => {
    for (const [sectionId, histogramName] of [
             [SectionId.kCrossDeviceTabs, 'CrossDeviceTabs'],
             [SectionId.kOpenTabs, 'OpenTabs'],
             [SectionId.kRecentlyClosed, 'RecentlyClosed'],
             [SectionId.kTabGroups, 'TabGroups'],
    ] as const) {
      listSection.delegate = new TestSectionDelegate(
          histogramName, [{title: ['Tab 1']}], undefined, sectionId);
      await microtasksFinished();

      const header = listSection.$.header;
      const toggleHistogram =
          `Tabs.Organizer.Section.${histogramName}.ToggleAction`;
      header.$.expandButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              toggleHistogram, OrganizerSectionToggleAction.COLLAPSE));

      header.$.expandButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(toggleHistogram, OrganizerSectionToggleAction.EXPAND));

      const menuHistogram =
          `Tabs.Organizer.Section.${histogramName}.MenuAction`;
      for (const [button, option] of [
               [header.$.showAllButton, OrganizerSectionMenuOption.SHOW_ALL],
               [header.$.showSomeButton, OrganizerSectionMenuOption.SHOW_SOME],
      ] as const) {
        header.$.menuButton.click();
        await microtasksFinished();
        button.click();
        await microtasksFinished();
        assertEquals(1, metrics.count(menuHistogram, option));
      }
    }
  });

  test('does not record MenuAction when selection is unchanged', async () => {
    listSection.delegate =
        new TestSectionDelegate('Open Tabs', [{title: ['Tab 1']}]);
    await microtasksFinished();

    const header = listSection.$.header;
    const menuHistogram = 'Tabs.Organizer.Section.OpenTabs.MenuAction';

    // Click Show All: changes state from Show Some to Show All and logs.
    header.$.menuButton.click();
    await microtasksFinished();
    header.$.showAllButton.click();
    await microtasksFinished();
    assertEquals(
        1, metrics.count(menuHistogram, OrganizerSectionMenuOption.SHOW_ALL));
    assertEquals(1, mockHandler.getCallCount('setSectionShowAll'));

    // Click Show All a second time: no metric logged since value didn't change.
    header.$.menuButton.click();
    await microtasksFinished();
    header.$.showAllButton.click();
    await microtasksFinished();
    assertEquals(
        1, metrics.count(menuHistogram, OrganizerSectionMenuOption.SHOW_ALL));
    assertEquals(1, mockHandler.getCallCount('setSectionShowAll'));
  });

  test(
      'does not double-record MenuAction on rapid menu selections',
      async () => {
        listSection.delegate =
            new TestSectionDelegate('Open Tabs', [{title: ['Tab 1']}]);
        await microtasksFinished();

        const header = listSection.$.header;
        const menuHistogram = 'Tabs.Organizer.Section.OpenTabs.MenuAction';

        header.$.menuButton.click();
        await microtasksFinished();
        header.$.showAllButton.click();
        header.$.showAllButton.click();
        await microtasksFinished();

        assertEquals(
            1,
            metrics.count(menuHistogram, OrganizerSectionMenuOption.SHOW_ALL));
        assertEquals(1, mockHandler.getCallCount('setSectionShowAll'));
      });

  test('does not record metrics on programmatic state updates', async () => {
    mockHandler.setPromiseResolveFor(
        'getSectionState', {state: {expanded: false, showAll: false}});
    listSection.delegate = new TestSectionDelegate(
        'Open Tabs', [{title: ['Tab 1']}], undefined, SectionId.kOpenTabs);
    await microtasksFinished();

    remotePage.onSectionsStateChanged(
        {[SectionId.kOpenTabs]: {expanded: true, showAll: true}});
    await microtasksFinished();
    remotePage.onSectionsStateChanged(
        {[SectionId.kOpenTabs]: {expanded: false, showAll: false}});
    await microtasksFinished();

    listSection.searchQuery = 'Tab';
    await microtasksFinished();
    listSection.searchQuery = '';
    await microtasksFinished();

    assertEquals(
        0, metrics.count('Tabs.Organizer.Section.OpenTabs.ToggleAction'));
    assertEquals(
        0, metrics.count('Tabs.Organizer.Section.OpenTabs.MenuAction'));
    assertEquals(0, metrics.count('OrganizerPanel.ExpandSection'));
    assertEquals(0, metrics.count('OrganizerPanel.CollapseSection'));
  });

  test(
      'records IndexOf and TimeTo histograms on item and action button clicks',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {
            title: ['Google'],
            description: [{text: 'google.com'}],
            hoveredActionButton: {
              icon: 'cr:close',
              ariaLabel: 'Close tab',
            },
          },
          {
            title: ['YouTube'],
            description: [{text: 'youtube.com'}],
            hoveredActionButton: {
              icon: 'cr:close',
              ariaLabel: 'Close tab',
            },
          },
          {
            title: ['YouTube Music'],
            description: [{text: 'music.youtube.com'}],
            hoveredActionButton: {
              icon: 'cr:close',
              ariaLabel: 'Close tab',
            },
          },
        ];
        listSection.delegate = new TestSectionDelegate('Open Tabs', items);
        await microtasksFinished();

        let listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(3, listItems.length);

        listItems[1]!.click();
        await microtasksFinished();
        assertEquals(
            1,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfSwitchTabInUnfilteredList', 1));
        assertEquals(
            0,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfSwitchTabInFilteredList'));
        assertEquals(1, mockHandler.getCallCount('recordTimeToAction'));
        assertDeepEquals(
            [OrganizerPanelAction.kSwitchTab, false],
            mockHandler.getArgs('recordTimeToAction')[0]);

        listItems[2]!.shadowRoot.querySelector<HTMLElement>(
                                    '#actionButton')!.click();
        await microtasksFinished();
        assertEquals(
            1,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfCloseTabInUnfilteredList', 2));
        assertEquals(
            0,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfCloseTabInFilteredList'));
        assertEquals(2, mockHandler.getCallCount('recordTimeToAction'));
        assertDeepEquals(
            [OrganizerPanelAction.kCloseTab, false],
            mockHandler.getArgs('recordTimeToAction')[1]);

        // Filter items and verify filtered index and time are recorded.
        listSection.searchQuery = 'YouTube';
        await microtasksFinished();

        listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(2, listItems.length);

        listItems[1]!.click();
        await microtasksFinished();
        assertEquals(
            1,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfSwitchTabInFilteredList', 1));
        assertEquals(3, mockHandler.getCallCount('recordTimeToAction'));
        assertDeepEquals(
            [OrganizerPanelAction.kSwitchTab, true],
            mockHandler.getArgs('recordTimeToAction')[2]);

        listItems[0]!.shadowRoot.querySelector<HTMLElement>(
                                    '#actionButton')!.click();
        await microtasksFinished();
        assertEquals(
            1,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfCloseTabInFilteredList', 0));
        assertEquals(4, mockHandler.getCallCount('recordTimeToAction'));
        assertDeepEquals(
            [OrganizerPanelAction.kCloseTab, true],
            mockHandler.getArgs('recordTimeToAction')[3]);
      });

  test(
      'does not record action button histograms when action is undefined',
      async () => {
        const items: Array<OrganizerListSectionItem<unknown>> = [
          {
            title: ['Tab Group 1'],
            hoveredActionButton: {
              icon: 'cr:more-vert',
              ariaLabel: 'More options',
            },
          },
        ];
        const delegate = new TestSectionDelegate('Tab groups', items);
        delegate.getActionButtonClickAction = undefined;
        listSection.delegate = delegate;
        await microtasksFinished();

        const listItems = listSection.shadowRoot.querySelectorAll(
            'organizer-list-section-item');
        assertEquals(1, listItems.length);

        listItems[0]!.shadowRoot.querySelector<HTMLElement>(
                                    '#actionButton')!.click();
        await microtasksFinished();
        assertEquals(
            0,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfCloseTabInUnfilteredList'));
        assertEquals(
            0,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfSwitchTabInUnfilteredList'));
        assertEquals(0, mockHandler.getCallCount('recordTimeToAction'));

        listItems[0]!.click();
        await microtasksFinished();
        assertEquals(
            1,
            metrics.count(
                'Tabs.Organizer.WebUI.IndexOfSwitchTabInUnfilteredList', 0));
        assertEquals(1, mockHandler.getCallCount('recordTimeToAction'));
        assertDeepEquals(
            [OrganizerPanelAction.kSwitchTab, false],
            mockHandler.getArgs('recordTimeToAction')[0]);
      });

  test('defers delegate init until connected to DOM', async () => {
    const detachedSection = document.createElement('organizer-list-section');
    const delegate =
        new TestSectionDelegate('Detached', [{title: ['Initial Tab']}]);
    detachedSection.delegate = delegate;
    await microtasksFinished();

    assertEquals(0, delegate.getInitCount());
    assertEquals(0, delegate.getDestroyCount());

    document.body.appendChild(detachedSection);
    await detachedSection.waitForLoadComplete();
    assertEquals(1, delegate.getInitCount());
    assertEquals(1, detachedSection.items.length);
  });

  test('destroys and reloads delegate across lifecycle', async () => {
    const firstDelegate =
        new TestSectionDelegate('First', [{title: ['First Tab']}]);
    const secondDelegate =
        new TestSectionDelegate('Second', [{title: ['Second Tab']}]);

    listSection.delegate = firstDelegate;
    await listSection.waitForLoadComplete();
    assertEquals(1, firstDelegate.getInitCount());
    assertEquals(0, firstDelegate.getDestroyCount());
    assertEquals(1, listSection.items.length);

    // Replacing the delegate destroys the previous one.
    listSection.delegate = secondDelegate;
    await listSection.waitForLoadComplete();
    assertEquals(1, firstDelegate.getDestroyCount());
    assertEquals(1, secondDelegate.getInitCount());
    assertEquals(0, secondDelegate.getDestroyCount());

    // Disconnecting destroys the active delegate, and reconnecting re-inits
    // and reloads updated items.
    listSection.remove();
    assertEquals(1, secondDelegate.getDestroyCount());
    secondDelegate.setItems([{title: ['Updated 1']}, {title: ['Updated 2']}]);

    document.body.appendChild(listSection);
    await listSection.waitForLoadComplete();
    assertEquals(2, secondDelegate.getInitCount());
    assertEquals(2, listSection.items.length);

    // Clearing the delegate destroys the active delegate and clears items.
    listSection.delegate = null;
    await listSection.waitForLoadComplete();
    assertEquals(2, secondDelegate.getDestroyCount());
    assertEquals(0, listSection.items.length);
  });

  test('ignores in-flight load results after disconnect', async () => {
    let resolveItems!: (items: Array<OrganizerListSectionItem<unknown>>) =>
        void;
    class DelayedSectionDelegate extends TestSectionDelegate {
      override getItems() {
        return new Promise<Array<OrganizerListSectionItem<unknown>>>(
            resolve => {
              resolveItems = resolve;
            });
      }
    }

    const delegate = new DelayedSectionDelegate('Delayed');
    listSection.delegate = delegate;
    await microtasksFinished();

    listSection.remove();
    resolveItems([{title: ['Stale Tab']}]);
    await listSection.waitForLoadComplete();

    assertEquals(0, listSection.items.length);
  });

  test('does not rotate chevron on initial state load', async () => {
    let resolveState!:
        (result: {state: {expanded: boolean, showAll: boolean}}) => void;
    const statePromise =
        new Promise<{state: {expanded: boolean, showAll: boolean}}>(resolve => {
          resolveState = resolve;
        });
    mockHandler.setResultFor('getSectionState', statePromise);

    const section = document.createElement('organizer-list-section');
    document.body.appendChild(section);
    section.delegate = new TestSectionDelegate(
        'Open Tabs', [{title: ['Tab 1']}], undefined, SectionId.kOpenTabs);
    await section.updateComplete;
    await section.$.header.updateComplete;

    const expandButton = section.$.header.$.expandButton;
    await expandButton.updateComplete;
    const crIcon = expandButton.$.icon.shadowRoot.querySelector('cr-icon')!;
    // Establish initial computed transform style (expanded=true) before
    // getSectionState resolves with expanded=false.
    getComputedStyle(crIcon).getPropertyValue('transform');

    resolveState({state: {expanded: false, showAll: false}});
    await section.waitForLoadComplete();

    getComputedStyle(crIcon).getPropertyValue('transform');
    assertFalse(section.$.header.noAnimation);
    assertTrue(expandButton.animateRotation);
    assertEquals(0, crIcon.getAnimations().length);

    expandButton.click();
    await section.updateComplete;
    await section.$.header.updateComplete;
    await expandButton.updateComplete;
    getComputedStyle(crIcon).getPropertyValue('transform');
    const transformTransition = crIcon.getAnimations().find(
        anim => (anim as CSSTransition).transitionProperty === 'transform');
    assertTrue(!!transformTransition);
  });
});
