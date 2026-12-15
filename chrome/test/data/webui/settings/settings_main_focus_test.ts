// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://settings/settings.js';
import 'chrome://settings/lazy_load.js';

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import type {SettingsCookiesPageElement, SettingsDoNotTrackToggleElement} from 'chrome://settings/lazy_load.js';
import type {CrLinkRowElement, Route, SettingsMainElement} from 'chrome://settings/settings.js';
import {loadTimeData, PrefService, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SettingId} from 'chrome://settings/settings.js';
// <if expr="not is_chromeos">
import {SecurityPageBrowserProxyImpl} from 'chrome://settings/settings.js';
// </if>
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

// <if expr="not is_chromeos">
import {TestSecurityPageBrowserProxy} from './test_security_page_browser_proxy.js';
// </if>
// clang-format on

suite('SettingsMainFocus', function() {
  let settingsMain: SettingsMainElement;
  // <if expr="not is_chromeos">
  let securityBrowserProxy: TestSecurityPageBrowserProxy;
  // </if>

  function createSettingsMain() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    settingsMain = document.createElement('settings-main');
    settingsMain.toolbarSpinnerActive = false;
    document.body.appendChild(settingsMain);
  }

  async function waitForDeepLink() {
    await settingsMain.whenViewSwitchingDone();
    await microtasksFinished();
    await new Promise(resolve => requestAnimationFrame(resolve));
    // Allow <settings-main>'s back-button fallback (and the subpage's async
    // focusBackButton()) to settle.
    await microtasksFinished();
  }

  function navigateWithSettingId(route: Route, settingId: SettingId) {
    Router.getInstance().navigateTo(
        route, new URLSearchParams({settingId: `${settingId}`}));
  }

  function getCookiesPage(): SettingsCookiesPageElement {
    const privacyIndex =
        settingsMain.shadowRoot.querySelector('settings-privacy-page-index');
    assertTrue(!!privacyIndex);
    const cookiesPage =
        privacyIndex.shadowRoot.querySelector('settings-cookies-page');
    assertTrue(!!cookiesPage);
    return cookiesPage;
  }

  function getDoNotTrackToggle(): SettingsDoNotTrackToggleElement {
    const doNotTrack = getCookiesPage().shadowRoot.querySelector(
        'settings-do-not-track-toggle');
    assertTrue(!!doNotTrack);
    return doNotTrack;
  }

  setup(async function() {
    assertTrue(document.hasFocus());
    await PrefService.getInstance().whenInitialized();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      enableSettingsSearch2026: true,
      // <if expr="not is_chromeos">
      showSecureDnsSetting: true,
      // </if>
    });
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    // <if expr="not is_chromeos">
    securityBrowserProxy = new TestSecurityPageBrowserProxy();
    SecurityPageBrowserProxyImpl.setInstance(securityBrowserProxy);
    // </if>

    Router.getInstance().navigateTo(routes.PRIVACY);
    createSettingsMain();
    await settingsMain.whenViewSwitchingDone();
  });

  test('DeepLinkFocusesSettingOnLoad', async function() {
    settingsMain.remove();
    navigateWithSettingId(routes.COOKIES, SettingId.kDoNotTrack);
    createSettingsMain();
    await waitForDeepLink();

    const doNotTrack = getDoNotTrackToggle();
    assertEquals(doNotTrack.$.toggle.$.control, getDeepActiveElement());
  });

  test('DeepLinkFocusesSettingOnNavigation', async function() {
    // Visit Cookies once first so we can observe whether the back button ever
    // receives focus when navigating back into it via a deep link.
    Router.getInstance().navigateTo(routes.COOKIES);
    await settingsMain.whenViewSwitchingDone();
    await microtasksFinished();
    const subpage =
        getCookiesPage().shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    assertEquals(subpage.$.closeButton, getDeepActiveElement());

    let backButtonFocused = false;
    subpage.$.closeButton.addEventListener('focus', () => {
      backButtonFocused = true;
    });

    Router.getInstance().navigateTo(routes.PRIVACY);
    await settingsMain.whenViewSwitchingDone();

    navigateWithSettingId(routes.COOKIES, SettingId.kDoNotTrack);
    await waitForDeepLink();

    const doNotTrack = getDoNotTrackToggle();
    assertEquals(doNotTrack.$.toggle.$.control, getDeepActiveElement());
    assertFalse(backButtonFocused);
  });

  test('DeepLinkKeepsBackButtonFocusedForMissingSetting', async function() {
    navigateWithSettingId(routes.COOKIES, SettingId.kThemes);
    await waitForDeepLink();

    const subpage =
        getCookiesPage().shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    assertEquals(subpage.$.closeButton, getDeepActiveElement());
  });

  test(
      'DeepLinkKeepsBackButtonFocusedOnLoadForMissingSetting',
      async function() {
        settingsMain.remove();
        navigateWithSettingId(routes.COOKIES, SettingId.kThemes);
        createSettingsMain();
        await waitForDeepLink();

        const subpage =
            getCookiesPage().shadowRoot.querySelector('settings-subpage');
        assertTrue(!!subpage);
        assertEquals(subpage.$.closeButton, getDeepActiveElement());
      });

  test(
      'DeepLinkUpNavigationPreservesFocusConfigForMissingSetting',
      async function() {
        // Navigate down to a child of Cookies (depth 3), then up to Cookies
        // (depth 2) with a missing setting ID. <settings-main> must not
        // clobber SettingsViewMixinLit's getFocusConfig() focus with the back
        // button.
        Router.getInstance().navigateTo(routes.COOKIES);
        await settingsMain.whenViewSwitchingDone();
        Router.getInstance().navigateTo(routes.SITE_SETTINGS_ALL);
        await settingsMain.whenViewSwitchingDone();

        navigateWithSettingId(routes.COOKIES, SettingId.kThemes);
        await waitForDeepLink();

        const cookiesPage = getCookiesPage();
        const trigger = cookiesPage.shadowRoot.querySelector<CrLinkRowElement>(
            '#siteDataTrigger');
        assertTrue(!!trigger);
        assertEquals(trigger.$.icon, getDeepActiveElement());
      });

  test(
      'DeepLinkCrossSectionShallowerSubpageRestoresBackButtonForMissingSetting',
      async function() {
        // Navigate from a depth-3 subpage in Privacy to a depth-2 subpage in
        // another section with a missing setting ID. The depth decrease is
        // cross-section (not navigating up to a parent view), so
        // <settings-main> should still restore the back button.
        assertTrue(routes.SITE_SETTINGS_ALL.depth > routes.TRAVEL.depth);
        assertTrue(routes.SITE_SETTINGS_ALL.section !== routes.TRAVEL.section);
        Router.getInstance().navigateTo(routes.SITE_SETTINGS_ALL);
        await settingsMain.whenViewSwitchingDone();

        navigateWithSettingId(routes.TRAVEL, SettingId.kThemes);
        await waitForDeepLink();

        const autofillIndex = settingsMain.shadowRoot.querySelector(
            'settings-autofill-page-index');
        assertTrue(!!autofillIndex);
        const travelPage =
            autofillIndex.shadowRoot.querySelector('settings-travel-page');
        assertTrue(!!travelPage);
        const subpage = travelPage.shadowRoot.querySelector('settings-subpage');
        assertTrue(!!subpage);
        assertEquals(subpage.$.closeButton, getDeepActiveElement());
      });

  // <if expr="not is_chromeos">
  test('DeepLinkFocusesSettingOnSameRoute', async function() {
    navigateWithSettingId(routes.SECURITY, SettingId.kSecureDns);
    await securityBrowserProxy.whenCalled('getSecureDnsSetting');
    await waitForDeepLink();

    const privacyIndex =
        settingsMain.shadowRoot.querySelector('settings-privacy-page-index');
    assertTrue(!!privacyIndex);
    const securityPage =
        privacyIndex.shadowRoot.querySelector('settings-security-page');
    assertTrue(!!securityPage);
    const secureDns =
        securityPage.shadowRoot.querySelector('settings-secure-dns');
    assertTrue(!!secureDns);
    assertEquals(secureDns.$.secureDnsToggle.$.control, getDeepActiveElement());

    // Navigating to another setting on the same route via updateRouteParams()
    // (as settings-search-dropdown does) still updates focus, even after a
    // popstate navigation.
    Router.getInstance().setCurrentRoute(
        routes.SECURITY, new URLSearchParams(), /*isPopstate=*/ true);
    Router.getInstance().updateRouteParams(
        new URLSearchParams({settingId: `${SettingId.kSecureDnsProvider}`}));
    await waitForDeepLink();
    assertEquals(secureDns.$.resolverSelect, getDeepActiveElement());
  });
  // </if>
});
