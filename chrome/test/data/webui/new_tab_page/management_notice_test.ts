// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {ManagementNoticeElement, NewTabFooterDocumentRemote} from 'chrome://new-tab-page/lazy_load.js';
import {FooterClickElement, ManagementNoticeVariant, NewTabFooterHandlerRemote, newTabFooterProxyFactory} from 'chrome://new-tab-page/lazy_load.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertStyle, capture, installMock, LAYOUT_TOLERANCE_PX} from './test_support.js';

/**
 * Asserts a computed px length that comes from layout, such as height or
 * padding. Unlike assertStyle(), allows LAYOUT_TOLERANCE_PX, because layout
 * snaps these lengths to subpixel units under a fractional device scale factor.
 */
function assertStylePx(element: Element, name: string, expectedPx: number) {
  const actual = getComputedStyle(element).getPropertyValue(name).trim();
  assertTrue(actual.endsWith('px'), `${name}: ${actual}`);
  assertNear(
      expectedPx, parseFloat(actual), LAYOUT_TOLERANCE_PX,
      `${name}: ${actual}`);
}

const DEFAULT_NOTICE = {
  text: 'Managed by your organization',
  customBitmapDataUrl: null,
};

const ATTRIBUTION_URL = 'https://example.com/';
const ATTRIBUTION_LINE_1 = 'Photo by Artist';
const ATTRIBUTION_LINE_2 = 'Nature Collection';

suite('NewTabPageManagementNoticeTest', () => {
  let noticeElement: ManagementNoticeElement;
  let handler: TestMock<NewTabFooterHandlerRemote>;
  let callbackRouterRemote: NewTabFooterDocumentRemote;
  let metrics: MetricsTracker;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    handler = installMock(NewTabFooterHandlerRemote, mock => {
      const {instance, remote} = newTabFooterProxyFactory.createForTest(mock);
      newTabFooterProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
    metrics = fakeMetricsPrivate();

    noticeElement = document.createElement('ntp-management-notice');
    document.body.appendChild(noticeElement);
    await microtasksFinished();
  });

  async function setManagementNotice(
      notice: {text: string, customBitmapDataUrl: string|null}|null) {
    callbackRouterRemote.setManagementNotice(notice);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function setBackgroundAttribution(line1: string, line2 = '', url = '') {
    noticeElement.backgroundAttribution1 = line1;
    noticeElement.backgroundAttribution2 = line2;
    noticeElement.backgroundAttributionUrl = url;
    await microtasksFinished();
  }

  test('requests initial state and hides container without notice', () => {
    assertEquals(1, handler.getCallCount('updateManagementNotice'));
    assertEquals(0, handler.getCallCount('updateBackgroundAttribution'));
    assertFalse(!!noticeElement.shadowRoot.querySelector('#container'));
  });

  test(
      'fires management-notice-changed and hides container when notice is null',
      async () => {
        await setBackgroundAttribution(
            ATTRIBUTION_LINE_1, ATTRIBUTION_LINE_2, ATTRIBUTION_URL);
        assertFalse(!!noticeElement.shadowRoot.querySelector('#container'));

        const showEventPromise =
            eventToPromise('management-notice-changed', noticeElement);
        await setManagementNotice(DEFAULT_NOTICE);
        const showEvent =
            await showEventPromise as CustomEvent<{hasNotice: boolean}>;
        assertTrue(showEvent.detail.hasNotice);
        const link =
            noticeElement.shadowRoot.querySelector('#managementNoticeLink');
        assertTrue(!!link);
        assertEquals(DEFAULT_NOTICE.text, link.textContent);

        const hideEventPromise =
            eventToPromise('management-notice-changed', noticeElement);
        await setManagementNotice(null);
        const hideEvent =
            await hideEventPromise as CustomEvent<{hasNotice: boolean}>;
        assertFalse(hideEvent.detail.hasNotice);
        assertFalse(!!noticeElement.shadowRoot.querySelector('#container'));
      });

  test('renders default and custom management notice logo', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    const logoContainer = noticeElement.shadowRoot.querySelector(
        '#managementNoticeLogoContainer');
    assertTrue(!!logoContainer);
    assertFalse(logoContainer.classList.contains('custom-logo'));
    const icon = logoContainer.querySelector('cr-icon');
    assertTrue(!!icon);
    assertEquals('cr:domain', icon.getAttribute('icon'));
    assertFalse(!!logoContainer.querySelector('img'));

    const customLogoUrl = 'chrome://resources/images/chrome_logo_dark.svg';
    await setManagementNotice({
      text: DEFAULT_NOTICE.text,
      customBitmapDataUrl: customLogoUrl,
    });
    assertTrue(logoContainer.classList.contains('custom-logo'));
    const img = logoContainer.querySelector<HTMLImageElement>('img');
    assertTrue(!!img);
    assertEquals(customLogoUrl, img.src);
    assertFalse(!!logoContainer.querySelector('cr-icon'));
  });

  test(
      'clicking management notice link opens page and records metric',
      async () => {
        await setManagementNotice(DEFAULT_NOTICE);
        const link = noticeElement.shadowRoot.querySelector<HTMLElement>(
            '#managementNoticeLink');
        assertTrue(!!link);

        link.click();

        assertEquals(1, handler.getCallCount('openManagementPage'));
        assertEquals(1, metrics.count('NewTabPage.Footer.Click'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.Footer.Click',
                FooterClickElement.MANAGEMENT_NOTICE));
      });

  test('hides attribution when backgroundAttribution1 is empty', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution('', ATTRIBUTION_LINE_2, ATTRIBUTION_URL);
    assertFalse(!!noticeElement.shadowRoot.querySelector('.divider'));
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionLink'));
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionText'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    assertTrue(!!noticeElement.shadowRoot.querySelector('.divider'));
    assertTrue(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionLink'));

    await setBackgroundAttribution('', '', ATTRIBUTION_URL);
    assertFalse(!!noticeElement.shadowRoot.querySelector('.divider'));
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionLink'));
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionText'));
  });

  test('renders single-line and two-line attribution', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    const link =
        noticeElement.shadowRoot.querySelector('#backgroundAttributionLink');
    assertTrue(!!link);
    assertEquals(ATTRIBUTION_LINE_1, link.textContent);
    assertEquals(ATTRIBUTION_LINE_1, link.getAttribute('title'));

    await setBackgroundAttribution(
        ATTRIBUTION_LINE_1, ATTRIBUTION_LINE_2, ATTRIBUTION_URL);
    assertEquals('Photo by Artist, Nature Collection', link.textContent);
    assertEquals(
        'Photo by Artist, Nature Collection', link.getAttribute('title'));
  });

  test('renders non-link attribution text when url is empty', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    assertFalse(!!noticeElement.shadowRoot.querySelector('.divider'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1);
    assertTrue(!!noticeElement.shadowRoot.querySelector('.divider'));
    const text =
        noticeElement.shadowRoot.querySelector('#backgroundAttributionText');
    assertTrue(!!text);
    assertEquals(ATTRIBUTION_LINE_1, text.textContent);
    assertEquals(ATTRIBUTION_LINE_1, text.getAttribute('title'));
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionLink'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1, ATTRIBUTION_LINE_2);
    assertEquals('Photo by Artist, Nature Collection', text.textContent);
    assertEquals(
        'Photo by Artist, Nature Collection', text.getAttribute('title'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionText'));
    const link =
        noticeElement.shadowRoot.querySelector('#backgroundAttributionLink');
    assertTrue(!!link);
    assertEquals(ATTRIBUTION_LINE_1, link.textContent);
    assertEquals(ATTRIBUTION_LINE_1, link.getAttribute('title'));
  });

  test('clicking attribution link opens url and records metric', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    const link = noticeElement.shadowRoot.querySelector<HTMLElement>(
        '#backgroundAttributionLink');
    assertTrue(!!link);

    link.click();

    assertEquals(1, handler.getCallCount('openUrlInCurrentTab'));
    assertEquals(
        ATTRIBUTION_URL, await handler.whenCalled('openUrlInCurrentTab'));
    assertEquals(1, metrics.count('NewTabPage.Footer.Click'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.Footer.Click',
            FooterClickElement.BACKGROUND_ATTRIBUTION));
  });

  test('activates links with Enter key', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);

    const managementLink = noticeElement.shadowRoot.querySelector<HTMLElement>(
        '#managementNoticeLink');
    assertTrue(!!managementLink);
    const managementEvent =
        new KeyboardEvent('keydown', {key: 'Enter', cancelable: true});
    managementLink.dispatchEvent(managementEvent);
    assertTrue(managementEvent.defaultPrevented);
    assertEquals(1, handler.getCallCount('openManagementPage'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.Footer.Click', FooterClickElement.MANAGEMENT_NOTICE));

    const attributionLink = noticeElement.shadowRoot.querySelector<HTMLElement>(
        '#backgroundAttributionLink');
    assertTrue(!!attributionLink);
    const attributionEvent =
        new KeyboardEvent('keydown', {key: 'Enter', cancelable: true});
    attributionLink.dispatchEvent(attributionEvent);
    assertTrue(attributionEvent.defaultPrevented);
    assertEquals(1, handler.getCallCount('openUrlInCurrentTab'));
    assertEquals(ATTRIBUTION_URL, handler.getArgs('openUrlInCurrentTab')[0]);
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.Footer.Click',
            FooterClickElement.BACKGROUND_ATTRIBUTION));
  });

  test('ignores keys other than Enter on links', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);

    for (const selector
             of ['#managementNoticeLink', '#backgroundAttributionLink']) {
      const link =
          noticeElement.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!link);
      for (const key of ['a', ' ']) {
        const event = new KeyboardEvent('keydown', {key, cancelable: true});
        link.dispatchEvent(event);
        assertFalse(event.defaultPrevented);
      }
    }

    assertEquals(0, handler.getCallCount('openManagementPage'));
    assertEquals(0, handler.getCallCount('openUrlInCurrentTab'));
    assertEquals(0, metrics.count('NewTabPage.Footer.Click'));
  });

  test('contextmenu uses pointer coordinates and records metric', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    const container = noticeElement.shadowRoot.querySelector('#container');
    assertTrue(!!container);

    const event = new MouseEvent(
        'contextmenu', {clientX: 12, clientY: 34, cancelable: true});
    container.dispatchEvent(event);

    assertTrue(event.defaultPrevented);
    assertDeepEquals(
        {x: 12, y: 34}, await handler.whenCalled('showContextMenu'));
    assertEquals(1, metrics.count('NewTabPage.Footer.Click'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.Footer.Click', FooterClickElement.CONTEXT_MENU));
  });

  test('removes callback router listeners on disconnect', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution('Initial');

    noticeElement.remove();
    const noticeChanged = capture(noticeElement, 'management-notice-changed');
    await setManagementNotice(null);
    callbackRouterRemote.setBackgroundAttribution(
        {name: 'Ignored', url: ATTRIBUTION_URL});
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(noticeChanged.received);
    document.body.appendChild(noticeElement);
    await microtasksFinished();
    assertEquals(
        DEFAULT_NOTICE.text,
        noticeElement.shadowRoot.querySelector(
                                    '#managementNoticeLink')!.textContent);
    assertEquals(
        'Initial',
        noticeElement.shadowRoot.querySelector(
                                    '#backgroundAttributionText')!.textContent);
    assertFalse(
        !!noticeElement.shadowRoot.querySelector('#backgroundAttributionLink'));
  });

  test(
      'supports opaque and transparent variants without hardcoded placement',
      async () => {
        await setManagementNotice(DEFAULT_NOTICE);
        noticeElement.style.setProperty(
            '--color-new-tab-page-background', 'rgb(10, 20, 30)');
        noticeElement.style.setProperty(
            '--color-new-tab-footer-text', 'rgb(40, 50, 60)');
        noticeElement.style.setProperty(
            '--color-new-tab-page-attribution-foreground',
            'rgb(240, 240, 240)');

        const container = noticeElement.shadowRoot.querySelector('#container');
        assertTrue(!!container);

        assertEquals(ManagementNoticeVariant.OPAQUE, noticeElement.variant);
        assertEquals('opaque', noticeElement.getAttribute('variant'));
        assertStyle(noticeElement, 'position', 'static');
        assertStyle(container, 'background-color', 'rgb(10, 20, 30)');
        assertStyle(container, 'color', 'rgb(40, 50, 60)');
        assertStyle(container, 'border-radius', '12px');
        assertStylePx(container, 'height', 40);
        assertStylePx(container, 'padding-inline-start', 4);
        assertStylePx(container, 'padding-inline-end', 10);

        noticeElement.variant = ManagementNoticeVariant.TRANSPARENT;
        await microtasksFinished();

        assertEquals('transparent', noticeElement.getAttribute('variant'));
        assertStyle(noticeElement, 'position', 'static');
        assertStyle(container, 'background-color', 'rgba(0, 0, 0, 0)');
        assertStyle(container, 'color', 'rgb(240, 240, 240)');
        assertStyle(container, 'border-radius', '0px');
        assertStylePx(container, 'height', 32);
        assertStylePx(container, 'padding-inline-start', 0);
        assertStylePx(container, 'padding-inline-end', 0);
      });

  test(
      'enforces minimum width for logo under narrow embedder constraint',
      async () => {
        await setManagementNotice(DEFAULT_NOTICE);
        const container = noticeElement.shadowRoot.querySelector('#container');
        assertTrue(!!container);
        noticeElement.style.maxWidth = '10px';

        assertEquals(
            46, Math.round(noticeElement.getBoundingClientRect().width));
        assertEquals(46, Math.round(container.getBoundingClientRect().width));

        noticeElement.variant = ManagementNoticeVariant.TRANSPARENT;
        await microtasksFinished();

        assertEquals(
            32, Math.round(noticeElement.getBoundingClientRect().width));
        assertEquals(32, Math.round(container.getBoundingClientRect().width));
      });

  test(
      'shrinks text and keeps logo size under embedder constraint',
      async () => {
        await setManagementNotice(DEFAULT_NOTICE);
        const container = noticeElement.shadowRoot.querySelector('#container');
        assertTrue(!!container);
        const logoContainer = noticeElement.shadowRoot.querySelector(
            '#managementNoticeLogoContainer');
        assertTrue(!!logoContainer);
        const textContainer =
            noticeElement.shadowRoot.querySelector('#textContainer');
        assertTrue(!!textContainer);
        assertTrue(noticeElement.getBoundingClientRect().width > 100);

        noticeElement.style.maxWidth = '100px';

        assertEquals(
            100, Math.round(noticeElement.getBoundingClientRect().width));
        assertEquals(100, Math.round(container.getBoundingClientRect().width));
        assertEquals(
            32, Math.round(logoContainer.getBoundingClientRect().width));
        assertTrue(textContainer.scrollWidth > textContainer.clientWidth);
      });
});
