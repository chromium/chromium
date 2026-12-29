// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://settings/lazy_load.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {SettingsSyncControlsElement} from 'chrome://settings/lazy_load.js';
import type {CrRadioButtonElement, CrToggleElement, SyncPrefs} from 'chrome://settings/settings.js';
import {loadTimeData, Router, resetRouterForTesting, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertDeepEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isChildVisible, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {getSyncAllPrefs, getSyncAllPrefsManaged} from './sync_test_util.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';

import {PageStatus, routes, UserSelectableType, PluralStringProxyImpl} from 'chrome://settings/settings.js';
import type {PageRemote} from 'chrome://settings/lazy_load.js';
import {batchUploadPromoProxyFactory} from 'chrome://settings/lazy_load.js';
import {TestPluralStringProxy} from 'chrome://webui-test/test_plural_string_proxy.js';

import {TestBatchUploadPromoHandler} from './test_batch_upload_promo_browser_proxy.js';

// clang-format on

suite('SyncControlsTest', function() {
  let syncControls: SettingsSyncControlsElement;
  let browserProxy: TestSyncBrowserProxy;
  let syncEverything: CrRadioButtonElement;
  let customizeSync: CrRadioButtonElement;
  let radioGroup: HTMLElement;

  setup(async function() {
    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    syncControls = document.createElement('settings-sync-controls');
    syncControls.syncStatus = {
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    };
    document.body.appendChild(syncControls);

    // Start with Sync All.
    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefs());
    await microtasksFinished();

    syncEverything = syncControls.shadowRoot.querySelector(
        'cr-radio-button[name="sync-everything"]')!;
    customizeSync = syncControls.shadowRoot.querySelector(
        'cr-radio-button[name="customize-sync"]')!;
    const group = syncControls.shadowRoot.querySelector('cr-radio-group');
    assertTrue(!!group);
    radioGroup = group;
    assertTrue(!!customizeSync);
    assertTrue(!!radioGroup);
  });

  async function assertPrefs(
      prefs: SyncPrefs, datatypeControls: NodeListOf<CrToggleElement>) {
    const expected = getSyncAllPrefs();
    expected.syncAllDataTypes = false;
    assertDeepEquals(expected, prefs);

    webUIListenerCallback('sync-prefs-changed', expected);
    await microtasksFinished();

    // Assert that all the individual datatype controls are checked and enabled.
    for (const control of datatypeControls) {
      assertFalse(control.disabled);
      assertTrue(control.checked);
    }

    // Assert that all policy indicators are hidden.
    const policyIndicators =
        syncControls.shadowRoot.querySelectorAll('cr-policy-indicator');
    assertTrue(policyIndicators.length > 0);
    for (const indicator of policyIndicators) {
      assertFalse(isVisible(indicator));
    }

    browserProxy.resetResolver('setSyncDatatypes');
  }

  test('SettingIndividualDatatypes', async function() {
    assertTrue(syncEverything.checked);
    assertFalse(customizeSync.checked);
    assertEquals(
        syncControls.shadowRoot.querySelector('#syncAllDataTypesControl'),
        null);

    // Assert that all the individual datatype controls are disabled.
    const datatypeControls =
        syncControls.shadowRoot.querySelectorAll<CrToggleElement>(
            '.list-item:not([hidden]) > cr-toggle');

    assertTrue(datatypeControls.length > 0);
    for (const control of datatypeControls) {
      assertTrue(control.disabled);
      assertTrue(control.checked);
    }

    customizeSync.click();
    await eventToPromise('selected-changed', radioGroup);
    assertFalse(syncEverything.checked);
    assertTrue(customizeSync.checked);

    const prefs = await browserProxy.whenCalled('setSyncDatatypes');
    await assertPrefs(prefs, datatypeControls);
  });

  test('Syncing', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    // Controls are available when syncing and there is no error.
    assertFalse(syncControls.hidden);
  });

  test('SignedIn', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    // Controls are hidden when signed in, even if there is no error.
    assertTrue(syncControls.hidden);
  });

  test('SyncDisabled', async function() {
    syncControls.syncStatus = {
      disabled: true,
      hasError: false,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    // Controls are hidden when sync is disabled.
    assertTrue(syncControls.hidden);
  });

  test('SyncError', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    // Controls are hidden when there is an error but it's not a
    // passphrase error.
    assertTrue(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.ENTER_PASSPHRASE,
    };
    await microtasksFinished();
    // Controls are available when there is a passphrase error.
    assertFalse(syncControls.hidden);
  });

  test('BookmarkLimitError', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.SHOW_BOOKMARKS_LIMIT_HELP_ARTICLE,
    };
    await microtasksFinished();
    // Controls are available when there is a bookmark limit error.
    assertFalse(syncControls.hidden);
  });

  test('PasskeysLockedError', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.UNLOCK_PASSKEYS,
    };
    await microtasksFinished();
    // Controls are available when passkeys are locked.
    assertFalse(syncControls.hidden);
  });

  // Regression test for crbug.com/467318495.
  test('SyncNotConfirmed', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.CONFIRM_SYNC_SETTINGS,
    };
    await microtasksFinished();
    // Controls are not hidden when sync is not yet confirmed.
    assertFalse(syncControls.hidden);
  });

  // <if expr="is_chromeos">
  test('SyncCookiesSupported', async function() {
    // Sync everything enabled.
    assertTrue(syncEverything.checked);
    assertFalse(customizeSync.checked);

    // The cookies element is not visible when syncCookiesSupported is disabled
    // (default).
    let cookieListItem =
        syncControls.shadowRoot.querySelector('#cookiesSyncItem:not([hidden])');
    assertFalse(!!cookieListItem);

    // Enable syncCookiesSupported.
    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
      syncCookiesSupported: true,
    };
    await microtasksFinished();
    // The cookies element is now visible.
    cookieListItem =
        syncControls.shadowRoot.querySelector('#cookiesSyncItem:not([hidden])');
    assertTrue(!!cookieListItem);
    // Cookies checkbox is disabled.
    let cookiesCheckbox: CrToggleElement =
        syncControls.shadowRoot.querySelector('#cookiesCheckbox')!;
    assertTrue(!!cookiesCheckbox);
    assertTrue(cookiesCheckbox.disabled);
    assertTrue(cookiesCheckbox.checked);

    // Customize sync enabled.
    customizeSync.click();
    await eventToPromise('selected-changed', radioGroup);
    assertFalse(syncEverything.checked);
    assertTrue(customizeSync.checked);

    // Cookies checkbox is enabled.
    cookiesCheckbox =
        syncControls.shadowRoot.querySelector('#cookiesCheckbox')!;
    assertTrue(!!cookiesCheckbox);
    assertFalse(cookiesCheckbox.disabled);
    assertTrue(cookiesCheckbox.checked);
  });
  // </if>
});

suite('SyncControlsSubpageTest', function() {
  let syncControls: SettingsSyncControlsElement;
  let browserProxy: TestSyncBrowserProxy;

  setup(async function() {
    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    resetRouterForTesting();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    syncControls = document.createElement('settings-sync-controls');
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().SYNC_ADVANCED);
    document.body.appendChild(syncControls);

    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    assertEquals(router.getRoutes().SYNC_ADVANCED, router.getCurrentRoute());
  });

  teardown(function() {
    resetRouterForTesting();
  });

  test('SignedOut', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    const router = Router.getInstance();
    assertEquals(routes.ACCOUNT, router.getCurrentRoute());
  });

  test('PassphraseError', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.ENTER_PASSPHRASE,
    };
    await microtasksFinished();
    const router = Router.getInstance();
    assertEquals(router.getRoutes().SYNC_ADVANCED, router.getCurrentRoute());
  });

  test('SyncPaused', async function() {
    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.REAUTHENTICATE,
    };
    await microtasksFinished();
    const router = Router.getInstance();
    assertEquals(routes.ACCOUNT, router.getCurrentRoute());
  });

  test('NavigateToAccountSettingsWhenNotSyncing', async function() {
    const router = Router.getInstance();

    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    assertEquals(routes.ACCOUNT, router.getCurrentRoute());
  });
});

suite('SyncControlsAccountSettingsTest', function() {
  let syncControls: SettingsSyncControlsElement;
  let browserProxy: TestSyncBrowserProxy;
  let batchUploadPromoHandler: TestBatchUploadPromoHandler;
  let batchUploadPromoPageRemote: PageRemote;
  let pluralStringProxy: TestPluralStringProxy;

  setup(async function() {
    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    batchUploadPromoHandler = new TestBatchUploadPromoHandler();
    const {instance, remote} =
        batchUploadPromoProxyFactory.createForTest(batchUploadPromoHandler);
    batchUploadPromoProxyFactory.setInstance(instance);
    batchUploadPromoPageRemote = remote;

    pluralStringProxy = new TestPluralStringProxy();
    PluralStringProxyImpl.setInstance(pluralStringProxy);

    loadTimeData.overrideValues({showBatchUploadPromo: true});
    resetRouterForTesting();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(routes.ACCOUNT);
    syncControls = document.createElement('settings-sync-controls');
    document.body.appendChild(syncControls);

    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    assertEquals(routes.ACCOUNT, router.getCurrentRoute());
    await browserProxy.whenCalled('didNavigateToAccountSettingsPage');
  });

  teardown(function() {
    resetRouterForTesting();
  });

  async function setupPrefs() {
    const initialPrefs = getSyncAllPrefs();
    initialPrefs.syncAllDataTypes = false;
    webUIListenerCallback('sync-prefs-changed', initialPrefs);
    await microtasksFinished();
  }

  function assertControlsEnabled(enabled: boolean) {
    const datatypeControls =
        syncControls.shadowRoot.querySelectorAll<CrToggleElement>(
            '.list-item:not([hidden]) > cr-toggle');
    assertTrue(datatypeControls.length > 0);
    for (const control of datatypeControls) {
      assertEquals(!enabled, control.disabled);
    }
  }

  function assertSyncDisabledPolicyIndicatorShown(shown: boolean) {
    const policyIndicator = syncControls.shadowRoot.querySelector<Element>(
        '#syncDisabledIndicator');
    assertEquals(shown, isVisible(policyIndicator));
  }

  function assertIndividualItemPolicyIndicatorsShown(shown: boolean) {
    const policyIndicators = syncControls.shadowRoot.querySelectorAll(
        'cr-policy-indicator:not(#syncDisabledIndicator)');
    assertTrue(policyIndicators.length > 0);

    // We expect the indicators of the toggles for history, tabs, and saved tab
    // groups to be always hidden since they are merged into one toggle. On
    // ChromeOS, the Cookies Sync indicator (which is only compiled on ChromeOS)
    // is also hidden by default in this test setup since cookies sync is
    // disabled, resulting in 4 hidden indicators instead of 3.
    // <if expr="is_chromeos">
    const hiddenIndicators = shown ? 4 : policyIndicators.length;
    // </if>
    // <if expr="not is_chromeos">
    const hiddenIndicators = shown ? 3 : policyIndicators.length;
    // </if>
    let countHiddenIndicators = 0;
    for (const indicator of policyIndicators) {
      if (!isVisible(indicator)) {
        countHiddenIndicators++;
      }
    }

    assertEquals(hiddenIndicators, countHiddenIndicators);
  }

  test('SyncEverythingControlsAreHidden', function() {
    const radioGroup = syncControls.shadowRoot.querySelector('cr-radio-group');
    const syncEverything = syncControls.shadowRoot.querySelector(
        'cr-radio-button[name="sync-everything"]')!;
    const customizeSync = syncControls.shadowRoot.querySelector(
        'cr-radio-button[name="customize-sync"]')!;

    assertFalse(isVisible(radioGroup));
    assertFalse(isVisible(syncEverything));
    assertFalse(isVisible(customizeSync));
  });

  test('SignedIn', async function() {
    await setupPrefs();

    // Controls are shown when signed in and there is no error.
    assertFalse(syncControls.hidden);

    // Controls are also not disabled.
    assertControlsEnabled(true);
  });

  test('SignedInError', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    // Controls are hidden when signed in and there is an error.
    assertTrue(syncControls.hidden);
  });

  test('SignedInBookmarkLimitError', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.SHOW_BOOKMARKS_LIMIT_HELP_ARTICLE,
    };
    await microtasksFinished();
    // Controls are not hidden when signed in and there is a bookmark limit
    // error.
    assertFalse(syncControls.hidden);
  });

  test('SignedInPasskeysLockedError', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.UNLOCK_PASSKEYS,
    };
    await microtasksFinished();
    // Controls are hidden when signed in and there is a passkeys locked error.
    assertTrue(syncControls.hidden);
  });

  test('SignedInNeedsUpdate', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.UPGRADE_CLIENT,
    };
    await microtasksFinished();
    // Controls are not hidden when the user needs to update Chrome.
    assertFalse(syncControls.hidden);
  });

  test('SignedInPassphraseError', async function() {
    // Controls are available by default.
    assertFalse(syncControls.hidden);

    syncControls.syncStatus = {
      disabled: false,
      hasError: true,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.ENTER_PASSPHRASE,
    };
    await microtasksFinished();
    // Controls are hidden when signed in and there is a passphrase error.
    assertTrue(syncControls.hidden);
  });

  test('SignedInLocalSyncEnabled', async function() {
    await setupPrefs();

    // Controls are available by default.
    assertFalse(syncControls.hidden);

    const syncPrefs = getSyncAllPrefs();
    syncPrefs.localSyncEnabled = true;
    webUIListenerCallback('sync-prefs-changed', syncPrefs);
    await microtasksFinished();

    // Controls are hidden when signed in and local sync is enabled.
    assertTrue(syncControls.hidden);
  });

  test('ChangeDataTypeToggle', async function() {
    await setupPrefs();

    // Make sure that the autofill toggle is present and can be interacted with.
    const autofillToggle =
        syncControls.shadowRoot.querySelector<CrToggleElement>(
            '#autofillCheckbox');
    assertTrue(!!autofillToggle);
    assertFalse(autofillToggle.disabled);
    assertTrue(autofillToggle.checked);

    // Click to disable autofill sync.
    autofillToggle.click();
    await autofillToggle.updateComplete;

    let [pref, value] = await browserProxy.whenCalled('setSyncDatatype');
    assertEquals(pref, UserSelectableType.AUTOFILL);
    assertFalse(value);
    assertFalse(autofillToggle.checked);

    // Re-enable autofill sync.
    browserProxy.resetResolver('setSyncDatatype');
    autofillToggle.click();
    await autofillToggle.updateComplete;

    [pref, value] = await browserProxy.whenCalled('setSyncDatatype');
    assertEquals(pref, UserSelectableType.AUTOFILL);
    assertTrue(value);
    assertTrue(autofillToggle.checked);
  });

  test(
      'DisableMergedToggleAndShowPolicyIndicatorWhenHistoryAndTabsManaged',
      async () => {
        // Set history and tabs to managed.
        const syncPrefs = getSyncAllPrefs();
        syncPrefs.typedUrlsManaged = true;
        syncPrefs.tabsManaged = true;
        webUIListenerCallback('sync-prefs-changed', syncPrefs);
        await microtasksFinished();

        // The merged toggle is disabled, but checked because the types are
        // enabled.
        const mergedHistoryTabsToggle =
            syncControls.shadowRoot.querySelector<CrToggleElement>(
                '#mergedHistoryTabsToggle');
        assertTrue(!!mergedHistoryTabsToggle);
        assertTrue(mergedHistoryTabsToggle.disabled);
        assertTrue(mergedHistoryTabsToggle.checked);

        // Assert that the merged toggle's policy indicator is shown.
        const policyIndicator = syncControls.shadowRoot.querySelector<Element>(
            '#mergedHistoryTabsToggleIndicator');
        assertTrue(isVisible(policyIndicator));
      });

  test(
      'EnableMergedToggleAndHidePolicyIndicatorWhenOnlyOneDataTypeManaged',
      async () => {
        // Set only history to managed. Tabs remain not managed.
        const syncPrefs = getSyncAllPrefs();
        syncPrefs.typedUrlsManaged = true;
        webUIListenerCallback('sync-prefs-changed', syncPrefs);
        await microtasksFinished();

        // The merged toggle is not disabled, and checked because the types are
        // enabled.
        const mergedHistoryTabsToggle =
            syncControls.shadowRoot.querySelector<CrToggleElement>(
                '#mergedHistoryTabsToggle');
        assertTrue(!!mergedHistoryTabsToggle);
        assertFalse(mergedHistoryTabsToggle.disabled);
        assertTrue(mergedHistoryTabsToggle.checked);

        // Assert that the merged toggle's policy indicator is not shown.
        const policyIndicator = syncControls.shadowRoot.querySelector<Element>(
            '#mergedHistoryTabsToggleIndicator');
        assertFalse(isVisible(policyIndicator));
      });

  test('ChangeMergedHistoryTabsToggle', async function() {
    // Initially, only history is enabled. Tabs and saved tab groups are not.
    const syncPrefs = getSyncAllPrefs();
    syncPrefs.tabsSynced = false;
    syncPrefs.savedTabGroupsSynced = false;
    webUIListenerCallback('sync-prefs-changed', syncPrefs);
    await microtasksFinished();

    // Override `setSyncDatatype()` in order to collect calls.
    const originalSetSyncDatatype = browserProxy.setSyncDatatype;
    type SyncDatatypeCallArgs = [UserSelectableType, boolean];
    let callsMade: SyncDatatypeCallArgs[] = [];
    browserProxy.setSyncDatatype = function(
        pref: UserSelectableType, value: boolean): Promise<PageStatus> {
      callsMade.push([pref, value]);
      return Promise.resolve(PageStatus.DONE);
    };

    // Make sure that the merged history and tabs toggle is present and can be
    // interacted with. The toggle is checked, since at least one of the data
    // types is enabled.
    const mergedHistoryTabsToggle =
        syncControls.shadowRoot.querySelector<CrToggleElement>(
            '#mergedHistoryTabsToggle');
    assertTrue(!!mergedHistoryTabsToggle);
    assertFalse(mergedHistoryTabsToggle.disabled);
    assertTrue(mergedHistoryTabsToggle.checked);

    assertTrue(syncControls.syncPrefs!.typedUrlsSynced);
    assertFalse(syncControls.syncPrefs!.tabsSynced);
    assertFalse(syncControls.syncPrefs!.savedTabGroupsSynced);

    // Click to disable history and tabs.
    mergedHistoryTabsToggle.click();
    await mergedHistoryTabsToggle.updateComplete;

    assertEquals(3, callsMade.length);
    assertTrue(!!callsMade.find(
        ([pref, value]) =>
            pref === UserSelectableType.HISTORY && value === false));
    assertTrue(!!callsMade.find(
        ([pref, value]) =>
            pref === UserSelectableType.TABS && value === false));
    assertTrue(!!callsMade.find(
        ([pref, value]) =>
            pref === UserSelectableType.SAVED_TAB_GROUPS && value === false));

    assertFalse(mergedHistoryTabsToggle.checked);
    callsMade = [];

    // Re-enable history and tabs.
    mergedHistoryTabsToggle.click();
    await mergedHistoryTabsToggle.updateComplete;

    assertEquals(3, callsMade.length);
    assertTrue(!!callsMade.find(
        ([pref, value]) =>
            pref === UserSelectableType.HISTORY && value === true));
    assertTrue(!!callsMade.find(
        ([pref, value]) => pref === UserSelectableType.TABS && value === true));
    assertTrue(!!callsMade.find(
        ([pref, value]) =>
            pref === UserSelectableType.SAVED_TAB_GROUPS && value === true));

    assertTrue(mergedHistoryTabsToggle.checked);

    browserProxy.setSyncDatatype = originalSetSyncDatatype;
  });

  test(
      'DisableToggleAndHidePolicyIndicatorWhenSyncPrefsNotLoaded', async () => {
        webUIListenerCallback('sync-prefs-changed', undefined);
        await microtasksFinished();

        // Controls are still available when prefs are not loaded.
        assertFalse(syncControls.hidden);

        // However, they are disabled.
        assertControlsEnabled(false);

        // Assert that all policy indicators are hidden.
        assertSyncDisabledPolicyIndicatorShown(false);
        assertIndividualItemPolicyIndicatorsShown(false);
      });

  test('DisableToggleAndHidePolicyIndicatorWhenSyncIsDisabled', async () => {
    await setupPrefs();

    syncControls.syncStatus = {
      disabled: true,
      hasError: false,
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    // Controls are still available when sync is disabled.
    assertFalse(syncControls.hidden);

    // However, they are disabled.
    assertControlsEnabled(false);

    // Assert that only the sync disabled policy indicator is shown.
    assertSyncDisabledPolicyIndicatorShown(true);
    assertIndividualItemPolicyIndicatorsShown(false);
  });

  test('DisableToggleAndShowPolicyIndicatorWhenDataTypeIsManaged', async () => {
    // Set all prefs to managed.
    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefsManaged());
    await microtasksFinished();

    // Controls are still available when data types are managed.
    assertFalse(syncControls.hidden);

    // However, they are disabled.
    assertControlsEnabled(false);

    // Assert that only individual items' policy indicators are shown.
    assertSyncDisabledPolicyIndicatorShown(false);
    assertIndividualItemPolicyIndicatorsShown(true);
  });

  // Before crbug.com/433895051, the toggles were not shown before a syncStatus
  // update or refresh when the user navigated to the account settings page from
  // a different settings page. This test verifies they are shown directly upon
  // navigation.
  test('TogglesVisibilityUpdatedUponNavigation', async () => {
    const router = Router.getInstance();
    router.navigateTo(routes.PEOPLE);

    // Create the sync controls before navigating to the account settings page.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    syncControls = document.createElement('settings-sync-controls');
    document.body.appendChild(syncControls);
    syncControls.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    router.navigateTo(routes.ACCOUNT);
    await microtasksFinished();
    assertFalse(syncControls.hidden);
  });

  test('BatchUploadPromoNotVisibleWithoutLocalData', async () => {
    await setupPrefs();
    await microtasksFinished();

    assertFalse(isChildVisible(syncControls, '#batchUploadPromo'));
  });

  test('BatchUploadPromoWithLocalDataItemUponInitialization', async () => {
    const localDataCount = 5;
    batchUploadPromoHandler.setBatchUploadPromoLocalDataCount(localDataCount);

    // Create the sync controls again with the initial local data count.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    syncControls = document.createElement('settings-sync-controls');
    document.body.appendChild(syncControls);
    syncControls.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await setupPrefs();
    const pluralStringArgs =
        await pluralStringProxy.whenCalled('getPluralString');
    await microtasksFinished();

    assertEquals(localDataCount, pluralStringArgs.itemCount);
    assertTrue(isChildVisible(syncControls, '#batchUploadPromo'));
  });

  test('BatchUploadPromoWithOneLocalDataItem', async () => {
    const localDataCount = 1;
    await setupPrefs();

    // Notify the UI that there is one item to be uploaded and wait for the
    // batch upload promo to show.
    batchUploadPromoPageRemote.onLocalDataCountChanged(localDataCount);
    const pluralStringArgs =
        await pluralStringProxy.whenCalled('getPluralString');
    await microtasksFinished();

    const batchUploadElement =
        syncControls.shadowRoot.querySelector('#batchUploadPromo');
    assertTrue(!!batchUploadElement);
    assertTrue(isVisible(batchUploadElement));

    // Check that the correct version of the string would be displayed.
    assertEquals(localDataCount, pluralStringArgs.itemCount);
  });

  test('BatchUploadPromoWithMultipleLocalDataItems', async () => {
    const localDataCount = 5;
    await setupPrefs();

    // Notify the UI that there are multiple items to be uploaded and wait for
    // the batch upload promo to show.
    batchUploadPromoPageRemote.onLocalDataCountChanged(localDataCount);
    const pluralStringArgs =
        await pluralStringProxy.whenCalled('getPluralString');
    await microtasksFinished();

    const batchUploadElement =
        syncControls.shadowRoot.querySelector('#batchUploadPromo');
    assertTrue(!!batchUploadElement);
    assertTrue(isVisible(batchUploadElement));

    // Check that the correct version of the string would be displayed.
    assertEquals(localDataCount, pluralStringArgs.itemCount);
  });

  test('BatchUploadPromoClickOpensDialog', async () => {
    const localDataCount = 5;
    await setupPrefs();

    pluralStringProxy.text += ' <a href="#" id="openBatchUploadLink">link</a>';

    // Notify the UI that there are multiple items to be uploaded and wait for
    // the batch upload promo to show.
    batchUploadPromoPageRemote.onLocalDataCountChanged(localDataCount);
    const pluralStringArgs =
        await pluralStringProxy.whenCalled('getPluralString');
    await microtasksFinished();

    assertTrue(isChildVisible(syncControls, '#batchUploadPromo'));
    assertEquals(localDataCount, pluralStringArgs.itemCount);

    // Simulate an update to sync controls (e.g. prefs change) to trigger a
    // re-render after the promo was displayed. Check crbug.com/561406312 for
    // more details.
    syncControls.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    const batchUploadLinkElement =
        syncControls.shadowRoot.querySelector<HTMLElement>(
            '#openBatchUploadLink');
    assertTrue(!!batchUploadLinkElement);
    batchUploadLinkElement.click();

    // Make sure the call to open the batch upload dialog is executed.
    assertEquals(
        1, batchUploadPromoHandler.getCallCount('onBatchUploadPromoClicked'));
  });

  test('BatchUploadPromoNotInitializedOffAccountRoute', async () => {
    const localDataCount = 5;
    batchUploadPromoHandler.setBatchUploadPromoLocalDataCount(localDataCount);
    batchUploadPromoHandler.reset();

    const router = Router.getInstance();
    router.navigateTo(routes.PEOPLE);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    syncControls = document.createElement('settings-sync-controls');
    document.body.appendChild(syncControls);
    syncControls.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await setupPrefs();
    await microtasksFinished();

    assertEquals(
        0,
        batchUploadPromoHandler.getCallCount(
            'getBatchUploadPromoLocalDataCount'));
    assertFalse(isChildVisible(syncControls, '#batchUploadPromo'));

    // Navigating to the account settings page initializes the promo.
    router.navigateTo(routes.ACCOUNT);
    await batchUploadPromoHandler.whenCalled(
        'getBatchUploadPromoLocalDataCount');
    const pluralStringArgs =
        await pluralStringProxy.whenCalled('getPluralString');
    await microtasksFinished();

    assertEquals(
        1,
        batchUploadPromoHandler.getCallCount(
            'getBatchUploadPromoLocalDataCount'));
    assertEquals(localDataCount, pluralStringArgs.itemCount);
    assertTrue(isChildVisible(syncControls, '#batchUploadPromo'));

    // Navigating away and back to the account settings page does not
    // re-initialize the promo.
    router.navigateTo(routes.PEOPLE);
    await microtasksFinished();
    router.navigateTo(routes.ACCOUNT);
    await microtasksFinished();
    assertEquals(
        1,
        batchUploadPromoHandler.getCallCount(
            'getBatchUploadPromoLocalDataCount'));
  });

  test('BatchUploadPromoNotInitializedWhenDisabled', async () => {
    loadTimeData.overrideValues({showBatchUploadPromo: false});
    batchUploadPromoHandler.reset();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    syncControls = document.createElement('settings-sync-controls');
    document.body.appendChild(syncControls);
    syncControls.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    await setupPrefs();
    await microtasksFinished();

    assertEquals(
        0,
        batchUploadPromoHandler.getCallCount(
            'getBatchUploadPromoLocalDataCount'));
    assertFalse(isChildVisible(syncControls, '#batchUploadPromo'));
  });

  test('SubheaderIncludesEmailWhenSettingsRefresh2026Enabled', async () => {
    function getSubheaderText(): string {
      // <if expr="is_chromeos">
      return syncControls.shadowRoot
          .querySelector<HTMLElement&{localizedString: string}>(
              '#toggles-subheader localized-link')!.localizedString;
      // </if>
      // <if expr="not is_chromeos">
      return syncControls.shadowRoot.querySelector('#toggles-subheader')!
          .textContent.trim();
      // </if>
    }

    const initialRefresh = loadTimeData.getString('settingsRefresh2026');
    try {
      loadTimeData.overrideValues({settingsRefresh2026: ''});
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      syncControls = document.createElement('settings-sync-controls');
      syncControls.syncStatus = {
        disabled: false,
        hasError: false,
        signedInState: SignedInState.SIGNED_IN,
        signedInUsername: 'elisa@gmail.com',
        statusAction: StatusAction.NO_ACTION,
      };
      document.body.appendChild(syncControls);
      await microtasksFinished();
      assertEquals(
          loadTimeData.getString('accountDataTypesBody'), getSubheaderText());

      loadTimeData.overrideValues(
          {settingsRefresh2026: 'settings-refresh-2026'});
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      syncControls = document.createElement('settings-sync-controls');
      syncControls.syncStatus = {
        disabled: false,
        hasError: false,
        signedInState: SignedInState.SIGNED_IN,
        statusAction: StatusAction.NO_ACTION,
      };
      document.body.appendChild(syncControls);
      await microtasksFinished();
      assertEquals(
          loadTimeData.getString('accountDataTypesBody'), getSubheaderText());

      syncControls.syncStatus = {
        disabled: false,
        hasError: false,
        signedInState: SignedInState.SIGNED_IN,
        signedInUsername: 'elisa@gmail.com',
        statusAction: StatusAction.NO_ACTION,
      };
      await microtasksFinished();
      assertEquals(
          loadTimeData.getStringF(
              'accountDataTypesBodyWithEmail', 'elisa@gmail.com'),
          getSubheaderText());
    } finally {
      loadTimeData.overrideValues({settingsRefresh2026: initialRefresh});
    }
  });
});

// Test to check that toggles are disabled when sync types are managed by
// policy.
suite('SyncControlsManagedTest', function() {
  let syncControls: SettingsSyncControlsElement;
  let browserProxy: TestSyncBrowserProxy;
  let syncEverything: CrRadioButtonElement;
  let customizeSync: CrRadioButtonElement;
  let radioGroup: HTMLElement;

  setup(async function() {
    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    syncControls = document.createElement('settings-sync-controls');
    document.body.appendChild(syncControls);

    // Start with all prefs managed.
    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefsManaged());
    // Enable Cookie sync.
    syncControls.syncStatus = {
      disabled: false,
      hasError: false,
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
      syncCookiesSupported: true,
    };
    await microtasksFinished();

    syncEverything = syncControls.shadowRoot.querySelector(
        'cr-radio-button[name="sync-everything"]')!;
    customizeSync = syncControls.shadowRoot.querySelector(
        'cr-radio-button[name="customize-sync"]')!;
    const group = syncControls.shadowRoot.querySelector('cr-radio-group');
    assertTrue(!!group);
    radioGroup = group;
    assertTrue(!!syncEverything);
    assertTrue(!!customizeSync);
  });

  test('SettingIndividualDatatypesManaged', async function() {
    // The syncEverything and customizeSync buttons should not be affected by
    // the managed state.
    assertTrue(syncEverything.checked);
    assertFalse(customizeSync.checked);

    const datatypeControls =
        syncControls.shadowRoot.querySelectorAll<CrToggleElement>(
            '.list-item:not([hidden]) > cr-toggle');
    assertTrue(datatypeControls.length > 0);

    // Assert that all toggles have the policy indicator icon visible when they
    // are all managed.
    const policyIndicators = syncControls.shadowRoot.querySelectorAll(
        'cr-policy-indicator:not(#syncDisabledIndicator):' +
        'not(#mergedHistoryTabsToggleIndicator)');
    assertTrue(policyIndicators.length > 0);
    for (const indicator of policyIndicators) {
      assertTrue(isVisible(indicator));
    }

    // Assert that all the individual datatype controls are disabled and
    // unchecked.
    for (const control of datatypeControls) {
      assertTrue(control.disabled);
      assertFalse(control.checked);
    }

    customizeSync.click();
    await eventToPromise('selected-changed', radioGroup);
    assertFalse(syncEverything.checked);
    assertTrue(customizeSync.checked);

    const prefs = await browserProxy.whenCalled('setSyncDatatypes');

    const expected = getSyncAllPrefsManaged();
    expected.syncAllDataTypes = false;
    assertDeepEquals(expected, prefs);

    webUIListenerCallback('sync-prefs-changed', expected);
    await microtasksFinished();

    // Assert that all the individual datatype controls are still unchecked and
    // disabled.
    for (const control of datatypeControls) {
      assertTrue(control.disabled);
      assertFalse(control.checked);
    }
    browserProxy.resetResolver('setSyncDatatypes');
  });
});

suite('AutofillAndPaymentsToggles', function() {
  let autofillCheckbox: CrToggleElement;
  let paymentsCheckbox: CrToggleElement;

  function updateComplete(): Promise<void> {
    return Promise
        .all([
          autofillCheckbox.updateComplete,
          paymentsCheckbox.updateComplete,
        ])
        .then(() => {});
  }

  setup(async function() {
    const browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const syncControls = document.createElement('settings-sync-controls');
    syncControls.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    document.body.appendChild(syncControls);

    webUIListenerCallback('sync-prefs-changed', getSyncAllPrefs());
    await microtasksFinished();

    const customizeSync: CrRadioButtonElement =
        syncControls.shadowRoot.querySelector(
            'cr-radio-button[name="customize-sync"]')!;
    const radioGroup = syncControls.shadowRoot.querySelector('cr-radio-group');
    autofillCheckbox =
        syncControls.shadowRoot.querySelector('#autofillCheckbox')!;
    paymentsCheckbox =
        syncControls.shadowRoot.querySelector('#paymentsCheckbox')!;
    assertTrue(!!customizeSync);
    assertTrue(!!radioGroup);
    assertTrue(!!autofillCheckbox);
    assertTrue(!!paymentsCheckbox);

    customizeSync.click();
    await eventToPromise('selected-changed', radioGroup);
    assertTrue(customizeSync.checked);
    assertTrue(autofillCheckbox.checked);
    assertTrue(paymentsCheckbox.checked);
  });

  // Before crbug.com/40265120, the autofill and payments toggles used to be
  // coupled. This test verifies they no longer are.
  test('DecoupledAutofillPaymentsToggles', async function() {
    // Disable Autofill sync.
    autofillCheckbox.click();
    await updateComplete();
    assertFalse(autofillCheckbox.checked);
    assertTrue(paymentsCheckbox.checked);
    assertFalse(paymentsCheckbox.disabled);

    // Disable Payment methods sync.
    paymentsCheckbox.click();
    await updateComplete();
    assertFalse(autofillCheckbox.checked);
    assertFalse(paymentsCheckbox.checked);
    assertFalse(paymentsCheckbox.disabled);

    // Enable Autofill sync.
    autofillCheckbox.click();
    await updateComplete();
    assertTrue(autofillCheckbox.checked);
    assertFalse(paymentsCheckbox.checked);
    assertFalse(paymentsCheckbox.disabled);
  });
});
