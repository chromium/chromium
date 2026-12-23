// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, ModuleWrapperElement, RecentlyClosedWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {recentlyClosedDescriptor, REOPENED_DISPLAY_DURATION_MS} from 'chrome://new-tab-page/lazy_load.js';
import type {CrIconElement, RecentlyClosedEntry, RecentlyClosedPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {RecentlyClosedEntryType, RecentlyClosedPageHandlerRemote, recentlyClosedProxyFactory, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../../../test_support.js';

suite('NewTabPageModulesRecentlyClosedWidgetTest', () => {
  let metrics: MetricsTracker;
  let callbackRemote: RecentlyClosedPageRemote;
  let handler: TestMock<RecentlyClosedPageHandlerRemote>&
      RecentlyClosedPageHandlerRemote;
  let windowProxy: TestMock<WindowProxy>;
  let scheduledTimeouts: Map<number, {callback: () => void, duration: number}>;
  let nextTimerId: number;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();
    handler = TestMock.fromClass(RecentlyClosedPageHandlerRemote);
    const {instance, remote} =
        recentlyClosedProxyFactory.createForTest(handler);
    callbackRemote = remote;
    recentlyClosedProxyFactory.setInstance(instance);

    // Mock WindowProxy timers so tests can assert timer durations and trigger
    // reopened-row removal callbacks synchronously instead of waiting.
    scheduledTimeouts = new Map();
    nextTimerId = 1;
    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('now', 0);
    windowProxy.setResultMapperFor(
        'setTimeout', (callback: () => void, duration: number) => {
          const id = nextTimerId++;
          scheduledTimeouts.set(id, {callback, duration});
          return id;
        });
    windowProxy.setResultMapperFor('clearTimeout', (id: number|null) => {
      if (id !== null) {
        scheduledTimeouts.delete(id);
      }
    });
  });

  async function pushEntries(entries: RecentlyClosedEntry[]) {
    callbackRemote.setRecentlyClosedEntries(entries);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function createWidget(entries: RecentlyClosedEntry[]):
      Promise<RecentlyClosedWidgetElement> {
    const widget = await recentlyClosedDescriptor.initialize(0) as
        RecentlyClosedWidgetElement;
    assertTrue(!!widget);
    document.body.append(widget);
    await handler.whenCalled('updateRecentlyClosedEntries');
    await pushEntries(entries);
    scheduledTimeouts.clear();
    return widget;
  }

  test('renders zero state when there are no entries', async () => {
    const widget = await createWidget([]);

    assertTrue(isVisible(widget.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('widgetsRecentlyClosedTitle'),
        widget.$.moduleHeader.headerText);

    const zeroState =
        widget.shadowRoot.querySelector<HTMLElement>('#zeroState');
    assertTrue(isVisible(zeroState));
    assertFalse(!!widget.shadowRoot.querySelector('#entries'));
    const heading =
        widget.shadowRoot.querySelector<HTMLElement>('#zeroStateHeading');
    assertTrue(!!heading);
    assertEquals(
        loadTimeData.getString('widgetsRecentlyClosedZeroStateHeading'),
        heading.textContent.trim());
    const description =
        widget.shadowRoot.querySelector<HTMLElement>('#zeroStateDescription');
    assertTrue(!!description);
    assertEquals(
        loadTimeData.getString('widgetsRecentlyClosedZeroStateDescription'),
        description.textContent.trim());

    const openHistoryLink = widget.$.openHistoryLink;
    assertTrue(isVisible(openHistoryLink));
    assertEquals('chrome://history', openHistoryLink.getAttribute('href'));
    assertEquals(
        loadTimeData.getString('widgetsRecentlyClosedOpenHistory'),
        openHistoryLink.textContent.trim());
  });

  test('renders tab and window entries', async () => {
    const entries: RecentlyClosedEntry[] = [
      {
        sessionId: 101,
        type: RecentlyClosedEntryType.kTab,
        title: 'Cabins with hot tubs in Selfoss – Airbnb',
        url: 'https://www.airbnb.com/rooms/1',
        timeSinceClosedText: '2 min',
      },
      {
        sessionId: 102,
        type: RecentlyClosedEntryType.kWindow,
        title: 'Window · 4 tabs',
        url: null,
        timeSinceClosedText: '9 min',
      },
    ];
    const widget = await createWidget(entries);

    assertFalse(!!widget.shadowRoot.querySelector('#zeroState'));
    const rows =
        widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
    assertEquals(2, rows.length);

    assertEquals(
        'Cabins with hot tubs in Selfoss – Airbnb',
        rows[0]!.querySelector('.entry-title')!.textContent.trim());
    assertEquals(
        '2 min', rows[0]!.querySelector('.entry-time')!.textContent.trim());
    assertEquals(
        loadTimeData.getString('widgetsRecentlyClosedReopen'),
        rows[0]!.querySelector('.entry-reopen')!.textContent.trim());
    const favicon = rows[0]!.querySelector<HTMLElement>('.entry-favicon');
    assertTrue(!!favicon);
    assertTrue(favicon.style.backgroundImage.includes('airbnb.com'));
    assertFalse(!!rows[0]!.querySelector('.entry-icon'));

    assertEquals(
        'Window · 4 tabs',
        rows[1]!.querySelector('.entry-title')!.textContent.trim());
    assertEquals(
        '9 min', rows[1]!.querySelector('.entry-time')!.textContent.trim());
    const windowIcon = rows[1]!.querySelector<CrIconElement>('.entry-icon');
    assertTrue(!!windowIcon);
    assertEquals('modules:select-window', windowIcon.icon);
    assertFalse(!!rows[1]!.querySelector('.entry-favicon'));
  });

  test('hides whole rows that do not fit the entries list', async () => {
    // ResizeObserver callbacks run after a frame's rAF callbacks and the
    // widget coalesces them into the next frame, so wait for two frames.
    async function waitForResize() {
      await new Promise(resolve => requestAnimationFrame(resolve));
      await new Promise(resolve => requestAnimationFrame(resolve));
      await microtasksFinished();
    }

    function createTabEntries(firstSessionId: number): RecentlyClosedEntry[] {
      return Array.from({length: 8}, (_, i) => {
        return {
          sessionId: firstSessionId + i,
          type: RecentlyClosedEntryType.kTab,
          title: `Tab ${i}`,
          url: `https://example.com/${i}`,
          timeSinceClosedText: '2 min',
        };
      });
    }

    function assertRowsFit(widget: RecentlyClosedWidgetElement) {
      const list = widget.shadowRoot.querySelector<HTMLElement>('#entries');
      assertTrue(!!list);
      const rows = Array.from(list.querySelectorAll<HTMLElement>('.entry'));
      assertEquals(8, rows.length);
      const hiddenCount = rows.filter(row => row.hidden).length;
      assertTrue(hiddenCount > 0);
      assertTrue(hiddenCount < rows.length);
      // Only trailing rows are hidden, and visible rows are never clipped.
      assertTrue(rows.slice(rows.length - hiddenCount).every(r => r.hidden));
      const maxBottom = list.getBoundingClientRect().bottom + 0.5;
      const visibleRows = rows.filter(row => !row.hidden);
      for (const row of visibleRows) {
        assertTrue(isVisible(row));
        assertTrue(row.getBoundingClientRect().bottom <= maxBottom);
      }
      for (const row of rows.filter(row => row.hidden)) {
        assertEquals('none', getComputedStyle(row).display);
      }
      // The last visible row gets the outer bottom corners.
      const lastVisibleStyle = getComputedStyle(visibleRows.at(-1)!);
      assertEquals('16px', lastVisibleStyle.borderBottomLeftRadius);
      assertEquals('16px', lastVisibleStyle.borderBottomRightRadius);
      if (visibleRows.length > 1) {
        assertEquals(
            '4px', getComputedStyle(visibleRows[0]!).borderBottomLeftRadius);
      }
    }

    const container = document.createElement('div');
    container.style.setProperty('--ntp-module-item-border-radius', '16px');
    container.style.width = '360px';
    // Header + footer leave room for some, but not all, of the 38px rows.
    container.style.height = '200px';
    document.body.append(container);

    const widget = await recentlyClosedDescriptor.initialize(0) as
        RecentlyClosedWidgetElement;
    assertTrue(!!widget);
    container.append(widget);
    await handler.whenCalled('updateRecentlyClosedEntries');
    await pushEntries(createTabEntries(101));
    // Rows are fitted as soon as entries render, before any resize.
    assertRowsFit(widget);
    await waitForResize();
    assertRowsFit(widget);

    // Growing the widget reveals the hidden rows.
    container.style.height = '600px';
    await waitForResize();
    const rows =
        Array.from(widget.shadowRoot.querySelectorAll<HTMLElement>('.entry'));
    assertEquals(8, rows.length);
    assertTrue(rows.every(row => !row.hidden));
    assertEquals('16px', getComputedStyle(rows[7]!).borderBottomLeftRadius);
    assertEquals('4px', getComputedStyle(rows[6]!).borderBottomLeftRadius);

    // Moving the element in the DOM reconnects the resize observer.
    handler.resetResolver('updateRecentlyClosedEntries');
    widget.remove();
    container.append(widget);
    await handler.whenCalled('updateRecentlyClosedEntries');
    await microtasksFinished();
    container.style.height = '200px';
    await waitForResize();
    assertRowsFit(widget);

    // The zero state replaces the entries list; entries arriving afterwards
    // are fitted and observed again.
    await pushEntries([]);
    assertFalse(!!widget.shadowRoot.querySelector('#entries'));
    await pushEntries(createTabEntries(201));
    assertRowsFit(widget);
    container.style.height = '600px';
    await waitForResize();
    assertTrue(
        Array.from(widget.shadowRoot.querySelectorAll<HTMLElement>('.entry'))
            .every(row => !row.hidden));
  });

  test('clicking open history link records usage metrics', async () => {
    const widget = await recentlyClosedDescriptor.initialize(0) as
        RecentlyClosedWidgetElement;
    assertTrue(!!widget);
    const moduleWrapper: ModuleWrapperElement =
        document.createElement('ntp-module-wrapper');
    moduleWrapper.module = {
      descriptor: recentlyClosedDescriptor,
      element: widget,
      initialized: false,
      impressed: true,
    };
    document.body.append(moduleWrapper);
    await microtasksFinished();

    widget.$.openHistoryLink.addEventListener(
        'click', e => e.preventDefault(), {once: true});
    widget.$.openHistoryLink.click();

    assertEquals(1, metrics.count('NewTabPage.Modules.Usage'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Usage.recently_closed'));
  });

  test('clicking the disable button fires a disable module event', async () => {
    const widget = await recentlyClosedDescriptor.initialize(0) as
        RecentlyClosedWidgetElement;
    assertTrue(!!widget);
    document.body.append(widget);
    await microtasksFinished();

    const whenFired = eventToPromise('disable-module', widget);
    const disableButton =
        widget.$.moduleHeader.shadowRoot.querySelector<HTMLElement>('#disable');
    assertTrue(!!disableButton);
    disableButton.click();

    const event: DisableModuleEvent = await whenFired;
    assertEquals(
        loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('widgetsRecentlyClosedTitle')),
        event.detail.message);
  });

  test(
      'clicking entry restores it, shows reopened state, then removes row',
      async () => {
        handler.setPromiseResolveFor('restoreEntry', {restored: true});
        const entries: RecentlyClosedEntry[] = [
          {
            sessionId: 42,
            type: RecentlyClosedEntryType.kTab,
            title: 'Cabins with hot tubs in Selfoss – Airbnb',
            url: 'https://www.airbnb.com/rooms/1',
            timeSinceClosedText: '2 min',
          },
          {
            sessionId: 43,
            type: RecentlyClosedEntryType.kWindow,
            title: 'Window · 4 tabs',
            url: null,
            timeSinceClosedText: '9 min',
          },
        ];
        const widget = await createWidget(entries);

        const usageEvent = eventToPromise('usage', widget);
        const firstRow =
            widget.shadowRoot.querySelector<HTMLButtonElement>('.entry');
        assertTrue(!!firstRow);
        firstRow.click();

        await usageEvent;
        const restoredSessionId = await handler.whenCalled('restoreEntry');
        assertEquals(42, restoredSessionId);
        await microtasksFinished();

        // Row shows reopened state with check icon and "Reopened" label.
        assertTrue(firstRow.hasAttribute('reopened'));
        assertTrue(firstRow.disabled);
        const checkIcon = firstRow.querySelector<CrIconElement>('.entry-icon');
        assertTrue(!!checkIcon);
        assertEquals('cr:check', checkIcon.icon);
        assertEquals(
            loadTimeData.getString('widgetsRecentlyClosedReopened'),
            firstRow.querySelector('.entry-time')!.textContent.trim());
        assertFalse(!!firstRow.querySelector('.entry-reopen'));

        // Removal timer is scheduled for 10 seconds.
        assertEquals(1, scheduledTimeouts.size);
        const timeout = scheduledTimeouts.values().next().value!;
        assertEquals(REOPENED_DISPLAY_DURATION_MS, timeout.duration);

        // Firing the timer removes the reopened row.
        timeout.callback();
        await microtasksFinished();

        const remainingRows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        assertEquals(1, remainingRows.length);
        assertEquals(
            'Window · 4 tabs',
            remainingRows[0]!.querySelector(
                                 '.entry-title')!.textContent.trim());
      });

  test('removing last reopened entry transitions to zero state', async () => {
    handler.setPromiseResolveFor('restoreEntry', {restored: true});
    const widget = await createWidget([
      {
        sessionId: 77,
        type: RecentlyClosedEntryType.kTab,
        title: 'Only Tab',
        url: 'https://example.com/',
        timeSinceClosedText: '1 min',
      },
    ]);

    const row = widget.shadowRoot.querySelector<HTMLButtonElement>('.entry');
    assertTrue(!!row);
    row.click();
    await handler.whenCalled('restoreEntry');
    await microtasksFinished();

    const timeout = scheduledTimeouts.values().next().value!;
    timeout.callback();
    await microtasksFinished();

    assertFalse(!!widget.shadowRoot.querySelector('#entries'));
    assertTrue(isVisible(widget.shadowRoot.querySelector('#zeroState')));
  });

  test(
      'removes stale entry immediately when restore returns false',
      async () => {
        handler.setPromiseResolveFor('restoreEntry', {restored: false});
        const widget = await createWidget([
          {
            sessionId: 88,
            type: RecentlyClosedEntryType.kTab,
            title: 'Stale Tab',
            url: 'https://example.com/',
            timeSinceClosedText: '5 min',
          },
        ]);

        const row =
            widget.shadowRoot.querySelector<HTMLButtonElement>('.entry');
        assertTrue(!!row);
        row.click();
        await handler.whenCalled('restoreEntry');
        await microtasksFinished();

        assertEquals(0, scheduledTimeouts.size);
        assertFalse(!!widget.shadowRoot.querySelector('#entries'));
        assertTrue(isVisible(widget.shadowRoot.querySelector('#zeroState')));
      });

  test('updates entries when new entries are pushed', async () => {
    const widget = await createWidget([]);
    assertTrue(
        isVisible(widget.shadowRoot.querySelector<HTMLElement>('#zeroState')));

    await pushEntries([{
      sessionId: 1,
      type: RecentlyClosedEntryType.kTab,
      title: 'Example Tab',
      url: 'https://example.com/',
      timeSinceClosedText: 'Just now',
    }]);

    assertFalse(!!widget.shadowRoot.querySelector('#zeroState'));
    const rows = widget.shadowRoot.querySelectorAll<HTMLElement>('.entry');
    assertEquals(1, rows.length);
    assertEquals(
        'Example Tab',
        rows[0]!.querySelector('.entry-title')!.textContent.trim());
  });

  test(
      'defers updates while restoring and until reopened timer ends',
      async () => {
        const restoreResolver = new PromiseResolver<{restored: boolean}>();
        handler.setResultFor('restoreEntry', restoreResolver.promise);
        const tabA: RecentlyClosedEntry = {
          sessionId: 10,
          type: RecentlyClosedEntryType.kTab,
          title: 'Tab A',
          url: 'https://a.example.com/',
          timeSinceClosedText: '1 min',
        };
        const tabB: RecentlyClosedEntry = {
          sessionId: 11,
          type: RecentlyClosedEntryType.kTab,
          title: 'Tab B',
          url: 'https://b.example.com/',
          timeSinceClosedText: '3 min',
        };
        const tabC: RecentlyClosedEntry = {
          sessionId: 12,
          type: RecentlyClosedEntryType.kTab,
          title: 'Tab C',
          url: 'https://c.example.com/',
          timeSinceClosedText: 'Just now',
        };
        const widget = await createWidget([tabA, tabB]);

        // Restore the top entry.
        const firstRow =
            widget.shadowRoot.querySelector<HTMLButtonElement>('.entry');
        assertTrue(!!firstRow);
        firstRow.click();
        await handler.whenCalled('restoreEntry');

        // Browser pushes updated entries before restoreEntry replies; Tab A
        // stays visible and update is buffered while in flight.
        await pushEntries([tabB]);
        assertEquals(2, widget.shadowRoot.querySelectorAll('.entry').length);

        // Resolving restoreEntry transitions Tab A to Reopened.
        restoreResolver.resolve({restored: true});
        await microtasksFinished();
        assertTrue(firstRow.hasAttribute('reopened'));

        // Newer pushes stay buffered until the reopened timer finishes.
        // Tab A and B are still visible until all active reopen timers expire.
        await pushEntries([tabC, tabB]);
        const rows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        assertEquals(2, rows.length);
        assertEquals(
            'Tab A',
            rows[0]!.querySelector('.entry-title')!.textContent.trim());
        assertTrue(rows[0]!.hasAttribute('reopened'));
        assertEquals(
            'Tab B',
            rows[1]!.querySelector('.entry-title')!.textContent.trim());

        // Firing the timer applies the latest buffered entries.
        const timeout = scheduledTimeouts.values().next().value!;
        timeout.callback();
        await microtasksFinished();

        const finalRows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        assertEquals(2, finalRows.length);
        assertEquals(
            'Tab C',
            finalRows[0]!.querySelector('.entry-title')!.textContent.trim());
        assertEquals(
            'Tab B',
            finalRows[1]!.querySelector('.entry-title')!.textContent.trim());
      });

  test(
      'removes reopened rows individually and updates entries after last timer',
      async () => {
        handler.setPromiseResolveFor('restoreEntry', {restored: true});
        const tabA: RecentlyClosedEntry = {
          sessionId: 20,
          type: RecentlyClosedEntryType.kTab,
          title: 'Tab A',
          url: 'https://a.example.com/',
          timeSinceClosedText: '1 min',
        };
        const tabB: RecentlyClosedEntry = {
          sessionId: 21,
          type: RecentlyClosedEntryType.kTab,
          title: 'Tab B',
          url: 'https://b.example.com/',
          timeSinceClosedText: '2 min',
        };
        const tabC: RecentlyClosedEntry = {
          sessionId: 22,
          type: RecentlyClosedEntryType.kTab,
          title: 'Tab C',
          url: 'https://c.example.com/',
          timeSinceClosedText: 'Just now',
        };
        const widget = await createWidget([tabA, tabB]);

        const rows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        // Click Tab B (bottom) first, then Tab A (top).
        rows[1]!.click();
        await handler.whenCalled('restoreEntry');
        await microtasksFinished();
        await pushEntries([tabA]);

        handler.resetResolver('restoreEntry');
        handler.setPromiseResolveFor('restoreEntry', {restored: true});
        widget.shadowRoot.querySelectorAll<HTMLButtonElement>(
                             '.entry')[0]!.click();
        await handler.whenCalled('restoreEntry');
        await microtasksFinished();
        await pushEntries([tabC]);

        // Both rows stay visible as Reopened while Tab C remains deferred.
        const activeRows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        assertEquals(2, activeRows.length);
        assertEquals(
            'Tab A',
            activeRows[0]!.querySelector('.entry-title')!.textContent.trim());
        assertTrue(activeRows[0]!.hasAttribute('reopened'));
        assertEquals(
            'Tab B',
            activeRows[1]!.querySelector('.entry-title')!.textContent.trim());
        assertTrue(activeRows[1]!.hasAttribute('reopened'));

        const [firstTimer, secondTimer] =
            Array.from(scheduledTimeouts.values());
        assertTrue(!!firstTimer && !!secondTimer);

        // First timer removes Tab B immediately while Tab C stays buffered.
        firstTimer.callback();
        await microtasksFinished();
        const updatedRows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        assertEquals(1, updatedRows.length);
        assertEquals(
            'Tab A',
            updatedRows[0]!.querySelector('.entry-title')!.textContent.trim());
        assertTrue(updatedRows[0]!.hasAttribute('reopened'));

        // Last timer flushes the buffered Tab C entry.
        secondTimer.callback();
        await microtasksFinished();
        const finalRows =
            widget.shadowRoot.querySelectorAll<HTMLButtonElement>('.entry');
        assertEquals(1, finalRows.length);
        assertEquals(
            'Tab C',
            finalRows[0]!.querySelector('.entry-title')!.textContent.trim());
      });

  test(
      'clicking remove from page fires disable-module in widget platform mode',
      async () => {
        const originalWidgetPlatformEnabled =
            loadTimeData.getBoolean('widgetPlatformEnabled');
        try {
          loadTimeData.overrideValues({widgetPlatformEnabled: true});
          const widget = await recentlyClosedDescriptor.initialize(0) as
              RecentlyClosedWidgetElement;
          assertTrue(!!widget);
          document.body.append(widget);
          await microtasksFinished();

          widget.$.moduleHeader.$.menuButton.click();
          await microtasksFinished();

          const customizeButton =
              widget.$.moduleHeader.shadowRoot.querySelector<HTMLElement>(
                  '#customize-module');
          const removeButton =
              widget.$.moduleHeader.shadowRoot.querySelector<HTMLElement>(
                  '#disable');
          assertTrue(!!customizeButton && !!removeButton);
          assertEquals('Customize widgets', customizeButton.textContent.trim());
          assertEquals('Remove from page', removeButton.textContent.trim());

          const whenFired = eventToPromise('disable-module', widget);
          removeButton.click();

          const event: DisableModuleEvent = await whenFired;
          assertEquals(
              loadTimeData.getStringF(
                  'disableModuleToastMessage',
                  loadTimeData.getString('widgetsRecentlyClosedTitle')),
              event.detail.message);
        } finally {
          loadTimeData.overrideValues(
              {widgetPlatformEnabled: originalWidgetPlatformEnabled});
        }
      });
});
