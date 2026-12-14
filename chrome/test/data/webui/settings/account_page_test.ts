// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {CrCollapseElement, CrExpandButtonElement, SettingsAccountPageElement, SettingsSyncEncryptionOptionsElement} from 'chrome://settings/lazy_load.js';
import {loadTimeData, OpenWindowProxyImpl, resetRouterForTesting, Router, routes, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {getSyncAllPrefs, simulateStoredAccounts, simulateSyncStatus} from './sync_test_util.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';


suite('AccountPage', function() {
  let accountSettingsPage: SettingsAccountPageElement;
  let testSyncBrowserProxy: TestSyncBrowserProxy;
  let openWindowProxy: TestOpenWindowProxy;
  let encryptionElement: SettingsSyncEncryptionOptionsElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      enableDeviceTabVisibilitySettings: false,
      mayShowLinkedGoogleServicesSetting: false,
      settingsRefresh2026: '',
      // <if expr="is_chromeos">
      osSettingsAccountsPageUrl: 'chrome://os-settings/osPeople',
      // </if>
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    testSyncBrowserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(testSyncBrowserProxy);

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    accountSettingsPage = createSettingsAccountPageElement();
    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefs());
    Router.getInstance().navigateTo(routes.ACCOUNT);

    await microtasksFinished();
    encryptionElement = accountSettingsPage.shadowRoot.querySelector(
        'settings-sync-encryption-options')!;
    assertTrue(!!encryptionElement, 'encryptionElement');

    await testSyncBrowserProxy.whenCalled('getStoredAccounts');
    simulateStoredAccounts([{email: 'foo@foo.com'}]);
    await microtasksFinished();
  });

  teardown(function() {
    accountSettingsPage.remove();
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
  });

  function createSettingsAccountPageElement(): SettingsAccountPageElement {
    const element = document.createElement('settings-account-page');
    testSyncBrowserProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    document.body.appendChild(element);
    return element;
  }

  async function assertElementLinksToUrl(element: string, url: string) {
    openWindowProxy.resetResolver('openUrl');
    const linkRow =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(element);
    assertTrue(!!linkRow);
    linkRow.click();
    await microtasksFinished();
    const openedUrl = await openWindowProxy.whenCalled('openUrl');
    assertEquals(loadTimeData.getString(url), openedUrl);
  }

  // Tests that all elements are visible.
  test('ShowCorrectRows', function() {
    assertEquals(routes.ACCOUNT, Router.getInstance().getCurrentRoute());

    assertTrue(
        isChildVisible(accountSettingsPage, 'settings-sync-account-control'));
    assertTrue(isChildVisible(accountSettingsPage, 'settings-sync-controls'));
    assertTrue(isChildVisible(accountSettingsPage, '#syncDashboardLink'));
    assertTrue(isChildVisible(accountSettingsPage, '#manage-google-account'));
    // <if expr="is_chromeos">
    assertTrue(isChildVisible(accountSettingsPage, '#manage-device-accounts'));
    // </if>
    // <if expr="not is_chromeos">
    assertFalse(isChildVisible(accountSettingsPage, '#manage-device-accounts'));
    // </if>
    assertTrue(
        isChildVisible(accountSettingsPage, '#activityControlsLinkRowV2'));
    assertTrue(isChildVisible(accountSettingsPage, '#encryptionDescription'));
    assertFalse(isChildVisible(accountSettingsPage, '#encryptionCollapse'));
  });

  // Tests that we navigate back to the people page if the user is not signed
  // in.
  test('AccountSettingsPageUnavailableWhenNotSignedIn', async function() {
    webUIListenerCallback('sync-status-changed', {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();

    assertEquals(routes.PEOPLE, Router.getInstance().getCurrentRoute());
  });

  test('RedirectToHomeRoute_SettingsRefresh2026', async function() {
    loadTimeData.overrideValues({settingsRefresh2026: 'settings-refresh-2026'});
    resetRouterForTesting();
    Router.getInstance().navigateTo(routes.ACCOUNT);
    await microtasksFinished();

    webUIListenerCallback('sync-status-changed', {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();

    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
  });

  test('RowsLinkToCorrectUrls', async function() {
    await assertElementLinksToUrl('#syncDashboardLink', 'syncDashboardUrl');
    await assertElementLinksToUrl('#manage-google-account', 'googleAccountUrl');
    // <if expr="is_chromeos">
    await assertElementLinksToUrl(
        '#manage-device-accounts', 'osSettingsAccountsPageUrl');
    // </if>
    await assertElementLinksToUrl(
        '#activityControlsLinkRowV2', 'activityControlsUrl');
  });

  // Tests the Advanced Sync Settings
  test('EncryptionExpandButton', async function() {
    const encryptionDescription =
        accountSettingsPage.shadowRoot.querySelector<CrExpandButtonElement>(
            '#encryptionDescription');
    const encryptionCollapse =
        accountSettingsPage.shadowRoot.querySelector<CrCollapseElement>(
            '#encryptionCollapse');
    assertTrue(!!encryptionDescription);
    assertTrue(!!encryptionCollapse);

    // No encryption with custom passphrase.
    assertFalse(encryptionCollapse.opened);
    encryptionDescription.click();
    await microtasksFinished();
    assertTrue(encryptionCollapse.opened);

    // Push sync prefs with |prefs.encryptAllData| unchanged. The encryption
    // menu should not collapse.
    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefs());
    await microtasksFinished();
    assertTrue(encryptionCollapse.opened);

    encryptionDescription.click();
    await microtasksFinished();
    assertFalse(encryptionCollapse.opened);

    // Data encrypted with custom passphrase.
    // The encryption menu should be expanded.
    const prefs = getSyncAllPrefs();
    prefs.encryptAllData = true;
    webUIListenerCallback('sync-prefs-changed', prefs);
    await microtasksFinished();
    assertTrue(encryptionCollapse.opened);

    // Clicking |reset Sync| does not change the expansion state.
    const link =
        encryptionDescription.querySelector<HTMLAnchorElement>('a[href]');
    assertTrue(!!link);
    link.target = '';
    link.href = '#';
    // Prevent the link from triggering a page navigation when tapped.
    // Breaks the test in Vulcanized mode.
    link.addEventListener('click', e => e.preventDefault());
    link.click();
    assertTrue(encryptionCollapse.opened);
  });

  test('RadioBoxesHiddenWhenPassphraseRequired', async function() {
    const prefs = getSyncAllPrefs();
    prefs.encryptAllData = true;
    prefs.passphraseRequired = true;
    webUIListenerCallback('sync-prefs-changed', prefs);

    await microtasksFinished();

    assertTrue(
        accountSettingsPage.shadowRoot
            .querySelector<HTMLElement>('#encryptionDescription')!.hidden);
    assertFalse(!!encryptionElement.shadowRoot.querySelector(
        '#encryptionRadioGroupContainer'));
  });

  test('EEAChoiceCountry', async function() {
    loadTimeData.overrideValues({
      mayShowLinkedGoogleServicesSetting: true,
    });
    resetRouterForTesting();
    accountSettingsPage = createSettingsAccountPageElement();
    Router.getInstance().navigateTo(routes.ACCOUNT);
    await microtasksFinished();

    assertFalse(
        isChildVisible(accountSettingsPage, '#activityControlsLinkRowV2'));
    assertTrue(
        isChildVisible(accountSettingsPage, '#personalizationExpandButton'));

    // The personalization section is collapsed by default.
    const personalizationCollapse =
        accountSettingsPage.shadowRoot.querySelector<CrCollapseElement>(
            '#personalizationCollapse');
    assertTrue(!!personalizationCollapse);
    assertFalse(personalizationCollapse.opened);

    // Clicking the expand-button expands the collapse.
    const expandButton =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
            '#personalizationExpandButton');
    assertTrue(!!expandButton);
    expandButton.click();
    await microtasksFinished();
    assertTrue(personalizationCollapse.opened);

    // Clicking the expand-button again collapses the collapse.
    expandButton.click();
    await microtasksFinished();
    assertFalse(personalizationCollapse.opened);

    // The linkedServices row is only visible when the collapse is expanded.
    expandButton.click();
    await microtasksFinished();

    const linkedServicesLinkRow =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
            '#linkedServicesLinkRow');
    assertTrue(!!linkedServicesLinkRow);
    linkedServicesLinkRow.click();
    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(loadTimeData.getString('linkedServicesUrl'), url);
  });

  // The sync dashboard is not accessible by supervised
  // users, so it should remain hidden.
  test('SyncDashboardHiddenFromSupervisedUsers', async function() {
    const dashboardLink =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
            '#syncDashboardLink')!;

    const prefs = getSyncAllPrefs();
    webUIListenerCallback('sync-prefs-changed', prefs);

    // Normal user
    assertFalse(dashboardLink.hidden);

    // Supervised user
    await testSyncBrowserProxy.whenCalled('getSyncStatus');
    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_IN,
      supervisedUser: true,
      statusAction: StatusAction.NO_ACTION,
    });
    assertTrue(dashboardLink.hidden);
  });

  test('ManageGoogleAccountHiddenOnError', async function() {
    const manageGoogleAccount =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
            '#manage-google-account')!;

    // Normal user without error.
    assertFalse(manageGoogleAccount.hidden);

    // Sync error.
    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_IN,
      hasError: true,
      statusAction: StatusAction.NO_ACTION,
    });
    assertTrue(manageGoogleAccount.hidden);

    // Error cleared.
    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_IN,
      hasError: false,
      statusAction: StatusAction.NO_ACTION,
    });
    assertFalse(manageGoogleAccount.hidden);
  });

  // Verifies that the Device tab visibility link row is only shown when the
  // feature is enabled and navigates to the Device tab visibility subpage.
  test('DeviceTabVisibilityLinkRow', async function() {
    const linkRowSelector = '#deviceTabVisibilityLinkRow';
    // Explicitly disable the feature flag and verify the link row is hidden.
    loadTimeData.overrideValues({
      enableDeviceTabVisibilitySettings: false,
    });
    resetRouterForTesting();
    accountSettingsPage = createSettingsAccountPageElement();
    await microtasksFinished();
    assertFalse(isChildVisible(accountSettingsPage, linkRowSelector));

    // Enable the feature flag and recreate the Account settings page.
    loadTimeData.overrideValues({
      enableDeviceTabVisibilitySettings: true,
    });
    resetRouterForTesting();
    accountSettingsPage = createSettingsAccountPageElement();
    Router.getInstance().navigateTo(routes.ACCOUNT);
    await microtasksFinished();

    const row = accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
        linkRowSelector);
    assertTrue(!!row);
    assertTrue(isChildVisible(accountSettingsPage, linkRowSelector));

    // Clicking the row navigates the Settings router to the subpage route.
    row.click();
    await microtasksFinished();
    assertEquals(
        routes.DEVICE_TAB_VISIBILITY, Router.getInstance().getCurrentRoute());

    // Navigate back to the Account page and verify the link row is visible
    // before signing out.
    Router.getInstance().navigateTo(routes.ACCOUNT);
    await microtasksFinished();
    assertTrue(isChildVisible(accountSettingsPage, linkRowSelector));

    // The link row is hidden when the user is signed out.
    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_OUT,
      hasError: false,
      statusAction: StatusAction.NO_ACTION,
    });
    assertFalse(isChildVisible(accountSettingsPage, linkRowSelector));
  });
});

suite('AccountPageSettingsRefresh2026', function() {
  let accountSettingsPage: SettingsAccountPageElement;
  let testSyncBrowserProxy: TestSyncBrowserProxy;

  function createPage(): SettingsAccountPageElement {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const element = document.createElement('settings-account-page');
    document.body.appendChild(element);
    return element;
  }

  setup(async function() {
    loadTimeData.overrideValues({
      enableDeviceTabVisibilitySettings: false,
      mayShowLinkedGoogleServicesSetting: false,
      settingsRefresh2026: 'settings-refresh-2026',
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();

    testSyncBrowserProxy = new TestSyncBrowserProxy();
    testSyncBrowserProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    SyncBrowserProxyImpl.setInstance(testSyncBrowserProxy);

    accountSettingsPage = createPage();
    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefs());
    Router.getInstance().navigateTo(routes.ACCOUNT);
    await microtasksFinished();
  });

  teardown(function() {
    accountSettingsPage.remove();
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
  });

  test('ShowsAccountControlsWithoutAccountCard', function() {
    assertFalse(!!accountSettingsPage.shadowRoot.querySelector(
        'settings-sync-account-control'));
    assertTrue(isChildVisible(accountSettingsPage, 'settings-sync-controls'));
    assertTrue(isChildVisible(accountSettingsPage, '#syncDashboardLink'));
    assertTrue(
        isChildVisible(accountSettingsPage, '#activityControlsLinkRowV2'));
    assertTrue(isChildVisible(accountSettingsPage, '#manage-google-account'));
    assertTrue(isChildVisible(accountSettingsPage, '#encryptionDescription'));
  });

  // <if expr="not is_chromeos">
  test('SignOutButton', async function() {
    const signoutButton =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
            '#signout-button');
    assertTrue(!!signoutButton);
    assertTrue(isChildVisible(accountSettingsPage, '#signout-button'));

    signoutButton.click();
    const deleteProfile = await testSyncBrowserProxy.whenCalled('signOut');
    assertFalse(deleteProfile);

    await simulateSyncStatus({
      domain: 'example.com',
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    });
    assertFalse(isChildVisible(accountSettingsPage, '#signout-button'));

    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.UPGRADE_CLIENT,
    });
    assertTrue(isChildVisible(accountSettingsPage, '#signout-button'));

    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.ENTER_PASSPHRASE,
    });
    assertTrue(isChildVisible(accountSettingsPage, '#signout-button'));
  });
  // </if>

  test('PassphraseRequiredHidesAdvancedSection', async function() {
    const syncSection =
        accountSettingsPage.shadowRoot.querySelector<HTMLElement>(
            '#sync-section')!;
    assertFalse(syncSection.hidden);

    const prefs = getSyncAllPrefs();
    prefs.encryptAllData = true;
    prefs.passphraseRequired = true;
    webUIListenerCallback('sync-prefs-changed', prefs);
    await microtasksFinished();

    assertTrue(syncSection.hidden);
  });
});
