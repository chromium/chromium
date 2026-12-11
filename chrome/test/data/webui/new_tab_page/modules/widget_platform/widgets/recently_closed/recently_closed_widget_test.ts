// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, ModuleWrapperElement, RecentlyClosedWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {recentlyClosedDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageModulesRecentlyClosedWidgetTest', () => {
  let metrics: MetricsTracker;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();
  });

  test('renders header, zero state, and open history link', async () => {
    const widget = await recentlyClosedDescriptor.initialize(0) as
        RecentlyClosedWidgetElement;
    assertTrue(!!widget);
    document.body.append(widget);
    await microtasksFinished();

    assertTrue(isVisible(widget.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('widgetsRecentlyClosedTitle'),
        widget.$.moduleHeader.headerText);

    const zeroState =
        widget.shadowRoot.querySelector<HTMLElement>('#zeroState');
    assertTrue(isVisible(zeroState));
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
});
