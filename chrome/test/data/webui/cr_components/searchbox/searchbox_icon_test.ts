// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/searchbox/searchbox_icon.js';
import 'chrome://webui-test/strings.m.js';

import {createAutocompleteMatch, createSuggestTemplateInfo} from 'chrome://resources/cr_components/search/autocomplete_match_utils.js';
import {SearchboxBrowserProxy} from 'chrome://resources/cr_components/searchbox/searchbox_browser_proxy.js';
import type {SearchboxIconElement} from 'chrome://resources/cr_components/searchbox/searchbox_icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {BadgeType} from 'chrome://resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertIconMaskImageUrl} from './searchbox_test_utils.js';
import {TestSearchboxBrowserProxy} from './test_searchbox_browser_proxy.js';

const HISTORY_URL: string = 'history-url';
const DSE_FAVICON_URL: string = 'chrome://favicon2/?iconUrl=' +
    'https%3A%2F%2Fbing.com%2Ffavicon.ico&size=16&scaleFactor=1x&' +
    'forceEmptyDefaultFavicon=1';

function assertFaviconUrl(
    faviconImageUrl: URL, destinationUrl: string, scaleFactor: number,
    isTopChromeSearchbox: boolean) {
  assertEquals(faviconImageUrl.searchParams.get('size'), '16');
  assertEquals(
      faviconImageUrl.searchParams.get('scaleFactor'), `${scaleFactor}x`);
  assertEquals(faviconImageUrl.searchParams.get('pageUrl'), destinationUrl);
  assertEquals(
      faviconImageUrl.searchParams.get('allowGoogleServerFallback'), '0');
  // Top-chrome searchbox (i.e. WebUI Omnibox) should NOT force light-mode
  // icons in order to remain reactive to browser theme state (light/dark
  // mode).
  assertEquals(
      faviconImageUrl.searchParams.has('forceLightMode'),
      !isTopChromeSearchbox);
  assertEquals(
      faviconImageUrl.searchParams.get('forceEmptyDefaultFavicon'), '1');
}

suite('CrComponentsSearchboxIconTest', () => {
  let icon: SearchboxIconElement;
  let testProxy: TestSearchboxBrowserProxy;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isLensSearchbox: false,
      isTopChromeSearchbox: false,
      searchboxDefaultIcon: '',
    });
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);

    icon = document.createElement('cr-searchbox-icon');
    icon.match = createAutocompleteMatch();
    document.body.appendChild(icon);
  });

  test('container has aria-hidden and empty alt on images', () => {
    assertEquals('true', icon.$.container.getAttribute('aria-hidden'));
    assertEquals('', icon.$.image.getAttribute('alt'));
    assertEquals('', icon.$.faviconImage.getAttribute('alt'));
    assertEquals('', icon.$.iconImg.getAttribute('alt'));
  });

  test('dot badge shown when the server sends one', async () => {
    icon.match = createAutocompleteMatch();
    await microtasksFinished();
    assertFalse(!!icon.shadowRoot.querySelector('#badge'));

    icon.match = createAutocompleteMatch({
      suggestTemplate:
          createSuggestTemplateInfo({typeIconBadge: BadgeType.kDot}),
    });
    await microtasksFinished();
    const badge = icon.shadowRoot.querySelector('#badge.dot');
    assertTrue(!!badge);

    const dotSizePx = 6;
    const defaultInsetPx = 6;
    const customIconSize = '20px';
    const customInsetPx = 5;
    const subpixelTolerancePx = 0.5;
    for (const [iconSize, inset] of [
             [null, defaultInsetPx],
             [customIconSize, customInsetPx],
    ] as const) {
      if (iconSize) {
        icon.style.setProperty(
            '--cr-searchbox-results-search-icon-size', iconSize);
      }
      const badgeRect = badge.getBoundingClientRect();
      const containerRect = icon.$.container.getBoundingClientRect();
      assertTrue(
          Math.abs(badgeRect.width - dotSizePx) < subpixelTolerancePx,
          `width: ${badgeRect.width}`);
      assertTrue(
          Math.abs(badgeRect.height - dotSizePx) < subpixelTolerancePx,
          `height: ${badgeRect.height}`);
      assertTrue(
          Math.abs(badgeRect.top - (containerRect.top + inset)) <
              subpixelTolerancePx,
          `top: ${badgeRect.top} vs ${containerRect.top + inset}`);
      assertTrue(
          Math.abs(badgeRect.right - (containerRect.right - inset)) <
              subpixelTolerancePx,
          `right: ${badgeRect.right} vs ${containerRect.right - inset}`);
    }

    // The searchbox input icon never shows a badge.
    icon.inSearchbox = true;
    await microtasksFinished();
    assertFalse(!!icon.shadowRoot.querySelector('#badge'));
  });

  test('icon and images are not user-selectable', () => {
    assertEquals('none', window.getComputedStyle(icon).userSelect);
    assertEquals('none', window.getComputedStyle(icon.$.image).userSelect);
    assertEquals(
        'none', window.getComputedStyle(icon.$.faviconImage).userSelect);
    assertEquals('none', window.getComputedStyle(icon.$.iconImg).userSelect);
  });

  test('entity image shown on load', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.image = {url: '#', dominantColor: ''};
    icon.match = match;

    await microtasksFinished();

    const image = icon.$.image;
    const loadPromise = eventToPromise('load', image);
    image.dispatchEvent(new Event('load'));

    await loadPromise;

    assertTrue(isVisible(image));
  });

  test('image and icon URLs are encoded', async () => {
    // Regression test for crbug.com/501729582.
    const match = createAutocompleteMatch();
    const unsafeUrl = 'https://example.com/image.png?a=b&c=d';
    match.suggestTemplate.image = {url: unsafeUrl, dominantColor: ''};
    match.iconUrl = unsafeUrl;
    icon.match = match;

    await microtasksFinished();

    const image = icon.$.image;
    assertEquals(
        image.getAttribute('src'),
        '//image?staticEncode=true&encodeType=webp&url=https%3A%2F%2Fexample.com%2Fimage.png%3Fa%3Db%26c%3Dd');

    const iconImg = icon.$.iconImg;
    assertEquals(
        iconImg.getAttribute('src'),
        '//image?staticEncode=true&encodeType=webp&url=https%3A%2F%2Fexample.com%2Fimage.png%3Fa%3Db%26c%3Dd');
  });

  test('entity image hidden on error', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.image = {url: '#', dominantColor: ''};
    icon.match = match;

    await microtasksFinished();

    const image = icon.$.image;
    const errorPromise = eventToPromise('error', image);
    image.dispatchEvent(new Event('error'));

    await errorPromise;

    assertFalse(isVisible(image));
  });

  for (const isTopChromeSearchbox of [true, false]) {
    test(
        `favicon image src and srcset are correct w/ isTopChromeSearchbox=${
            isTopChromeSearchbox}`,
        async () => {
          loadTimeData.overrideValues(
              {searchboxDefaultIcon: 'hello.svg', isTopChromeSearchbox});
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          icon = document.createElement('cr-searchbox-icon');
          document.body.appendChild(icon);

          const match = createAutocompleteMatch();
          match.isSearchType = false;
          match.type = HISTORY_URL;
          match.destinationUrl = 'http://www.fake-url-no-favicon.com/';
          icon.match = match;

          await microtasksFinished();

          const faviconImage = icon.$.faviconImage;
          // No favicon image should be rendered when the favicon service
          // doesn't find one for the given destination URL.
          assertFalse(isVisible(faviconImage));
          assertTrue(!!faviconImage.getAttribute('src'));

          const faviconImageUrl = new URL(faviconImage.getAttribute('src')!);
          assertFaviconUrl(
              faviconImageUrl, match.destinationUrl,
              /* scaleFactor= */ 1, isTopChromeSearchbox);

          const srcset = faviconImage.getAttribute('srcset');
          assertTrue(!!srcset);
          const faviconImageSrcSet = srcset.split(', ');
          assertEquals(faviconImageSrcSet.length, 2);
          for (let i = 0; i < faviconImageSrcSet.length; i++) {
            const [src, scaleFactor] = faviconImageSrcSet[i]!.split(' ');
            assertTrue(!!src);
            assertTrue(!!scaleFactor);
            assertFaviconUrl(
                new URL(src), match.destinationUrl,
                /* scaleFactor= */ i + 1, isTopChromeSearchbox);
            assertEquals(scaleFactor, `${i + 1}x`);
          }
        });
  }

  test('favicon image shown on load', async () => {
    const match = createAutocompleteMatch();
    match.isSearchType = false;
    match.type = HISTORY_URL;
    match.destinationUrl = 'http://www.example.com/';
    match.iconPath = 'globe.svg';
    icon.match = match;

    await microtasksFinished();

    const vectorIcon = icon.$.icon;
    assertIconMaskImageUrl(icon, match.iconPath);

    const faviconImage = icon.$.faviconImage;
    const src = faviconImage.getAttribute('src');
    assertTrue(!!src);
    assertFaviconUrl(
        new URL(src), match.destinationUrl, /* scaleFactor= */ 1,
        /* isTopChromeSearchbox= */ false);

    assertTrue(isVisible(vectorIcon));
    assertFalse(isVisible(faviconImage));

    const loadPromise = eventToPromise('load', faviconImage);
    faviconImage.dispatchEvent(new Event('load'));
    await loadPromise;

    assertFalse(isVisible(vectorIcon));
    assertTrue(isVisible(faviconImage));
  });

  test('favicon image hidden on error', async () => {
    const match = createAutocompleteMatch();
    match.isSearchType = false;
    match.type = HISTORY_URL;
    match.destinationUrl = 'http://www.example.com/';
    match.iconPath = 'globe.svg';
    icon.match = match;

    await microtasksFinished();

    const vectorIcon = icon.$.icon;
    assertIconMaskImageUrl(icon, match.iconPath);

    const faviconImage = icon.$.faviconImage;
    const src = faviconImage.getAttribute('src');
    assertTrue(!!src);
    assertFaviconUrl(
        new URL(src), match.destinationUrl, /* scaleFactor= */ 1,
        /* isTopChromeSearchbox= */ false);

    assertTrue(isVisible(vectorIcon));
    assertFalse(isVisible(faviconImage));

    const errorPromise = eventToPromise('error', faviconImage);
    faviconImage.dispatchEvent(new Event('error'));
    await errorPromise;

    assertTrue(isVisible(vectorIcon));
    assertFalse(isVisible(faviconImage));
  });

  test('suppresses favicon image for starter pack match', async () => {
    const match = createAutocompleteMatch();
    match.isSearchType = false;
    match.type = 'starter-pack';
    match.destinationUrl = 'https://example.com/';
    match.iconPath = 'starter_pack.svg';
    icon.match = match;

    await microtasksFinished();
    assertTrue(isVisible(icon.$.icon));
    assertFalse(isVisible(icon.$.faviconImage));
    assertEquals('', icon.$.faviconImage.getAttribute('src'));
    assertTrue(icon.hasIconContainerBackground);
    assertTrue(icon.isFeaturedSearch);
  });

  test(
      'sets isFeaturedSearch for featured enterprise search match',
      async () => {
        const match = createAutocompleteMatch();
        match.isSearchType = false;
        match.type = 'featured-enterprise-search';
        match.iconPath = 'enterprise.svg';
        icon.match = match;

        await microtasksFinished();
        assertTrue(icon.hasIconContainerBackground);
        assertTrue(icon.isFeaturedSearch);
      });

  test('suppresses favicon image for pedal match', async () => {
    const match = createAutocompleteMatch();
    match.isSearchType = false;
    match.type = 'pedal';
    match.iconPath = 'pedal.svg';
    icon.match = match;

    await microtasksFinished();
    assertTrue(isVisible(icon.$.icon));
    assertFalse(isVisible(icon.$.faviconImage));
    assertEquals('', icon.$.faviconImage.getAttribute('src'));
  });

  test(
      'suppresses favicon image for navigation match in Lens searchbox',
      async () => {
        loadTimeData.overrideValues({isLensSearchbox: true});
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        icon = document.createElement('cr-searchbox-icon');
        document.body.appendChild(icon);

        const match = createAutocompleteMatch();
        match.isSearchType = false;
        match.type = HISTORY_URL;
        match.destinationUrl = 'https://example.com/';
        match.iconPath = 'globe.svg';
        icon.match = match;

        await microtasksFinished();
        assertTrue(isVisible(icon.$.icon));
        assertFalse(isVisible(icon.$.faviconImage));
        assertEquals('', icon.$.faviconImage.getAttribute('src'));
      });

  suite('inSearchbox', () => {
    setup(() => {
      loadTimeData.overrideValues({
        isLensSearchbox: false,
        searchboxDefaultIcon: 'search_loupe.svg',
        isTopChromeSearchbox: true,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      icon = document.createElement('cr-searchbox-icon');
      icon.style.setProperty('--cr-searchbox-icon-size-in-searchbox', '16px');
      icon.defaultIcon = 'search_loupe.svg';
      icon.inSearchbox = true;
      document.body.appendChild(icon);
    });

    test('renders favicon for navigation match', async () => {
      const match = createAutocompleteMatch();
      match.isSearchType = false;
      match.type = HISTORY_URL;
      match.destinationUrl = 'http://www.example.com/';
      match.iconPath = 'globe.svg';
      icon.match = match;

      await microtasksFinished();

      const vectorIcon = icon.$.icon;
      const faviconImage = icon.$.faviconImage;
      // Before favicon loads, vector icon is displayed as fallback.
      assertTrue(isVisible(vectorIcon));
      assertFalse(isVisible(faviconImage));

      // After favicon loads, favicon is displayed.
      const loadPromise = eventToPromise('load', faviconImage);
      faviconImage.dispatchEvent(new Event('load'));
      await loadPromise;
      await icon.updateComplete;

      assertFalse(isVisible(vectorIcon));
      assertTrue(isVisible(faviconImage));

      // If favicon fails to load, falls back to vector mask icon.
      const errorPromise = eventToPromise('error', faviconImage);
      faviconImage.dispatchEvent(new Event('error'));
      await errorPromise;
      await icon.updateComplete;

      assertTrue(isVisible(vectorIcon));
      assertFalse(isVisible(faviconImage));
      assertIconMaskImageUrl(icon, match.iconPath);
    });

    test('renders mask icon for search match', async () => {
      const match = createAutocompleteMatch();
      match.isSearchType = true;
      match.type = 'search-what-you-typed';
      match.iconPath = 'search_cr23.svg';
      icon.match = match;

      await microtasksFinished();

      const vectorIcon = icon.$.icon;
      const faviconImage = icon.$.faviconImage;
      assertTrue(isVisible(vectorIcon));
      assertFalse(isVisible(faviconImage));
      assertIconMaskImageUrl(icon, match.iconPath);
    });

    test('renders themed icon for document match', async () => {
      const match = createAutocompleteMatch();
      match.isSearchType = false;
      match.type = 'document';
      match.iconPath =
          '//resources/cr_components/searchbox/icons/drive_docs_custom.svg';
      icon.match = match;

      await microtasksFinished();

      const faviconImage = icon.$.faviconImage;
      assertEquals(faviconImage.getAttribute('src'), match.iconPath);

      const loadPromise = eventToPromise('load', faviconImage);
      faviconImage.dispatchEvent(new Event('load'));
      await loadPromise;
      await icon.updateComplete;

      assertTrue(isVisible(faviconImage));
    });

    test(
        'renders Google G when `defaultIcon` is `google_g_gradient`',
        async () => {
          icon.defaultIcon =
              '//resources/cr_components/searchbox/icons/google_g_gradient.svg';
          await microtasksFinished();

          const faviconImage = icon.$.faviconImage;
          assertEquals(
              faviconImage.getAttribute('src'),
              '//resources/cr_components/searchbox/icons/' +
                  'google_g_gradient.svg');

          const loadPromise = eventToPromise('load', faviconImage);
          faviconImage.dispatchEvent(new Event('load'));
          await loadPromise;
          await icon.updateComplete;

          assertTrue(isVisible(faviconImage));
        });

    test(
        'renders Google G for search match when `defaultIcon` is ' +
            '`google_g_gradient`',
        async () => {
          icon.defaultIcon =
              '//resources/cr_components/searchbox/icons/google_g_gradient.svg';
          const match = createAutocompleteMatch();
          match.isSearchType = true;
          match.type = 'search-what-you-typed';
          match.iconPath = 'search_cr23.svg';
          icon.match = match;

          await microtasksFinished();

          const faviconImage = icon.$.faviconImage;
          assertEquals(
              faviconImage.getAttribute('src'),
              '//resources/cr_components/searchbox/icons/' +
                  'google_g_gradient.svg');

          const loadPromise = eventToPromise('load', faviconImage);
          faviconImage.dispatchEvent(new Event('load'));
          await loadPromise;
          await icon.updateComplete;

          assertTrue(isVisible(faviconImage));
        });

    test(
        'renders monochrome Google G mask when defaultIcon is google_g_cr23',
        async () => {
          const googleGCr23 =
              '//resources/cr_components/searchbox/icons/google_g_cr23.svg';
          icon.defaultIcon = googleGCr23;
          await microtasksFinished();

          assertFalse(isVisible(icon.$.faviconImage));
          assertTrue(isVisible(icon.$.icon));
          assertEquals(icon.maskImage, `url(${googleGCr23})`);
        });

    test(
        'renders monochrome Google G mask for search match when ' +
            'defaultIcon is google_g_cr23',
        async () => {
          const googleGCr23 =
              '//resources/cr_components/searchbox/icons/google_g_cr23.svg';
          icon.defaultIcon = googleGCr23;
          const match = createAutocompleteMatch();
          match.isSearchType = true;
          match.type = 'search-what-you-typed';
          match.iconPath = 'search_cr23.svg';
          icon.match = match;

          await microtasksFinished();

          assertFalse(isVisible(icon.$.faviconImage));
          assertTrue(isVisible(icon.$.icon));
          assertEquals(icon.maskImage, `url(${googleGCr23})`);
        });

    for (const isTopChromeSearchbox of [true, false]) {
      const suffix = ` w/ isTopChromeSearchbox=${isTopChromeSearchbox}`;

      function createSearchboxIcon(defaultIcon: string) {
        loadTimeData.overrideValues({isTopChromeSearchbox});
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        icon = document.createElement('cr-searchbox-icon');
        icon.defaultIcon = defaultIcon;
        icon.inSearchbox = true;
        document.body.appendChild(icon);
      }

      // While the DSE favicon loads or after it fails to load, the search
      // loupe is drawn as a mask instead; the favicon is never a mask.
      function assertSearchLoupeShown() {
        assertFalse(isVisible(icon.$.faviconImage));
        assertTrue(isVisible(icon.$.icon));
        const mask = window.getComputedStyle(icon.$.icon).webkitMaskImage;
        assertTrue(mask.includes('search_cr23.svg'));
        assertFalse(mask.includes('favicon2'));
      }

      async function loadFaviconAndAssertShown() {
        const faviconImage = icon.$.faviconImage;
        const loadPromise = eventToPromise('load', faviconImage);
        faviconImage.dispatchEvent(new Event('load'));
        await loadPromise;
        await icon.updateComplete;
        assertTrue(isVisible(faviconImage));
        assertFalse(isVisible(icon.$.icon));
      }

      test(
          'renders non-Google DSE favicon when `defaultIcon` is a favicon URL' +
              suffix,
          async () => {
            createSearchboxIcon(DSE_FAVICON_URL);
            await microtasksFinished();

            assertEquals(
                DSE_FAVICON_URL, icon.$.faviconImage.getAttribute('src'));
            assertSearchLoupeShown();
            await loadFaviconAndAssertShown();
          });

      test(
          'renders non-Google DSE favicon for search match when ' +
              '`defaultIcon` is a favicon URL' + suffix,
          async () => {
            createSearchboxIcon(DSE_FAVICON_URL);
            const match = createAutocompleteMatch();
            match.isSearchType = true;
            match.type = 'search-what-you-typed';
            match.iconPath = 'search_cr23.svg';
            icon.match = match;
            await microtasksFinished();

            assertEquals(
                DSE_FAVICON_URL, icon.$.faviconImage.getAttribute('src'));
            assertSearchLoupeShown();
            await loadFaviconAndAssertShown();
          });

      test(
          'reacts to `defaultIcon` property updates dynamically' + suffix,
          async () => {
            createSearchboxIcon(
                '//resources/cr_components/searchbox/icons/search_cr23.svg');
            await microtasksFinished();

            // Initially SVG mask icon, so mask image is used.
            assertFalse(isVisible(icon.$.faviconImage));
            assertTrue(isVisible(icon.$.icon));

            // Dynamically update defaultIcon to DSE favicon URL.
            icon.defaultIcon = DSE_FAVICON_URL;
            await microtasksFinished();

            assertEquals(
                DSE_FAVICON_URL, icon.$.faviconImage.getAttribute('src'));
            assertSearchLoupeShown();
            await loadFaviconAndAssertShown();
          });

      test(
          'falls back to search mask icon when `defaultIcon` favicon fails ' +
              'to load' + suffix,
          async () => {
            createSearchboxIcon(DSE_FAVICON_URL);
            await microtasksFinished();

            // Fail to load favicon.
            const faviconImage = icon.$.faviconImage;
            const errorPromise = eventToPromise('error', faviconImage);
            faviconImage.dispatchEvent(new Event('error'));
            await errorPromise;
            await icon.updateComplete;

            assertSearchLoupeShown();
          });

      // Only top chrome shows the current page's favicon for an unedited
      // page URL; other searchboxes keep showing the DSE favicon.
      if (!isTopChromeSearchbox) {
        test(
            'renders DSE favicon instead of page favicon for pageUrl' + suffix,
            async () => {
              createSearchboxIcon(DSE_FAVICON_URL);
              icon.pageUrl = 'https://example.com';
              await microtasksFinished();

              assertEquals(
                  DSE_FAVICON_URL, icon.$.faviconImage.getAttribute('src'));
              assertFalse(window.getComputedStyle(icon.$.icon)
                              .webkitMaskImage.includes('page_cr23.svg'));
              await loadFaviconAndAssertShown();
            });
      }
    }

    test('renders page favicon when pageUrl is set without match', async () => {
      icon.defaultIcon =
          '//resources/cr_components/searchbox/icons/google_g_gradient.svg';
      icon.pageUrl = 'https://example.com';

      await microtasksFinished();

      const faviconImage = icon.$.faviconImage;
      assertTrue(faviconImage.getAttribute('src')!.includes(
          'pageUrl=https%3A%2F%2Fexample.com'));

      const loadPromise = eventToPromise('load', faviconImage);
      faviconImage.dispatchEvent(new Event('load'));
      await loadPromise;
      await icon.updateComplete;

      assertTrue(isVisible(faviconImage));

      // When favicon fails to load, falls back to generic globe
      // (page_cr23.svg).
      const errorPromise = eventToPromise('error', faviconImage);
      faviconImage.dispatchEvent(new Event('error'));
      await errorPromise;
      await icon.updateComplete;

      assertFalse(isVisible(faviconImage));
      assertTrue(window.getComputedStyle(icon.$.icon)
                     .webkitMaskImage.includes('page_cr23.svg'));
    });

    test(
        'renders keyword search loupe when inKeywordMode is set in searchbox',
        async () => {
          icon.defaultIcon =
              '//resources/cr_components/searchbox/icons/search_cr23.svg';
          icon.inSearchbox = true;
          icon.inKeywordMode = true;
          icon.pageUrl = 'https://example.com';
          icon.match = createAutocompleteMatch({
            isSearchType: false,
            destinationUrl: 'https://example.com',
          });

          await microtasksFinished();
          await icon.updateComplete;

          assertFalse(isVisible(icon.$.faviconImage));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('search_cr23.svg'));
        });

    test(
        'renders custom keyword vector icon when defaultIcon is set in ' +
            'keyword mode',
        async () => {
          icon.inSearchbox = true;
          icon.inKeywordMode = true;
          icon.defaultIcon =
              '//resources/cr_components/searchbox/icons/spark.svg';

          await microtasksFinished();
          await icon.updateComplete;

          assertFalse(isVisible(icon.$.faviconImage));
          assertFalse(isVisible(icon.$.iconImg));
          assertTrue(isVisible(icon.$.icon));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('spark.svg'));
        });

    test(
        'renders fallback search loupe when defaultIcon is empty in keyword ' +
            'mode',
        async () => {
          icon.inSearchbox = true;
          icon.inKeywordMode = true;
          icon.defaultIcon = '';

          await microtasksFinished();
          await icon.updateComplete;

          assertFalse(isVisible(icon.$.faviconImage));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('search_cr23.svg'));
        });

    test(
        'renders data URL keyword icon as untinted image in keyword mode',
        async () => {
          const pngDataUrl = 'data:image/png;base64,iVBORw0KGgoAAAANSUhEUg' +
              'AAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4z8DwHwAFAAH/iZk9HQAAA' +
              'ABJRU5ErkJggg==';
          const faviconImage = icon.$.faviconImage;
          const loadPromise = eventToPromise('load', faviconImage);
          icon.inSearchbox = true;
          icon.inKeywordMode = true;
          icon.defaultIcon = pngDataUrl;

          await loadPromise;
          await microtasksFinished();

          assertEquals(pngDataUrl, faviconImage.getAttribute('src'));
          assertEquals('', faviconImage.getAttribute('srcset'));
          assertTrue(isVisible(faviconImage));
          assertFalse(isVisible(icon.$.icon));
          assertFalse(isVisible(icon.$.iconImg));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('search_cr23.svg'));

          // Falls back to the search loupe if the data URL fails to decode.
          const errorPromise = eventToPromise('error', faviconImage);
          icon.defaultIcon = 'data:image/png;base64,invalid';
          await errorPromise;
          await microtasksFinished();

          assertFalse(isVisible(faviconImage));
          assertTrue(isVisible(icon.$.icon));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('search_cr23.svg'));

          // Switching back to a vector keyword icon clears the image and masks
          // the vector icon again.
          icon.defaultIcon =
              '//resources/cr_components/searchbox/icons/spark.svg';
          await microtasksFinished();

          assertEquals('', faviconImage.getAttribute('src'));
          assertFalse(isVisible(faviconImage));
          assertTrue(isVisible(icon.$.icon));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('spark.svg'));
        });

    test(
        'falls back to default icon when match iconPath is empty', async () => {
          loadTimeData.overrideValues({
            isTopChromeSearchbox: true,
          });
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          icon = document.createElement('cr-searchbox-icon');
          icon.defaultIcon =
              '//resources/cr_components/searchbox/icons/search_cr23.svg';
          const match = createAutocompleteMatch();
          match.isSearchType = true;
          match.type = 'search-suggest-infinite';
          match.iconPath = '';
          icon.match = match;
          icon.inSearchbox = true;
          document.body.appendChild(icon);

          await microtasksFinished();

          assertFalse(isVisible(icon.$.faviconImage));
          assertTrue(isVisible(icon.$.icon));
          assertTrue(window.getComputedStyle(icon.$.icon)
                         .webkitMaskImage.includes('search_cr23.svg'));
        });
  });
});
