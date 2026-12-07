// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
// <if expr="not is_chromeos">
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
// </if>
import type {CrLinkRowElement, SettingsHomePageElement} from 'chrome://settings/settings.js';
import {loadTimeData, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {simulateSyncStatus} from './sync_test_util.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';
// clang-format on

suite('HomePage', function() {
  let homePage: SettingsHomePageElement;
  let syncBrowserProxy: TestSyncBrowserProxy;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    syncBrowserProxy = new TestSyncBrowserProxy();
    syncBrowserProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    };
    SyncBrowserProxyImpl.setInstance(syncBrowserProxy);

    Router.getInstance().navigateTo(routes.BASIC);
    homePage = document.createElement('settings-home-page');
    document.body.appendChild(homePage);

    await syncBrowserProxy.whenCalled('getSyncStatus');
    await microtasksFinished();
  });

  teardown(function() {
    homePage.remove();
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetPageVisibilityForTesting();
    resetRouterForTesting();
  });

  test('SyncAndGoogleServicesRowsVisibilityAndNavigation', async function() {
    assertFalse(isChildVisible(homePage, '#sync-setup'));
    assertTrue(isChildVisible(homePage, '#google-services'));

    const googleServicesRow =
        homePage.shadowRoot.querySelector<CrLinkRowElement>('#google-services');
    assertTrue(!!googleServicesRow);
    googleServicesRow.click();
    await microtasksFinished();
    assertEquals(
        routes.GOOGLE_SERVICES, Router.getInstance().getCurrentRoute());

    Router.getInstance().navigateTo(routes.BASIC);
    await simulateSyncStatus({
      signedInState: SignedInState.SYNCING,
      statusAction: StatusAction.NO_ACTION,
    });
    assertTrue(isChildVisible(homePage, '#sync-setup'));
    assertFalse(isChildVisible(homePage, '#google-services'));

    const syncRow =
        homePage.shadowRoot.querySelector<CrLinkRowElement>('#sync-setup');
    assertTrue(!!syncRow);
    syncRow.click();
    await microtasksFinished();

    assertEquals(routes.SYNC, Router.getInstance().getCurrentRoute());
  });

  // <if expr="is_chromeos">
  test('SyncSetupSubLabelUpdatedForError', async function() {
    const errorText =
        'To use and save Chromium data in your Google Account, enter your ' +
        'passphrase';
    await simulateSyncStatus({
      signedInState: SignedInState.SYNCING,
      hasError: true,
      statusAction: StatusAction.ENTER_PASSPHRASE,
      statusText: errorText,
    });

    const syncRow =
        homePage.shadowRoot.querySelector<CrLinkRowElement>('#sync-setup');
    assertTrue(!!syncRow);
    assertEquals(errorText, syncRow.subLabel);
  });
  // </if>

  // <if expr="not is_chromeos">
  test('ImportDataButton', async function() {
    assertTrue(isChildVisible(homePage, '#importDataDialogTrigger'));
    const importDataRow =
        homePage.shadowRoot.querySelector<HTMLElement>('#importDataRow');
    assertTrue(!!importDataRow);
    assertEquals(64, importDataRow.getBoundingClientRect().height);

    importDataRow.click();
    await microtasksFinished();
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());

    homePage.$.importDataDialogTrigger.click();
    await microtasksFinished();
    assertEquals(routes.IMPORT_DATA, Router.getInstance().getCurrentRoute());
  });

  test('SyncSettingsSavedToast', async function() {
    assertFalse(homePage.$.toast.open);
    webUIListenerCallback('sync-settings-saved');
    await microtasksFinished();
    assertTrue(homePage.$.toast.open);
  });
  // </if>
});
