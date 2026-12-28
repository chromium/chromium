// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://lens-overlay/lens_overlay_app.js';

import {BrowserProxyImpl} from 'chrome-untrusted://lens-overlay/browser_proxy.js';
import {UserAction} from 'chrome-untrusted://lens-overlay/lens.mojom-webui.js';
import type {LensOverlayAppElement} from 'chrome-untrusted://lens-overlay/lens_overlay_app.js';
import {loadTimeData} from 'chrome-untrusted://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome-untrusted://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome-untrusted://webui-test/metrics_test_support.js';
import {isVisible, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {waitAfterNextRender} from '../utils/render_utils.js';

import {TestLensOverlayBrowserProxy} from './test_overlay_browser_proxy.js';

suite('OverlayAskAboutThisPageButton', () => {
  let testBrowserProxy: TestLensOverlayBrowserProxy;
  let lensOverlayElement: LensOverlayAppElement;
  let metrics: MetricsTracker;

  async function createOverlay(
      showAskAboutThisPageButton: boolean,
      enablePrivacyNotice: boolean = false) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      'enableOverlayContextualSearchbox': true,
      'enablePrivacyNotice': enablePrivacyNotice,
      'showAskAboutThisPageButton': showAskAboutThisPageButton,
    });

    testBrowserProxy = new TestLensOverlayBrowserProxy();
    BrowserProxyImpl.setInstance(testBrowserProxy);

    lensOverlayElement = document.createElement('lens-overlay-app');
    await testBrowserProxy.handler.whenCalled('getOverlayInvocationSource');
    document.body.appendChild(lensOverlayElement);
    metrics = fakeMetricsPrivate();
    await microtasksFinished();
  }

  test('HiddenWhenDisabled', async () => {
    await createOverlay(/*showAskAboutThisPageButton=*/ false);
    assertFalse(isVisible(lensOverlayElement.$.askAboutThisPageButton));
    assertTrue(isVisible(lensOverlayElement.$.moreOptions));
  });

  test('VisibleWithIconLabelAndPositionWhenEnabled', async () => {
    await createOverlay(/*showAskAboutThisPageButton=*/ true);
    const askButton = lensOverlayElement.$.askAboutThisPageButton;
    const moreOptionsButton = lensOverlayElement.$.moreOptionsButton;
    const closeButton = lensOverlayElement.$.closeButton;

    assertTrue(isVisible(askButton));
    assertTrue(isVisible(lensOverlayElement.$.moreOptions));
    assertTrue(isVisible(moreOptionsButton));
    assertEquals('Ask about this page', askButton.textContent.trim());

    const icon = lensOverlayElement.shadowRoot.querySelector<HTMLElement>(
        '#askAboutThisPageIcon');
    assertTrue(icon !== null);
    assertTrue(isVisible(icon));

    const askRect = askButton.getBoundingClientRect();
    const moreOptionsRect = moreOptionsButton.getBoundingClientRect();
    const closeRect = closeButton.getBoundingClientRect();

    // Button matches height of the adjacent buttons and is lengthened to fit
    // the icon and label.
    assertEquals(closeRect.height, askRect.height);
    assertTrue(askRect.width > closeRect.width);

    // Button sits to the left of More options and Close with the 12px flex gap.
    assertTrue(askRect.right < moreOptionsRect.left);
    assertTrue(moreOptionsRect.right < closeRect.left);
    assertEquals(12, Math.round(moreOptionsRect.left - askRect.right));
    assertEquals(12, Math.round(closeRect.left - moreOptionsRect.right));
  });

  test('HiddenWhenSidePanelOpens', async () => {
    await createOverlay(/*showAskAboutThisPageButton=*/ true);
    assertTrue(isVisible(lensOverlayElement.$.askAboutThisPageButton));

    testBrowserProxy.page.notifyResultsPanelOpened();
    await waitAfterNextRender();
    await microtasksFinished();

    assertFalse(isVisible(lensOverlayElement.$.askAboutThisPageButton));
  });

  test('HiddenWhenContextualSearchboxVisible', async () => {
    await createOverlay(/*showAskAboutThisPageButton=*/ true);
    assertTrue(isVisible(lensOverlayElement.$.askAboutThisPageButton));

    testBrowserProxy.page.shouldShowContextualSearchBox(true);
    await waitAfterNextRender();
    await microtasksFinished();

    assertFalse(isVisible(lensOverlayElement.$.askAboutThisPageButton));
  });

  test('PrivacyNoticePositionedBelowButton', async () => {
    await createOverlay(
        /*showAskAboutThisPageButton=*/ true, /*enablePrivacyNotice=*/ true);
    const askButton = lensOverlayElement.$.askAboutThisPageButton;
    const privacyNotice =
        lensOverlayElement.shadowRoot.querySelector<HTMLElement>(
            '#privacyNotice');
    assertTrue(isVisible(askButton));
    assertTrue(privacyNotice !== null);
    assertTrue(isVisible(privacyNotice));

    const askRect = askButton.getBoundingClientRect();
    const privacyRect = privacyNotice.getBoundingClientRect();
    assertEquals(18, Math.round(privacyRect.top - askRect.bottom));
    assertEquals(Math.round(askRect.right), Math.round(privacyRect.right));
  });

  test('ClickRecordsMetricsAndCallsHandler', async () => {
    await createOverlay(/*showAskAboutThisPageButton=*/ true);
    assertTrue(isVisible(lensOverlayElement.$.askAboutThisPageButton));

    lensOverlayElement.$.askAboutThisPageButton.click();

    assertEquals(1, metrics.count('Lens.Overlay.Overlay.UserAction'));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.UserAction', UserAction.kAskAboutThisPage));
    assertEquals(
        1,
        metrics.count(
            'Lens.Overlay.Overlay.ByInvocationSource.AppMenu.UserAction',
            UserAction.kAskAboutThisPage));
    const action = await testBrowserProxy.handler.whenCalled(
        'recordUkmAndTaskCompletionForLensOverlayInteraction');
    assertEquals(UserAction.kAskAboutThisPage, action);
    await testBrowserProxy.handler.whenCalled(
        'askAboutThisPageRequestedByOverlay');
  });
});
