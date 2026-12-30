// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, OpenWindowsWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {computeOpenWindowsGridLayout, ModuleRegistry, openWindowsDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import type {OpenWindow, OpenWindowsPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {OpenWindowsPageHandlerRemote, openWindowsProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageModulesOpenWindowsWidgetTest', () => {
  let callbackRemote: OpenWindowsPageRemote;
  let handler: TestMock<OpenWindowsPageHandlerRemote>&
      OpenWindowsPageHandlerRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(OpenWindowsPageHandlerRemote);
    const {instance, remote} = openWindowsProxyFactory.createForTest(handler);
    callbackRemote = remote;
    openWindowsProxyFactory.setInstance(instance);
  });

  async function createOpenWindowsWidget(): Promise<OpenWindowsWidgetElement> {
    const widget =
        await openWindowsDescriptor.initialize(0) as OpenWindowsWidgetElement;
    assertTrue(!!widget);
    widget.style.width = '280px';
    widget.style.height = '328px';
    document.body.append(widget);
    await microtasksFinished();
    return widget;
  }

  function makeWindows(count: number): OpenWindow[] {
    return Array.from({length: count}, (_, i) => {
      return {
        sessionId: i + 1,
        title: i === 0 ? 'This window' : `Window ${i + 1}`,
        subtitle: `${i + 1} tabs`,
        isCurrent: i === 0,
      };
    });
  }

  async function waitForLayout() {
    await new Promise<void>(resolve => {
      requestAnimationFrame(() => requestAnimationFrame(() => resolve()));
    });
    await microtasksFinished();
  }

  test('renders module header', async () => {
    const widget = await createOpenWindowsWidget();

    assertTrue(isVisible(widget.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('widgetsOpenWindowsTitle'),
        widget.$.moduleHeader.headerText);
  });

  test('clicking the disable button fires a disable module event', async () => {
    const widget = await createOpenWindowsWidget();

    const whenFired = eventToPromise('disable-module', widget);
    const disableButton =
        widget.$.moduleHeader.shadowRoot.querySelector<HTMLElement>('#disable');
    assertTrue(!!disableButton);
    disableButton.click();

    const event: DisableModuleEvent = await whenFired;
    assertEquals(
        loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('widgetsOpenWindowsTitle')),
        event.detail.message);
  });

  test('registers descriptor in module registry', async () => {
    const module = await ModuleRegistry.getInstance().initializeModuleById(
        'open_windows', 0);
    assertTrue(!!module);
    assertEquals(openWindowsDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });

  test('renders window cards in grid', async () => {
    const widget = await createOpenWindowsWidget();
    assertEquals(1, handler.getCallCount('updateOpenWindows'));

    const sampleWindows: OpenWindow[] = [
      {
        sessionId: 1,
        title: 'This window',
        subtitle: '20 tabs',
        isCurrent: true,
      },
      {
        sessionId: 2,
        title: 'Q4 roadmap',
        subtitle: '65 tabs · 6 groups',
        isCurrent: false,
      },
    ];
    callbackRemote.setOpenWindows(
        {windows: sampleWindows, summary: '2 windows · 85 tabs'});
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const cards = widget.$.windowsGrid.querySelectorAll<HTMLButtonElement>(
        '.window-card');
    assertEquals(2, cards.length);

    assertTrue(cards[0]!.hasAttribute('current'));
    assertEquals(
        'This window',
        cards[0]!.querySelector('.window-title')!.textContent.trim());
    assertEquals(
        '20 tabs',
        cards[0]!.querySelector('.window-subtitle')!.textContent.trim());

    assertFalse(cards[1]!.hasAttribute('current'));
    assertEquals(
        'Q4 roadmap',
        cards[1]!.querySelector('.window-title')!.textContent.trim());
    assertEquals(
        '65 tabs · 6 groups',
        cards[1]!.querySelector('.window-subtitle')!.textContent.trim());
  });

  test('renders footer summary when non-empty', async () => {
    const widget = await createOpenWindowsWidget();
    assertFalse(isVisible(widget.$.summary));

    callbackRemote.setOpenWindows({
      windows: [{
        sessionId: 1,
        title: 'This window',
        subtitle: '20 tabs',
        isCurrent: true,
      }],
      summary: '3 windows · 91 tabs',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertTrue(isVisible(widget.$.summary));
    assertEquals('3 windows · 91 tabs', widget.$.summary.textContent.trim());

    callbackRemote.setOpenWindows({windows: [], summary: ''});
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(isVisible(widget.$.summary));
  });

  test('clicking a window card calls ActivateWindow', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({
      windows: [
        {
          sessionId: 1,
          title: 'This window',
          subtitle: '2 tabs',
          isCurrent: true,
        },
        {sessionId: 42, title: 'Docs', subtitle: '5 tabs', isCurrent: false},
      ],
      summary: '2 windows · 7 tabs',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const cards = widget.$.windowsGrid.querySelectorAll<HTMLButtonElement>(
        '.window-card');
    assertEquals(2, cards.length);

    const usageEvent = eventToPromise('usage', widget);
    cards[1]!.click();
    await usageEvent;

    assertEquals(1, handler.getCallCount('activateWindow'));
    assertEquals(42, await handler.whenCalled('activateWindow'));
  });

  test('clicking current window card is a no-op', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({
      windows: [
        {
          sessionId: 1,
          title: 'This window',
          subtitle: '2 tabs',
          isCurrent: true,
        },
        {sessionId: 42, title: 'Docs', subtitle: '5 tabs', isCurrent: false},
      ],
      summary: '2 windows · 7 tabs',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    let usageFired = false;
    widget.addEventListener('usage', () => {
      usageFired = true;
    });

    const currentCard = widget.$.windowsGrid.querySelector<HTMLButtonElement>(
        '.window-card[current]');
    assertTrue(!!currentCard);
    currentCard.click();

    assertFalse(usageFired);
    assertEquals(0, handler.getCallCount('activateWindow'));
  });

  test('clicking open window button calls OpenNewWindow', async () => {
    const widget = await createOpenWindowsWidget();

    assertTrue(isVisible(widget.$.openWindowButton));
    assertEquals(
        loadTimeData.getString('widgetsOpenWindowsOpenNewWindow'),
        widget.$.openWindowButton.textContent.trim());

    const usageEvent = eventToPromise('usage', widget);
    widget.$.openWindowButton.click();
    await usageEvent;
    assertEquals(1, handler.getCallCount('openNewWindow'));
  });

  test('computes grid layout', () => {
    // [windowCount, colSpan, rowSpan, width, height] ->
    // [cols, rows, windowTileCount, newWindowTileColSpan, moreWindowCount]
    const cases: Array<[number[], number[]]> = [
      [[0, 1, 1, 280, 248], [1, 1, 0, 1, 0]],
      [[1, 1, 1, 280, 248], [2, 1, 1, 1, 0]],
      [[2, 1, 1, 280, 248], [2, 1, 2, 0, 0]],
      [[3, 1, 1, 280, 248], [2, 2, 3, 1, 0]],
      [[4, 1, 1, 280, 248], [2, 2, 4, 0, 0]],
      [[5, 1, 1, 280, 248], [2, 2, 3, 0, 2]],
      [[9, 1, 1, 280, 248], [2, 2, 3, 0, 6]],
      [[7, 2, 1, 592, 248], [4, 2, 7, 1, 0]],
      [[7, 3, 1, 904, 248], [4, 2, 7, 1, 0]],
      [[7, 4, 1, 1216, 248], [8, 1, 7, 1, 0]],
      [[7, 1, 2, 280, 616], [2, 4, 7, 1, 0]],
      [[7, 2, 2, 592, 616], [2, 4, 7, 1, 0]],
      [[7, 3, 2, 904, 616], [4, 2, 7, 1, 0]],
      [[1, 2, 2, 592, 616], [1, 2, 1, 1, 0]],
      [[3, 2, 2, 592, 616], [2, 2, 3, 1, 0]],
      [[20, 2, 2, 592, 616], [4, 4, 15, 0, 5]],
      [[16, 2, 2, 592, 616], [4, 4, 16, 0, 0]],
      [[3, 1, 1, 0, 0], [2, 2, 3, 1, 0]],
    ];
    for (const [input, expected] of cases) {
      const layout = computeOpenWindowsGridLayout(
          input[0]!, input[1]!, input[2]!, input[3]!, input[4]!);
      assertDeepEquals(
          expected,
          [
            layout.cols,
            layout.rows,
            layout.windowTileCount,
            layout.newWindowTileColSpan,
            layout.moreWindowCount,
          ],
          `input: ${input}`);
    }

    const tenInTwoByTwo = computeOpenWindowsGridLayout(10, 2, 2, 592, 616);
    assertEquals(12, tenInTwoByTwo.cols * tenInTwoByTwo.rows);
    assertDeepEquals(
        {
          cols: tenInTwoByTwo.cols,
          rows: tenInTwoByTwo.rows,
          windowTileCount: 10,
          newWindowTileColSpan: 2,
          moreWindowCount: 0,
        },
        tenInTwoByTwo);
  });

  test('omits new window tile before windows load', async () => {
    const widget = await createOpenWindowsWidget();
    await waitForLayout();

    assertEquals(
        0, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertEquals(null, widget.shadowRoot.querySelector('#newWindowTile'));
    assertEquals(null, widget.shadowRoot.querySelector('#moreWindowsTile'));

    callbackRemote.setOpenWindows({windows: [], summary: ''});
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertTrue(!!widget.shadowRoot.querySelector('#newWindowTile'));
  });

  test('renders new window tile for 1 window', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({windows: makeWindows(1), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        1, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertTrue(!!widget.shadowRoot.querySelector('#newWindowTile'));
    assertEquals(null, widget.shadowRoot.querySelector('#moreWindowsTile'));
  });

  test('omits new window tile for 2 windows', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({windows: makeWindows(2), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        2, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertEquals(null, widget.shadowRoot.querySelector('#newWindowTile'));
  });

  test('renders new window tile for 3 windows', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({windows: makeWindows(3), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        3, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertTrue(!!widget.shadowRoot.querySelector('#newWindowTile'));
  });

  test('omits new window and more tiles for 4 windows', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({windows: makeWindows(4), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        4, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertEquals(null, widget.shadowRoot.querySelector('#newWindowTile'));
    assertEquals(null, widget.shadowRoot.querySelector('#moreWindowsTile'));
  });

  test('renders more windows tile for 6 windows', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({windows: makeWindows(6), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        3, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertEquals(null, widget.shadowRoot.querySelector('#newWindowTile'));
    const moreTile = widget.shadowRoot.querySelector('#moreWindowsTile');
    assertTrue(!!moreTile);
    assertEquals(
        loadTimeData.getStringF('widgetsOpenWindowsMoreWindows', 3),
        moreTile.textContent.trim());
    assertNotEquals('BUTTON', moreTile.tagName);
  });

  test(
      'clicking new window tile fires usage and calls OpenNewWindow',
      async () => {
        const widget = await createOpenWindowsWidget();
        callbackRemote.setOpenWindows({windows: makeWindows(1), summary: ''});
        await callbackRemote.$.flushForTesting();
        await waitForLayout();

        const newWindowTile =
            widget.shadowRoot.querySelector<HTMLButtonElement>(
                '#newWindowTile');
        assertTrue(!!newWindowTile);
        const usageEvent = eventToPromise('usage', widget);
        newWindowTile.click();
        await usageEvent;
        assertEquals(1, handler.getCallCount('openNewWindow'));
      });

  test('updates grid when widget col span shrinks after load', async () => {
    const widget = await createOpenWindowsWidget();
    widget.style.setProperty('--widget-col-span', '2');
    widget.style.width = '592px';
    callbackRemote.setOpenWindows({windows: makeWindows(7), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        7, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertTrue(!!widget.shadowRoot.querySelector('#newWindowTile'));
    assertEquals(null, widget.shadowRoot.querySelector('#moreWindowsTile'));

    widget.style.setProperty('--widget-col-span', '1');
    widget.style.width = '280px';
    await waitForLayout();

    assertEquals(
        3, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertEquals(null, widget.shadowRoot.querySelector('#newWindowTile'));
    const moreTile = widget.shadowRoot.querySelector('#moreWindowsTile');
    assertTrue(!!moreTile);
    assertEquals(
        loadTimeData.getStringF('widgetsOpenWindowsMoreWindows', 4),
        moreTile.textContent.trim());
  });

  test('expands grid when widget row span increases', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows({windows: makeWindows(7), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        3, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertTrue(!!widget.shadowRoot.querySelector('#moreWindowsTile'));

    widget.style.setProperty('--widget-row-span', '2');
    widget.style.height = '696px';
    await waitForLayout();

    assertEquals(
        7, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    assertTrue(!!widget.shadowRoot.querySelector('#newWindowTile'));
    assertEquals(null, widget.shadowRoot.querySelector('#moreWindowsTile'));
  });

  test('spans new window tile across remaining columns', async () => {
    const widget = await createOpenWindowsWidget();
    widget.style.setProperty('--widget-col-span', '2');
    widget.style.setProperty('--widget-row-span', '2');
    widget.style.width = '592px';
    widget.style.height = '696px';
    callbackRemote.setOpenWindows({windows: makeWindows(10), summary: ''});
    await callbackRemote.$.flushForTesting();
    await waitForLayout();

    assertEquals(
        10, widget.$.windowsGrid.querySelectorAll('.window-card').length);
    const newWindowTile =
        widget.shadowRoot.querySelector<HTMLButtonElement>('#newWindowTile');
    assertTrue(!!newWindowTile);
    assertEquals('span 2', newWindowTile.style.gridColumn);
  });
});
