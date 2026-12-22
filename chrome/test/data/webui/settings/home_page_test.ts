// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
// <if expr="not is_chromeos">
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {DefaultBrowserInfo} from 'chrome://settings/settings.js';
import {DefaultBrowserBrowserProxyImpl} from 'chrome://settings/settings.js';
// </if>
import type {CrLinkRowElement, SettingsHomePageElement} from 'chrome://settings/settings.js';
import {loadTimeData, OpenWindowProxyImpl, ProfileInfoBrowserProxyImpl, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {simulateSyncStatus} from './sync_test_util.js';
// <if expr="not is_chromeos">
import {TestDefaultBrowserBrowserProxy} from './test_default_browser_browser_proxy.js';
// </if>
import {TestProfileInfoBrowserProxy} from './test_profile_info_browser_proxy.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';
// clang-format on

// <if expr="not is_chromeos">
const defaultBrowserInfo: DefaultBrowserInfo = {
  canBeDefault: true,
  canPin: false,
  isDefault: false,
  isDisabledByPolicy: false,
  isUnknownError: false,
};
// </if>

suite('HomePage', function() {
  // <if expr="is_chromeos">
  const initialIsAccountManagerEnabled =
      loadTimeData.getBoolean('isAccountManagerEnabled');
  // </if>
  // <if expr="not is_chromeos">
  const initialReplaceManageProfileWithDialog =
      loadTimeData.getBoolean('replaceManageProfileWithDialog');
  // </if>
  let homePage: SettingsHomePageElement;
  let openWindowProxy: TestOpenWindowProxy;
  let profileInfoBrowserProxy: TestProfileInfoBrowserProxy;
  let syncBrowserProxy: TestSyncBrowserProxy;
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
      showWhatsNewChip: true,
      // </if>
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    // <if expr="not is_chromeos">
    defaultBrowserProxy = new TestDefaultBrowserBrowserProxy();
    DefaultBrowserBrowserProxyImpl.setInstance(defaultBrowserProxy);
    // </if>

    profileInfoBrowserProxy = new TestProfileInfoBrowserProxy();
    ProfileInfoBrowserProxyImpl.setInstance(profileInfoBrowserProxy);

    syncBrowserProxy = new TestSyncBrowserProxy();
    syncBrowserProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    };
    SyncBrowserProxyImpl.setInstance(syncBrowserProxy);

    Router.getInstance().navigateTo(routes.BASIC);
    homePage = document.createElement('settings-home-page');
    document.body.appendChild(homePage);

    await profileInfoBrowserProxy.whenCalled('getProfileInfo');
    await syncBrowserProxy.whenCalled('getSyncStatus');
    // <if expr="not is_chromeos">
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    // </if>
    await microtasksFinished();
  });

  teardown(function() {
    homePage.remove();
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
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetPageVisibilityForTesting();
    resetRouterForTesting();
  });

  test('ProfileHeaderOrderAndData', function() {
    const profileHeader = homePage.shadowRoot.querySelector('profile-header');
    const chipRow =
        homePage.shadowRoot.querySelector<HTMLElement>('#quickActionChips');
    assertTrue(!!profileHeader);
    assertTrue(!!chipRow);

    const children = Array.from(homePage.shadowRoot.children);
    assertTrue(children.indexOf(profileHeader) < children.indexOf(chipRow));
    assertEquals(
        profileInfoBrowserProxy.fakeProfileInfo.name,
        profileHeader.$.name.textContent.trim());
  });

  test('QuickActionChips', async function() {
    const chipRow =
        homePage.shadowRoot.querySelector<HTMLElement>('#quickActionChips');
    const section = homePage.shadowRoot.querySelector('settings-section');
    assertTrue(!!chipRow);
    assertTrue(!!section);

    const children = Array.from(homePage.shadowRoot.children);
    assertTrue(children.indexOf(chipRow) < children.indexOf(section));

    const chips = chipRow.querySelectorAll('quick-action-chip');
    const expectedChips = [
      {
        icon: 'settings:palette',
        label: 'Customize appearance',
        url: 'chrome://settings/appearance',
        expectedRoute: routes.APPEARANCE,
      },
      // <if expr="not is_chromeos">
      {
        icon: 'settings20:note-stack-add',
        label: 'See what\'s new',
        url: 'chrome://whats-new',
        expectedRoute: null,
      },
      // </if>
      {
        icon: 'cr20:password-manager',
        label: 'Manage passwords',
        url: 'chrome://password-manager/passwords',
        expectedRoute: null,
      },
    ];
    assertEquals(expectedChips.length, chips.length);

    for (let i = 0; i < expectedChips.length; i++) {
      const chip = chips[i]!;
      const expected = expectedChips[i]!;
      assertEquals(expected.icon, chip.icon);
      assertEquals(expected.label, chip.label);
      assertEquals(expected.url, chip.url);

      openWindowProxy.resetResolver('openUrl');
      chip.$.button.click();
      if (expected.expectedRoute) {
        assertEquals(
            expected.expectedRoute, Router.getInstance().getCurrentRoute());
        assertEquals(0, openWindowProxy.getCallCount('openUrl'));
      } else {
        assertEquals(expected.url, await openWindowProxy.whenCalled('openUrl'));
      }
    }
  });

  // <if expr="not is_chromeos">
  test('QuickActionChipsWhatsNewDisabled', async function() {
    homePage.remove();
    syncBrowserProxy.reset();
    defaultBrowserProxy.reset();
    loadTimeData.overrideValues({showWhatsNewChip: false});
    homePage = document.createElement('settings-home-page');
    document.body.appendChild(homePage);
    await syncBrowserProxy.whenCalled('getSyncStatus');
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    await microtasksFinished();

    const chips = homePage.shadowRoot.querySelectorAll('quick-action-chip');
    assertEquals(2, chips.length);
    assertEquals('chrome://settings/appearance', chips[0]!.url);
    assertEquals('chrome://password-manager/passwords', chips[1]!.url);
  });
  // </if>

  test('SyncAndGoogleServicesRowsVisibilityAndNavigation', async function() {
    assertFalse(isChildVisible(homePage, '#sync-setup'));
    assertTrue(isChildVisible(homePage, '#google-services'));
    assertFalse(isChildVisible(homePage, '#account-subpage-row'));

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
    assertFalse(isChildVisible(homePage, '#account-subpage-row'));

    const syncRow =
        homePage.shadowRoot.querySelector<CrLinkRowElement>('#sync-setup');
    assertTrue(!!syncRow);
    syncRow.click();
    await microtasksFinished();

    assertEquals(routes.SYNC, Router.getInstance().getCurrentRoute());
  });

  test('AccountRowVisibilityOrderAndNavigation', async function() {
    await simulateSyncStatus({
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    });
    assertFalse(isChildVisible(homePage, '#sync-setup'));
    assertTrue(isChildVisible(homePage, '#account-subpage-row'));
    assertTrue(isChildVisible(homePage, '#google-services'));

    const section = homePage.shadowRoot.querySelector('settings-section');
    const accountRow = homePage.shadowRoot.querySelector<CrLinkRowElement>(
        '#account-subpage-row');
    const googleServicesRow =
        homePage.shadowRoot.querySelector('#google-services');
    assertTrue(!!section);
    assertTrue(!!accountRow);
    assertTrue(!!googleServicesRow);
    const children = Array.from(section.children);
    assertTrue(
        children.indexOf(accountRow) < children.indexOf(googleServicesRow));
    // <if expr="not is_chromeos">
    const defaultBrowserRow =
        homePage.shadowRoot.querySelector('#defaultBrowserRow');
    assertTrue(!!defaultBrowserRow);
    assertTrue(
        children.indexOf(defaultBrowserRow) < children.indexOf(accountRow));
    // </if>

    accountRow.click();
    await microtasksFinished();
    assertEquals(routes.ACCOUNT, Router.getInstance().getCurrentRoute());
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
  test('DefaultBrowserRow', async function() {
    const section = homePage.shadowRoot.querySelector('settings-section');
    const defaultBrowserRow =
        homePage.shadowRoot.querySelector('#defaultBrowserRow');
    assertTrue(!!section);
    assertTrue(!!defaultBrowserRow);
    assertEquals(defaultBrowserRow, section.firstElementChild);

    assertTrue(isChildVisible(homePage, '#canBeDefaultBrowser'));
    const makeDefaultLabel =
        homePage.shadowRoot.querySelector('#makeDefaultLabel');
    const button =
        homePage.shadowRoot.querySelector<HTMLElement>('#setAsDefaultButton');
    assertTrue(!!makeDefaultLabel);
    assertTrue(!!button);
    assertEquals(
        loadTimeData.getString('defaultBrowserMakeDefault'),
        makeDefaultLabel.textContent.trim());
    button.click();
    assertFalse(await defaultBrowserProxy.whenCalled('setAsDefaultBrowser'));

    defaultBrowserProxy.resetResolver('setAsDefaultBrowser');
    webUIListenerCallback(
        'browser-default-state-changed', {...defaultBrowserInfo, canPin: true});
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('defaultBrowserMakeDefaultAndPin'),
        makeDefaultLabel.textContent.trim());
    button.click();
    assertTrue(await defaultBrowserProxy.whenCalled('setAsDefaultBrowser'));

    const states: Array<[Partial<DefaultBrowserInfo>, string]> = [
      [{isDefault: true}, '#isDefault'],
      [{canBeDefault: false}, '#isSecondaryInstall'],
      [{isDisabledByPolicy: true}, '#isUnknownError'],
      [{isUnknownError: true}, '#isUnknownError'],
    ];
    for (const [override, visibleId] of states) {
      webUIListenerCallback(
          'browser-default-state-changed',
          {...defaultBrowserInfo, ...override});
      await microtasksFinished();
      assertFalse(isChildVisible(homePage, '#canBeDefaultBrowser'));
      for (const id
               of ['#isDefault', '#isSecondaryInstall', '#isUnknownError']) {
        assertEquals(id === visibleId, isChildVisible(homePage, id));
      }
    }
  });

  test('RequestsDefaultBrowserStateOnlyOnHomeRoutes', async function() {
    homePage.remove();
    defaultBrowserProxy.reset();
    Router.getInstance().navigateTo(routes.GOOGLE_SERVICES);
    homePage = document.createElement('settings-home-page');
    document.body.appendChild(homePage);
    await microtasksFinished();
    assertEquals(
        0, defaultBrowserProxy.getCallCount('requestDefaultBrowserState'));

    Router.getInstance().navigateTo(routes.BASIC);
    await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
    assertEquals(
        1, defaultBrowserProxy.getCallCount('requestDefaultBrowserState'));

    Router.getInstance().navigateTo(routes.IMPORT_DATA);
    await microtasksFinished();
    assertEquals(
        1, defaultBrowserProxy.getCallCount('requestDefaultBrowserState'));
  });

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

  test('ManageProfileFocusConfigAndAssociatedControl', async function() {
    async function recreateHomePage(replaceManageProfileWithDialog: boolean) {
      loadTimeData.overrideValues({replaceManageProfileWithDialog});
      resetRouterForTesting();
      homePage.remove();
      profileInfoBrowserProxy.reset();
      syncBrowserProxy.reset();
      defaultBrowserProxy.reset();
      homePage = document.createElement('settings-home-page');
      document.body.appendChild(homePage);
      await profileInfoBrowserProxy.whenCalled('getProfileInfo');
      await syncBrowserProxy.whenCalled('getSyncStatus');
      await defaultBrowserProxy.whenCalled('requestDefaultBrowserState');
      await microtasksFinished();
    }

    await recreateHomePage(false);
    const profileHeader = homePage.shadowRoot.querySelector('profile-header');
    assertTrue(!!profileHeader);
    assertEquals(
        profileHeader.$.editButtonContainer,
        homePage.getAssociatedControlFor('manageProfile'));
    const manageProfilePath = routes.MANAGE_PROFILE.path;
    const focusHandler = homePage.getFocusConfig().get(manageProfilePath);
    assertTrue(typeof focusHandler === 'function');
    focusHandler();
    assertEquals(
        profileHeader.$.editButton, profileHeader.shadowRoot.activeElement);

    await recreateHomePage(true);
    assertFalse(!!routes.MANAGE_PROFILE);
    assertFalse(homePage.getFocusConfig().has(manageProfilePath));
  });
  // </if>
});
