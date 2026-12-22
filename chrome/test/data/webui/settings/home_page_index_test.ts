// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://settings/settings.js';
import 'chrome://settings/lazy_load.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
// <if expr="not is_chromeos">
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
// </if>
import type {SettingsHomePageIndexElement} from 'chrome://settings/settings.js';
// <if expr="not is_chromeos">
import {DefaultBrowserBrowserProxyImpl} from 'chrome://settings/settings.js';
// </if>
import {loadTimeData, PrefService, ProfileInfoBrowserProxyImpl, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
// <if expr="not is_chromeos">
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';
// </if>
// <if expr="is_chromeos">
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

// </if>

// <if expr="not is_chromeos">
import {TestDefaultBrowserBrowserProxy} from './test_default_browser_browser_proxy.js';
// </if>
import {TestProfileInfoBrowserProxy} from './test_profile_info_browser_proxy.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';
// clang-format on

suite('HomePageIndex', function() {
  // <if expr="is_chromeos">
  const initialIsAccountManagerEnabled =
      loadTimeData.getBoolean('isAccountManagerEnabled');
  // </if>
  // <if expr="not is_chromeos">
  const initialReplaceManageProfileWithDialog =
      loadTimeData.getBoolean('replaceManageProfileWithDialog');
  // </if>
  let index: SettingsHomePageIndexElement;
  let browserProxy: TestSyncBrowserProxy;
  let profileInfoBrowserProxy: TestProfileInfoBrowserProxy;
  // <if expr="not is_chromeos">
  let defaultBrowserProxy: TestDefaultBrowserBrowserProxy;
  // </if>

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      // <if expr="is_chromeos">
      isAccountManagerEnabled: false,
      // </if>
      // <if expr="not is_chromeos">
      replaceManageProfileWithDialog: false,
      showWhatsNewChip: true,
      // </if>
    });
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    // <if expr="not is_chromeos">
    defaultBrowserProxy = new TestDefaultBrowserBrowserProxy();
    DefaultBrowserBrowserProxyImpl.setInstance(defaultBrowserProxy);
    // </if>

    profileInfoBrowserProxy = new TestProfileInfoBrowserProxy();
    ProfileInfoBrowserProxyImpl.setInstance(profileInfoBrowserProxy);

    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);
    browserProxy.testSyncStatus = {
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    };

    await PrefService.getInstance().whenInitialized();
    Router.getInstance().navigateTo(routes.BASIC);
    index = document.createElement('settings-home-page-index');
    document.body.appendChild(index);
    await profileInfoBrowserProxy.whenCalled('getProfileInfo');
    // <if expr="not is_chromeos">
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    // </if>
    return microtasksFinished();
  });

  teardown(function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      // <if expr="is_chromeos">
      isAccountManagerEnabled: initialIsAccountManagerEnabled,
      // </if>
      // <if expr="not is_chromeos">
      replaceManageProfileWithDialog: initialReplaceManageProfileWithDialog,
      showWhatsNewChip: false,
      // </if>
    });
    resetPageVisibilityForTesting();
    resetRouterForTesting();
  });

  function assertActiveView(id: string) {
    assertTrue(!!index.$.viewManager.querySelector(`#${id}.active[slot=view]`));
    assertFalse(
        !!index.$.viewManager.querySelector(`.active[slot=view]:not(#${id})`));
  }

  test('Routing', async function() {
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    assertActiveView('parent');

    // <if expr="not is_chromeos">
    Router.getInstance().navigateTo(routes.IMPORT_DATA);
    await microtasksFinished();
    assertActiveView('parent');

    Router.getInstance().navigateTo(routes.MANAGE_PROFILE);
    await microtasksFinished();
    assertActiveView('manageProfile');
    // </if>

    Router.getInstance().navigateTo(routes.SYNC);
    await microtasksFinished();
    assertActiveView('sync');

    Router.getInstance().navigateTo(routes.SYNC_ADVANCED);
    await microtasksFinished();
    assertActiveView('syncControls');

    Router.getInstance().navigateTo(routes.BASIC);
    await microtasksFinished();
    assertActiveView('parent');

    browserProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    webUIListenerCallback('sync-status-changed', browserProxy.testSyncStatus);
    await microtasksFinished();

    Router.getInstance().navigateTo(routes.ACCOUNT);
    await microtasksFinished();
    assertActiveView('account');

    Router.getInstance().navigateTo(routes.GOOGLE_SERVICES);
    await microtasksFinished();
    assertActiveView('googleServices');

    Router.getInstance().navigateTo(routes.BASIC);
    await microtasksFinished();
    assertActiveView('parent');
  });

  // Test that the child views are properly annotated.
  test('DataParentViewId', function() {
    const childViewIds = [
      'sync',
      'syncControls',
      'account',
      'googleServices',
      // <if expr="not is_chromeos">
      'manageProfile',
      // </if>
    ];
    for (const id of childViewIds) {
      assertTrue(!!index.$.viewManager.querySelector(
          `#${id}[slot=view][data-parent-view-id=parent]`));
    }
  });

  // Minimal (non-exhaustive) tests to ensure SearchableViewContainerMixinLit is
  // inherited correctly.
  test('Search', async function() {
    let result = await index.searchContents('Sync');
    assertFalse(result.canceled);
    assertTrue(result.matchCount >= 2);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));

    result = await index.searchContents('non-existing-text');
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent[hidden-by-search]'));

    result = await index.searchContents('');
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertTrue(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));
  });

  test('SearchExcludesProfileHeaderAndQuickActionChips', async function() {
    const homePage = index.$.viewManager.querySelector('settings-home-page');
    assertTrue(!!homePage);
    const chips = homePage.shadowRoot.querySelectorAll('quick-action-chip');
    // <if expr="not is_chromeos">
    assertEquals(3, chips.length);
    // </if>
    // <if expr="is_chromeos">
    assertEquals(2, chips.length);
    // </if>

    for (const chip of chips) {
      assertTrue(chip.label.trim().length > 0);
      const result = await index.searchContents(chip.label);
      assertFalse(result.canceled);
      assertEquals(0, result.matchCount);
      assertFalse(result.wasClearSearch);
      assertTrue(
          !!index.$.viewManager.querySelector('#parent[hidden-by-search]'));
    }

    const result = await index.searchContents(
        profileInfoBrowserProxy.fakeProfileInfo.name);
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent[hidden-by-search]'));
  });

  // <if expr="not is_chromeos">
  test('SearchDefaultBrowserFromNonHomeRoute', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    defaultBrowserProxy.reset();
    const stateResolver = new PromiseResolver<void>();
    const requestDefaultBrowserState =
        defaultBrowserProxy.requestDefaultBrowserState.bind(
            defaultBrowserProxy);
    defaultBrowserProxy.requestDefaultBrowserState = () => {
      const result = requestDefaultBrowserState();
      return stateResolver.promise.then(() => result);
    };

    Router.getInstance().navigateTo(routes.PRIVACY);
    index = document.createElement('settings-home-page-index');
    document.body.appendChild(index);
    await microtasksFinished();
    assertEquals(
        0, defaultBrowserProxy.getCallCount('requestDefaultBrowserState'));

    let searchResolved = false;
    const searchPromise = index.searchContents('Make default').then(result => {
      searchResolved = true;
      return result;
    });
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    await new Promise(resolve => requestIdleCallback(resolve));
    assertFalse(searchResolved);

    stateResolver.resolve();
    const result = await searchPromise;
    assertEquals(
        1, defaultBrowserProxy.getCallCount('requestDefaultBrowserState'));
    assertFalse(result.canceled);
    assertTrue(result.matchCount >= 1);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));

    Router.getInstance().navigateTo(routes.BASIC);
    await microtasksFinished();
    assertEquals(
        1, defaultBrowserProxy.getCallCount('requestDefaultBrowserState'));
  });

  test('ManageProfileDirectRouteAndSearch', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    defaultBrowserProxy.reset();
    Router.getInstance().navigateTo(routes.MANAGE_PROFILE);
    index = document.createElement('settings-home-page-index');
    document.body.appendChild(index);
    await microtasksFinished();
    assertActiveView('manageProfile');

    Router.getInstance().navigateTo(routes.BASIC);
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    await microtasksFinished();
    assertActiveView('parent');

    const result =
        await index.searchContents(loadTimeData.getString('nameYourProfile'));
    assertFalse(result.canceled);
    assertTrue(result.matchCount >= 1);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));

    const homePage = index.$.viewManager.querySelector('settings-home-page');
    assertTrue(!!homePage);
    const profileHeader = homePage.shadowRoot.querySelector('profile-header');
    assertTrue(!!profileHeader);
    const searchBubble =
        profileHeader.$.editButtonContainer.querySelector<HTMLElement>(
            '.search-bubble');
    assertTrue(!!searchBubble);
    assertTrue(isVisible(searchBubble));
    const bubbleRect = searchBubble.getBoundingClientRect();
    const editButtonRect = profileHeader.$.editButton.getBoundingClientRect();
    assertTrue(Math.abs(bubbleRect.top - editButtonRect.bottom) <= 1);
    assertTrue(bubbleRect.left < editButtonRect.right);
    assertTrue(bubbleRect.right > editButtonRect.left);

    const clearResult = await index.searchContents('');
    assertFalse(clearResult.canceled);
    assertTrue(clearResult.wasClearSearch);
    assertFalse(
        !!profileHeader.$.editButtonContainer.querySelector('.search-bubble'));
  });

  test('ManageProfileHiddenWhenReplacedWithDialog', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    defaultBrowserProxy.reset();
    profileInfoBrowserProxy.reset();
    loadTimeData.overrideValues({
      replaceManageProfileWithDialog: true,
    });
    resetRouterForTesting();
    Router.getInstance().navigateTo(routes.BASIC);
    index = document.createElement('settings-home-page-index');
    document.body.appendChild(index);
    await profileInfoBrowserProxy.whenCalled('getProfileInfo');
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    await microtasksFinished();

    assertFalse(!!index.$.viewManager.querySelector('#manageProfile'));
    assertFalse(!!routes.MANAGE_PROFILE);
  });
  // </if>
});
