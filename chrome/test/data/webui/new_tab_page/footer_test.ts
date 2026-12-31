// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {FooterElement, NewTabFooterDocumentRemote} from 'chrome://new-tab-page/lazy_load.js';
import {FooterClickElement, FooterVariant, NewTabFooterHandlerRemote, newTabFooterProxyFactory} from 'chrome://new-tab-page/lazy_load.js';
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

suite('NewTabPageFooterTest', () => {
  let footer: FooterElement;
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

    footer = document.createElement('ntp-footer');
    document.body.appendChild(footer);
    await microtasksFinished();
  });

  async function setManagementNotice(
      notice: {text: string, customBitmapDataUrl: string|null}|null) {
    callbackRouterRemote.setManagementNotice(notice);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function setBackgroundAttribution(line1: string, line2 = '', url = '') {
    footer.backgroundAttribution1 = line1;
    footer.backgroundAttribution2 = line2;
    footer.backgroundAttributionUrl = url;
    await microtasksFinished();
  }

  test('requests initial state and hides container without notice', () => {
    assertEquals(1, handler.getCallCount('updateManagementNotice'));
    assertEquals(0, handler.getCallCount('updateBackgroundAttribution'));
    assertFalse(!!footer.shadowRoot.querySelector('#container'));
  });

  test(
      'fires management-notice-changed and hides container when notice is null',
      async () => {
        await setBackgroundAttribution(
            ATTRIBUTION_LINE_1, ATTRIBUTION_LINE_2, ATTRIBUTION_URL);
        assertFalse(!!footer.shadowRoot.querySelector('#container'));

        const showEventPromise =
            eventToPromise('management-notice-changed', footer);
        await setManagementNotice(DEFAULT_NOTICE);
        const showEvent =
            await showEventPromise as CustomEvent<{hasNotice: boolean}>;
        assertTrue(showEvent.detail.hasNotice);
        const link = footer.shadowRoot.querySelector('#managementNoticeLink');
        assertTrue(!!link);
        assertEquals(DEFAULT_NOTICE.text, link.textContent);

        const hideEventPromise =
            eventToPromise('management-notice-changed', footer);
        await setManagementNotice(null);
        const hideEvent =
            await hideEventPromise as CustomEvent<{hasNotice: boolean}>;
        assertFalse(hideEvent.detail.hasNotice);
        assertFalse(!!footer.shadowRoot.querySelector('#container'));
      });

  test('renders default and custom management notice logo', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    const logoContainer =
        footer.shadowRoot.querySelector('#managementNoticeLogoContainer');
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
        const link = footer.shadowRoot.querySelector<HTMLElement>(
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
    assertFalse(!!footer.shadowRoot.querySelector('.divider'));
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionLink'));
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionText'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    assertTrue(!!footer.shadowRoot.querySelector('.divider'));
    assertTrue(!!footer.shadowRoot.querySelector('#backgroundAttributionLink'));

    await setBackgroundAttribution('', '', ATTRIBUTION_URL);
    assertFalse(!!footer.shadowRoot.querySelector('.divider'));
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionLink'));
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionText'));
  });

  test('renders single-line and two-line attribution', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    const link = footer.shadowRoot.querySelector('#backgroundAttributionLink');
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
    assertFalse(!!footer.shadowRoot.querySelector('.divider'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1);
    assertTrue(!!footer.shadowRoot.querySelector('.divider'));
    const text = footer.shadowRoot.querySelector('#backgroundAttributionText');
    assertTrue(!!text);
    assertEquals(ATTRIBUTION_LINE_1, text.textContent);
    assertEquals(ATTRIBUTION_LINE_1, text.getAttribute('title'));
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionLink'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1, ATTRIBUTION_LINE_2);
    assertEquals('Photo by Artist, Nature Collection', text.textContent);
    assertEquals(
        'Photo by Artist, Nature Collection', text.getAttribute('title'));

    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionText'));
    const link = footer.shadowRoot.querySelector('#backgroundAttributionLink');
    assertTrue(!!link);
    assertEquals(ATTRIBUTION_LINE_1, link.textContent);
    assertEquals(ATTRIBUTION_LINE_1, link.getAttribute('title'));
  });

  test('clicking attribution link opens url and records metric', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution(ATTRIBUTION_LINE_1, '', ATTRIBUTION_URL);
    const link = footer.shadowRoot.querySelector<HTMLElement>(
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

    const managementLink =
        footer.shadowRoot.querySelector<HTMLElement>('#managementNoticeLink');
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

    const attributionLink = footer.shadowRoot.querySelector<HTMLElement>(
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
      const link = footer.shadowRoot.querySelector<HTMLElement>(selector);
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
    const container = footer.shadowRoot.querySelector('#container');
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

  test('contextmenu falls back to container bounds at (0, 0)', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    const container = footer.shadowRoot.querySelector('#container');
    assertTrue(!!container);
    footer.style.margin = '16px';
    const rect = container.getBoundingClientRect();

    const event = new MouseEvent(
        'contextmenu', {clientX: 0, clientY: 0, cancelable: true});
    container.dispatchEvent(event);

    assertTrue(event.defaultPrevented);
    const point = await handler.whenCalled('showContextMenu');
    assertDeepEquals(
        {x: Math.round(rect.left), y: Math.round(rect.bottom)}, point);
    assertTrue(point.x > 0 && point.y > 0);
    assertEquals(1, metrics.count('NewTabPage.Footer.Click'));
    assertEquals(
        1,
        metrics.count(
            'NewTabPage.Footer.Click', FooterClickElement.CONTEXT_MENU));
  });

  test('removes callback router listeners on disconnect', async () => {
    await setManagementNotice(DEFAULT_NOTICE);
    await setBackgroundAttribution('Initial');

    footer.remove();
    const noticeChanged = capture(footer, 'management-notice-changed');
    await setManagementNotice(null);
    callbackRouterRemote.setBackgroundAttribution(
        {name: 'Ignored', url: ATTRIBUTION_URL});
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(noticeChanged.received);
    document.body.appendChild(footer);
    await microtasksFinished();
    assertEquals(
        DEFAULT_NOTICE.text,
        footer.shadowRoot.querySelector('#managementNoticeLink')!.textContent);
    assertEquals(
        'Initial',
        footer.shadowRoot.querySelector(
            '#backgroundAttributionText')!.textContent);
    assertFalse(
        !!footer.shadowRoot.querySelector('#backgroundAttributionLink'));
  });

  test(
      'supports opaque and transparent variants without hardcoded placement',
      async () => {
        await setManagementNotice(DEFAULT_NOTICE);
        footer.style.setProperty(
            '--color-new-tab-page-background', 'rgb(10, 20, 30)');
        footer.style.setProperty(
            '--color-new-tab-footer-text', 'rgb(40, 50, 60)');
        footer.style.setProperty(
            '--color-new-tab-page-attribution-foreground',
            'rgb(240, 240, 240)');

        const container = footer.shadowRoot.querySelector('#container');
        assertTrue(!!container);

        assertEquals(FooterVariant.OPAQUE, footer.variant);
        assertEquals('opaque', footer.getAttribute('variant'));
        assertStyle(footer, 'position', 'static');
        assertStyle(container, 'background-color', 'rgb(10, 20, 30)');
        assertStyle(container, 'color', 'rgb(40, 50, 60)');
        assertStyle(container, 'border-radius', '12px');
        assertStylePx(container, 'height', 40);
        assertStylePx(container, 'padding-inline-start', 4);
        assertStylePx(container, 'padding-inline-end', 10);

        footer.variant = FooterVariant.TRANSPARENT;
        await microtasksFinished();

        assertEquals('transparent', footer.getAttribute('variant'));
        assertStyle(footer, 'position', 'static');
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
        const container = footer.shadowRoot.querySelector('#container');
        assertTrue(!!container);
        footer.style.maxWidth = '10px';

        assertEquals(46, Math.round(footer.getBoundingClientRect().width));
        assertEquals(46, Math.round(container.getBoundingClientRect().width));

        footer.variant = FooterVariant.TRANSPARENT;
        await microtasksFinished();

        assertEquals(32, Math.round(footer.getBoundingClientRect().width));
        assertEquals(32, Math.round(container.getBoundingClientRect().width));
      });

  test(
      'shrinks text and keeps logo size under embedder constraint',
      async () => {
        await setManagementNotice(DEFAULT_NOTICE);
        const container = footer.shadowRoot.querySelector('#container');
        assertTrue(!!container);
        const logoContainer =
            footer.shadowRoot.querySelector('#managementNoticeLogoContainer');
        assertTrue(!!logoContainer);
        const textContainer = footer.shadowRoot.querySelector('#textContainer');
        assertTrue(!!textContainer);
        assertTrue(footer.getBoundingClientRect().width > 100);

        footer.style.maxWidth = '100px';

        assertEquals(100, Math.round(footer.getBoundingClientRect().width));
        assertEquals(100, Math.round(container.getBoundingClientRect().width));
        assertEquals(
            32, Math.round(logoContainer.getBoundingClientRect().width));
        assertTrue(textContainer.scrollWidth > textContainer.clientWidth);
      });
});
