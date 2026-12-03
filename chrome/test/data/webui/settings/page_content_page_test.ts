// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import type {PageContentPageElement} from 'chrome://settings/lazy_load.js';
import {PageColors} from 'chrome://settings/lazy_load.js';
import type {SettingsDropdownMenuElement, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {AppearanceBrowserProxyImpl, loadTimeData, PrefsBrowserProxy, PrefService, resetPageVisibilityForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestAppearanceBrowserProxy} from './test_appearance_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: 'webkit.webprefs.default_font_size',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: 16,
    },
    {
      key: 'webkit.webprefs.default_fixed_font_size',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: 13,
    },
    {
      key: 'settings.a11y.requested_page_colors',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: PageColors.kNoPreference,
    },
    {
      key: 'settings.a11y.apply_page_colors_only_on_increased_contrast',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
  ];
}

suite('PageContentPage', () => {
  let page: PageContentPageElement;
  let appearanceBrowserProxy: TestAppearanceBrowserProxy;
  let prefService: PrefService;

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('page-content-page');
    appearanceBrowserProxy.reset();
    document.body.appendChild(page);
    await microtasksFinished();
  }

  setup(async () => {
    loadTimeData.overrideValues({
      pageColorsSettingsEnabled: true,
    });

    appearanceBrowserProxy = new TestAppearanceBrowserProxy();
    AppearanceBrowserProxyImpl.setInstance(appearanceBrowserProxy);

    const prefsProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    await createPage();
  });

  teardown(() => {
    resetPageVisibilityForTesting();
  });

  test('renders page content section', () => {
    const section = page.shadowRoot.querySelector('settings-section');
    assertTrue(!!section);
    assertEquals(
        loadTimeData.getString('a11yPageContentTitle'), section.pageTitle);
    assertTrue(!!page.$.zoomLevel);
    assertTrue(!!page.$.defaultFontSize);
    assertTrue(!!page.$.customizeFonts);
  });

  test('default zoom handling', async () => {
    function getDefaultZoomText(): string {
      const zoomLevel = page.$.zoomLevel;
      return zoomLevel.options[zoomLevel.selectedIndex]!.textContent.trim();
    }

    await appearanceBrowserProxy.whenCalled('getDefaultZoom');
    assertEquals('100%', getDefaultZoomText());

    appearanceBrowserProxy.setDefaultZoom(2 / 3);
    await createPage();
    await appearanceBrowserProxy.whenCalled('getDefaultZoom');
    assertEquals('67%', getDefaultZoomText());

    appearanceBrowserProxy.setDefaultZoom(11 / 10);
    await createPage();
    await appearanceBrowserProxy.whenCalled('getDefaultZoom');
    assertEquals('110%', getDefaultZoomText());

    appearanceBrowserProxy.setDefaultZoom(1.7499999999999);
    await createPage();
    await appearanceBrowserProxy.whenCalled('getDefaultZoom');
    assertEquals('175%', getDefaultZoomText());
  });

  test('zoom level change calls setDefaultZoom', () => {
    const originalSetDefaultZoom = chrome.settingsPrivate.setDefaultZoom;
    let calledZoom: number|undefined;
    chrome.settingsPrivate.setDefaultZoom = (zoom: number) => {
      calledZoom = zoom;
    };

    try {
      const zoomLevel = page.$.zoomLevel;
      const targetValue =
          zoomLevel.options[zoomLevel.options.length - 1]!.value;
      zoomLevel.value = targetValue;
      zoomLevel.dispatchEvent(new CustomEvent('change'));
      assertEquals(parseFloat(targetValue), calledZoom);
    } finally {
      chrome.settingsPrivate.setDefaultZoom = originalSetDefaultZoom;
    }
  });

  test('page zoom row shows based on pageVisibility', async () => {
    assertTrue(isVisible(page.$.zoomLevel));

    resetPageVisibilityForTesting({
      appearance: {
        bookmarksBar: false,
        homeButton: false,
        hoverCard: false,
        pageZoom: false,
        setTheme: false,
        sidePanel: false,
      },
    });
    await createPage();
    assertFalse(isVisible(page.$.zoomLevel));

    resetPageVisibilityForTesting({appearance: false});
    await createPage();
    assertFalse(isVisible(page.$.zoomLevel));
  });

  test('mounting does not mutate font size prefs', async () => {
    prefService.setPrefValue('webkit.webprefs.default_fixed_font_size', 18);
    await createPage();

    assertEquals(
        16,
        prefService.getPref<number>('webkit.webprefs.default_font_size').value);
    assertEquals(
        18,
        prefService.getPref<number>('webkit.webprefs.default_fixed_font_size')
            .value);
  });

  test('font size dropdown updates default and fixed font sizes', async () => {
    assertEquals(
        16,
        prefService.getPref<number>('webkit.webprefs.default_font_size').value);

    const select = page.$.defaultFontSize.$.dropdownMenu;
    select.value = '20';
    select.dispatchEvent(new CustomEvent('change'));
    await microtasksFinished();

    assertEquals(
        20,
        prefService.getPref<number>('webkit.webprefs.default_font_size').value);
    assertEquals(
        17,
        prefService.getPref<number>('webkit.webprefs.default_fixed_font_size')
            .value);
  });

  test('customize fonts navigates to fonts route', () => {
    page.$.customizeFonts.click();
    assertEquals(routes.FONTS, Router.getInstance().getCurrentRoute());
  });

  test('focusCustomizeFonts focuses customize fonts row', () => {
    page.focusCustomizeFonts();
    assertEquals(page.$.customizeFonts.$.icon, getDeepActiveElement());
  });

  test('page colors dropdown has all enum options', () => {
    const dropdown = page.shadowRoot.querySelector<SettingsDropdownMenuElement>(
        '#pageColorsDropdown');
    assertTrue(!!dropdown);
    assertEquals(PageColors.MAX_VALUE + 1, dropdown.menuOptions.length);
  });

  test('page colors dropdown writes pref', async () => {
    const dropdown = page.shadowRoot.querySelector<SettingsDropdownMenuElement>(
        '#pageColorsDropdown');
    assertTrue(!!dropdown);
    assertEquals(
        PageColors.kNoPreference,
        prefService.getPref('settings.a11y.requested_page_colors').value);

    const select = dropdown.$.dropdownMenu;
    select.value = String(PageColors.kNightSky);
    select.dispatchEvent(new CustomEvent('change'));
    await microtasksFinished();

    assertEquals(
        PageColors.kNightSky,
        prefService.getPref('settings.a11y.requested_page_colors').value);
  });

  test('increased contrast toggle follows the selected theme', async () => {
    const toggle = page.shadowRoot.querySelector<SettingsToggleButtonElement>(
        '#applyPageColorsOnlyOnIncreasedContrast');
    assertTrue(!!toggle);

    // With no theme selected the toggle cannot change anything, because
    // PageColorsController only consults the pref for the theme values.
    assertTrue(toggle.disabled);

    await prefService.setPrefValue(
        'settings.a11y.requested_page_colors', PageColors.kDusk);
    await microtasksFinished();
    assertFalse(toggle.disabled);

    toggle.click();
    await microtasksFinished();
    assertTrue(
        prefService
            .getPref<boolean>(
                'settings.a11y.apply_page_colors_only_on_increased_contrast')
            .value);

    // "Off" still lets the web theme follow the operating system, so the
    // toggle has nothing to act on there either.
    await prefService.setPrefValue(
        'settings.a11y.requested_page_colors', PageColors.kOff);
    await microtasksFinished();
    assertTrue(toggle.disabled);
  });

  test('page colors rows are gated by pageColorsSettingsEnabled', async () => {
    assertTrue(isVisible(page.shadowRoot.querySelector('#pageColorsDropdown')));
    assertTrue(isVisible(page.shadowRoot.querySelector(
        '#applyPageColorsOnlyOnIncreasedContrast')));

    loadTimeData.overrideValues({pageColorsSettingsEnabled: false});
    await createPage();

    assertFalse(!!page.shadowRoot.querySelector('#pageColorsDropdown'));
    assertFalse(!!page.shadowRoot.querySelector(
        '#applyPageColorsOnlyOnIncreasedContrast'));
  });
});
