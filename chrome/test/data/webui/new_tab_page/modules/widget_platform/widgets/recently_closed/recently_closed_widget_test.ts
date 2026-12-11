// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, ModuleWrapperElement, RecentlyClosedWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {recentlyClosedDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import type {CrIconElement, RecentlyClosedEntry, RecentlyClosedPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {RecentlyClosedEntryType, RecentlyClosedPageHandlerRemote, recentlyClosedProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageModulesRecentlyClosedWidgetTest', () => {
  let metrics: MetricsTracker;

  let callbackRemote: RecentlyClosedPageRemote;
  let handler: TestMock<RecentlyClosedPageHandlerRemote>&
      RecentlyClosedPageHandlerRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();
    handler = TestMock.fromClass(RecentlyClosedPageHandlerRemote);
    const {instance, remote} =
        recentlyClosedProxyFactory.createForTest(handler);
    callbackRemote = remote;
    recentlyClosedProxyFactory.setInstance(instance);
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
        type: RecentlyClosedEntryType.kTab,
        title: 'Cabins with hot tubs in Selfoss – Airbnb',
        url: 'https://www.airbnb.com/rooms/1',
        timeSinceClosedText: '2 min',
      },
      {
        type: RecentlyClosedEntryType.kWindow,
        title: 'Window · 4 tabs',
        url: null,
        timeSinceClosedText: '9 min',
      },
    ];
    const widget = await createWidget(entries);

    assertFalse(!!widget.shadowRoot.querySelector('#zeroState'));
    const rows = widget.shadowRoot.querySelectorAll<HTMLElement>('.entry');
    assertEquals(2, rows.length);

    assertEquals(
        'Cabins with hot tubs in Selfoss – Airbnb',
        rows[0]!.querySelector('.entry-title')!.textContent.trim());
    assertEquals(
        '2 min', rows[0]!.querySelector('.entry-time')!.textContent.trim());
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

  test('updates entries when new entries are pushed', async () => {
    const widget = await createWidget([]);
    assertTrue(
        isVisible(widget.shadowRoot.querySelector<HTMLElement>('#zeroState')));

    await pushEntries([{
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
});
