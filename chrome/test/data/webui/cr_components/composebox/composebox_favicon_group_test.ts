// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';

import type {ComposeboxFaviconGroupElement} from 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';
import {getFaviconForPageURL, getUrlForCss} from 'chrome://resources/js/icon.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';

function createTab(overrides: Partial<TabInfo> = {}): TabInfo {
  return Object.assign(
      {
        tabId: 0,
        title: '',
        url: 'about:blank',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        isLoading: false,
        recentTab: false,
        lastActive: {internalValue: 0n},
      },
      overrides);
}

suite('ComposeboxFaviconGroupTest', () => {
  let element: ComposeboxFaviconGroupElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    element = document.createElement('composebox-favicon-group');
    document.body.appendChild(element);
    await element.updateComplete;
  });

  test(
      'Render favicon group with counter if more than three tabs added',
      async () => {
        const tabs = [
          createTab({url: 'https://google.com'}),
          createTab({url: 'https://youtube.com'}),
          createTab({url: 'https://gmail.com'}),
          createTab({url: 'https://maps.google.com'}),
        ];
        element.tabs = tabs;
        await element.updateComplete;

        const items = element.shadowRoot.querySelectorAll('.favicon-item');
        // Should show 3 favicon circles. (The +1 counter is checked separately
        // below).
        assertEquals(3, items.length);

        const counter = element.shadowRoot.querySelector('#more-items');
        assertTrue(!!counter);
        assertEquals('+1', counter.textContent.trim());
      });

  test('Render tab favicons without counter if below the limit', async () => {
    const tabs = [
      createTab({url: 'https://google.com'}),
      createTab({url: 'https://youtube.com'}),
    ];
    element.tabs = tabs;
    await element.updateComplete;

    const items = element.shadowRoot.querySelectorAll('.favicon-item');
    assertEquals(2, items.length);

    const counter = element.shadowRoot.querySelector('#more-items');
    assertFalse(!!counter);
  });

  test(
      'Prevents internal z-indexes from overlapping external flyouts',
      async () => {
        // Populate with multiple tabs to trigger overlapping coin elements
        // along with the overflow counter badge.
        element.tabs = [
          createTab({url: 'https://google.com'}),
          createTab({url: 'https://youtube.com'}),
          createTab({url: 'https://gmail.com'}),
          createTab({url: 'https://maps.google.com'}),
        ];
        await element.updateComplete;

        // Position container explicitly at top-left of the viewport with
        // fixed dimensions to establish deterministic coordinates.
        element.style.position = 'absolute';
        element.style.top = '0px';
        element.style.left = '0px';
        element.style.width = '120px';
        element.style.height = '40px';

        // Create an external floating menu overlay overlapping the favicon
        // coins area to simulate an expanded dropdown.
        const flyoutOverlay = document.createElement('div');
        flyoutOverlay.id = 'simulated-flyout';
        flyoutOverlay.style.position = 'fixed';
        flyoutOverlay.style.top = '0px';
        flyoutOverlay.style.left = '0px';
        flyoutOverlay.style.width = '200px';
        flyoutOverlay.style.height = '200px';
        flyoutOverlay.style.zIndex = '1';
        flyoutOverlay.style.backgroundColor = 'rgba(255, 255, 255, 0.95)';
        document.body.appendChild(flyoutOverlay);

        // Perform visual hit testing across representative grid points.
        // The favicon container creates an isolated stacking context, so child
        // z-indexes remain trapped inside and cannot pierce overlays.
        const hitTestCoordinates = [
          {x: 8, y: 10},
          {x: 20, y: 10},
          {x: 35, y: 10},
        ];
        for (const point of hitTestCoordinates) {
          const topElement = document.elementFromPoint(point.x, point.y);
          assertEquals(
              flyoutOverlay, topElement,
              `Overlay pierced at (${point.x}, ${point.y})`);
        }

        // Verify fallback behavior when the external overlay is hidden.
        // Hit testing at identical coordinates should reach the favicon group.
        flyoutOverlay.style.display = 'none';
        const fallbackHit = document.elementFromPoint(8, 10);
        assertTrue(
            fallbackHit !== null &&
                (fallbackHit === element || element.contains(fallbackHit) ||
                 (element.shadowRoot?.contains(fallbackHit) ?? false)),
            'Hit test failed to reach underlying favicon group');

        flyoutOverlay.remove();
      });

  test('Submitted tabs do not subscribe to live tab load updates', async () => {
    let fired = false;
    element.addEventListener('wait-for-tab-load', () => {
      fired = true;
    });

    element.submittedTabIds = new Set([1]);
    element.tabs = [
      createTab({tabId: 1, url: 'https://google.com'}),
    ];
    await element.updateComplete;

    assertFalse(fired);
  });

  test('Retain original favicon for submitted tabs', async () => {
    const callbacks: Array<(url?: string) => void> = [];
    element.addEventListener('wait-for-tab-load', (e: Event) => {
      callbacks.push((e as CustomEvent).detail.onTabLoaded);
    });

    element.tabs = [
      createTab({tabId: 1, url: 'https://google.com'}),
    ];
    await element.updateComplete;

    assertEquals(1, callbacks.length);
    callbacks[0]!('data:image/png;base64,wikipedia');
    await element.updateComplete;

    const item = element.shadowRoot.querySelector<HTMLElement>('.favicon-item');
    assertTrue(!!item);
    assertEquals(
        getUrlForCss('data:image/png;base64,wikipedia'),
        item.style.getPropertyValue('--favicon-image').trim());

    element.submittedTabIds = new Set([1]);
    await element.updateComplete;

    const faviconUrl = item.style.getPropertyValue('--favicon-image');
    assertFalse(faviconUrl.includes('wikipedia'));
    assertTrue(faviconUrl.includes('chrome://favicon2/'));
    assertTrue(faviconUrl.includes('pageUrl=https%3A%2F%2Fgoogle.com'));
  });

  test('Shows skeleton coin only while the tab is loading', async () => {
    element.tabs = [
      createTab({tabId: 1, url: 'https://google.com', isLoading: true}),
      createTab({tabId: 2, url: 'https://youtube.com'}),
    ];
    await element.updateComplete;

    const items = element.shadowRoot.querySelectorAll('.favicon-item');
    assertEquals(2, items.length);
    assertTrue(items[0]!.classList.contains('loading'));
    assertFalse(items[1]!.classList.contains('loading'));

    // The tab finishes loading and the page refreshes the tab list.
    element.tabs = [
      createTab({tabId: 1, url: 'https://google.com'}),
      createTab({tabId: 2, url: 'https://youtube.com'}),
    ];
    await element.updateComplete;
    assertEquals(
        null, element.shadowRoot.querySelector('.favicon-item.loading'));
  });

  test('Favicon load reply does not change the skeleton state', async () => {
    const callbacks: Array<(url?: string) => void> = [];
    element.addEventListener('wait-for-tab-load', (e: Event) => {
      callbacks.push((e as CustomEvent).detail.onTabLoaded);
    });
    element.tabs =
        [createTab({tabId: 1, url: 'https://google.com', isLoading: true})];
    await element.updateComplete;

    assertEquals(1, callbacks.length);
    callbacks[0]!('data:image/png;base64,abc');
    await element.updateComplete;
    assertTrue(!!element.shadowRoot.querySelector('.favicon-item.loading'));
  });

  test('Submitted tabs never show a skeleton coin', async () => {
    element.submittedTabIds = new Set([1]);
    element.tabs =
        [createTab({tabId: 1, url: 'https://google.com', isLoading: true})];
    await element.updateComplete;
    assertEquals(
        null, element.shadowRoot.querySelector('.favicon-item.loading'));
  });

  test('Favicon coin uses 16px content box with 2px border', async () => {
    element.tabs = [
      createTab({url: 'https://google.com'}),
      createTab({url: 'https://youtube.com'}),
    ];
    await element.updateComplete;

    const item = element.shadowRoot.querySelector<HTMLElement>('.favicon-item');
    assertTrue(!!item);

    const style = getComputedStyle(item);
    assertEquals('content-box', style.boxSizing);
    assertEquals(2, Math.round(parseFloat(style.borderTopWidth)));
    assertEquals('solid', style.borderTopStyle);
    assertEquals('none', style.outlineStyle);

    // Inner content-box is 16x16 matching the 16px favicon background-size,
    // with a 2px border on each side for a 20x20 outer box.
    assertEquals(20, item.offsetWidth);
    assertEquals(20, item.offsetHeight);
    assertEquals(16, item.clientWidth);
    assertEquals(16, item.clientHeight);
  });

  function captureLoadRequests() {
    const requests: Array<{
      tabId: number,
      onTabLoaded: (url?: string) => void,
    }> = [];
    element.addEventListener('wait-for-tab-load', (e: Event) => {
      requests.push((e as CustomEvent).detail);
    });
    return requests;
  }

  function getFaviconImage(): string {
    const item = element.shadowRoot.querySelector<HTMLElement>('.favicon-item');
    assertTrue(!!item);
    return item.style.getPropertyValue('--favicon-image').trim();
  }

  test(
      'Keeps cached favicon during same-origin navigation until reload',
      async () => {
        const requests = captureLoadRequests();

        element.tabs = [
          createTab({tabId: 1, url: 'https://en.wikipedia.org/wiki/Dog'}),
        ];
        await element.updateComplete;
        assertEquals(1, requests.length);
        assertEquals(1, requests[0]!.tabId);

        const initialFavicon = 'data:image/png;base64,dog';
        requests[0]!.onTabLoaded(initialFavicon);
        await element.updateComplete;
        assertEquals(getUrlForCss(initialFavicon), getFaviconImage());

        // Navigating within the same origin retains the cached favicon until
        // the new page's favicon resolves, while still requesting a refresh.
        element.tabs = [
          createTab({tabId: 1, url: 'https://en.wikipedia.org/wiki/Cat'}),
        ];
        await element.updateComplete;
        assertEquals(2, requests.length);
        assertEquals(1, requests[1]!.tabId);
        assertEquals(getUrlForCss(initialFavicon), getFaviconImage());

        const updatedFavicon = 'data:image/png;base64,cat';
        requests[1]!.onTabLoaded(updatedFavicon);
        await element.updateComplete;
        assertEquals(getUrlForCss(updatedFavicon), getFaviconImage());

        // Re-updating tabs with the same loaded URL keeps the cached favicon
        // without firing a duplicate wait-for-tab-load request.
        element.tabs = [
          createTab({tabId: 1, url: 'https://en.wikipedia.org/wiki/Cat'}),
        ];
        await element.updateComplete;
        assertEquals(2, requests.length);
        assertEquals(getUrlForCss(updatedFavicon), getFaviconImage());
      });

  test(
      'Clears cached favicon immediately on cross-origin navigation',
      async () => {
        const requests = captureLoadRequests();

        element.tabs = [
          createTab({tabId: 1, url: 'https://en.wikipedia.org/wiki/Dog'}),
        ];
        await element.updateComplete;
        assertEquals(1, requests.length);

        const initialFavicon = 'data:image/png;base64,dog';
        requests[0]!.onTabLoaded(initialFavicon);
        await element.updateComplete;
        assertEquals(getUrlForCss(initialFavicon), getFaviconImage());

        const nextUrl = 'https://example.com/page';
        element.tabs = [createTab({tabId: 1, url: nextUrl})];
        await element.updateComplete;
        assertEquals(2, requests.length);
        assertEquals(1, requests[1]!.tabId);
        assertEquals(getFaviconForPageURL(nextUrl, false), getFaviconImage());
      });

  test(
      'Clears cached favicon on non-http(s) or invalid URL navigation',
      async () => {
        const requests = captureLoadRequests();

        // Opaque origins serialize to 'null' and must not share favicons.
        element.tabs = [createTab({tabId: 1, url: 'data:text/html,first'})];
        await element.updateComplete;
        assertEquals(1, requests.length);
        requests[0]!.onTabLoaded('data:image/png;base64,opaque');
        await element.updateComplete;
        assertEquals(
            getUrlForCss('data:image/png;base64,opaque'), getFaviconImage());

        const nextOpaqueUrl = 'data:text/html,second';
        element.tabs = [createTab({tabId: 1, url: nextOpaqueUrl})];
        await element.updateComplete;
        assertEquals(2, requests.length);
        assertEquals(
            getFaviconForPageURL(nextOpaqueUrl, false), getFaviconImage());

        // Distinct file: URLs share the 'file://' origin string in Blink and
        // must not reuse favicons across files.
        element.tabs = [createTab({tabId: 1, url: 'file:///first.html'})];
        await element.updateComplete;
        assertEquals(3, requests.length);
        requests[2]!.onTabLoaded('data:image/png;base64,localfile');
        await element.updateComplete;
        assertEquals(
            getUrlForCss('data:image/png;base64,localfile'), getFaviconImage());

        const nextFileUrl = 'file:///second.html';
        element.tabs = [createTab({tabId: 1, url: nextFileUrl})];
        await element.updateComplete;
        assertEquals(4, requests.length);
        assertEquals(
            getFaviconForPageURL(nextFileUrl, false), getFaviconImage());

        // Invalid URLs must clear the cached favicon without throwing.
        element.tabs = [createTab({tabId: 1, url: 'https://example.com/a'})];
        await element.updateComplete;
        assertEquals(5, requests.length);
        requests[4]!.onTabLoaded('data:image/png;base64,example');
        await element.updateComplete;
        assertEquals(
            getUrlForCss('data:image/png;base64,example'), getFaviconImage());

        const invalidUrl = 'not-a-valid-url';
        element.tabs = [createTab({tabId: 1, url: invalidUrl})];
        await element.updateComplete;
        assertEquals(6, requests.length);
        assertEquals(
            getFaviconForPageURL(invalidUrl, false), getFaviconImage());

        // A blob: URL shares the creator's origin while changing protocol, so
        // it must not reuse the cached http(s) favicon.
        element.tabs = [createTab({tabId: 1, url: 'https://example.com/a'})];
        await element.updateComplete;
        assertEquals(7, requests.length);
        requests[6]!.onTabLoaded('data:image/png;base64,example');
        await element.updateComplete;
        assertEquals(
            getUrlForCss('data:image/png;base64,example'), getFaviconImage());

        const blobUrl = 'blob:https://example.com/1234';
        element.tabs = [createTab({tabId: 1, url: blobUrl})];
        await element.updateComplete;
        assertEquals(8, requests.length);
        assertEquals(getFaviconForPageURL(blobUrl, false), getFaviconImage());
      });
});
