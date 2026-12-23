// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, OpenWindowsWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {ModuleRegistry, openWindowsDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import type {OpenWindow, OpenWindowsPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {OpenWindowsPageHandlerRemote, openWindowsProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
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
    document.body.append(widget);
    await microtasksFinished();
    return widget;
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
    callbackRemote.setOpenWindows(sampleWindows);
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

  test('clicking a window card calls ActivateWindow', async () => {
    const widget = await createOpenWindowsWidget();
    callbackRemote.setOpenWindows([
      {sessionId: 1, title: 'This window', subtitle: '2 tabs', isCurrent: true},
      {sessionId: 42, title: 'Docs', subtitle: '5 tabs', isCurrent: false},
    ]);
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
    callbackRemote.setOpenWindows([
      {sessionId: 1, title: 'This window', subtitle: '2 tabs', isCurrent: true},
      {sessionId: 42, title: 'Docs', subtitle: '5 tabs', isCurrent: false},
    ]);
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
});
