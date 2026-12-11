// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://settings/settings.js';
import 'chrome://settings/lazy_load.js';

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import type {SettingsCookiesPageElement, SettingsDoNotTrackToggleElement} from 'chrome://settings/lazy_load.js';
import type {Route, SettingsMainElement} from 'chrome://settings/settings.js';
import {loadTimeData, PrefService, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SettingId} from 'chrome://settings/settings.js';
// <if expr="not is_chromeos">
import {SecurityPageBrowserProxyImpl} from 'chrome://settings/settings.js';
// </if>
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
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

  test('DeepLinkFocusesSettingOnNavigation', async function() {
    navigateWithSettingId(routes.COOKIES, SettingId.kDoNotTrack);
    await waitForDeepLink();

    const doNotTrack = getDoNotTrackToggle();
    assertEquals(doNotTrack.$.toggle.$.control, getDeepActiveElement());
  });

  test('DeepLinkFocusesSettingOnLoad', async function() {
    settingsMain.remove();
    navigateWithSettingId(routes.COOKIES, SettingId.kDoNotTrack);
    createSettingsMain();
    await waitForDeepLink();

    const doNotTrack = getDoNotTrackToggle();
    assertEquals(doNotTrack.$.toggle.$.control, getDeepActiveElement());
  });

  test('DeepLinkKeepsBackButtonFocusedForMissingSetting', async function() {
    navigateWithSettingId(routes.COOKIES, SettingId.kThemes);
    await waitForDeepLink();

    const subpage =
        getCookiesPage().shadowRoot.querySelector('settings-subpage');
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
