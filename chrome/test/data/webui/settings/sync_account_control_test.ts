// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://settings/settings.js';

import type {SettingsSyncAccountControlElement} from 'chrome://settings/settings.js';
import {PrefService, PrefsBrowserProxy, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isChildVisible, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

// <if expr="not is_chromeos">
import {loadTimeData} from 'chrome://settings/settings.js';
import type {CrActionMenuElement, StoredAccount} from 'chrome://settings/settings.js';
import {ChromeSigninAccessPoint, Router, routes} from 'chrome://settings/settings.js';
import {assertFalse} from 'chrome://webui-test/chai_assert.js';

// </if>
import {simulateStoredAccounts} from './sync_test_util.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';
// clang-format on


suite('SyncAccountControl', function() {
  let browserProxy: TestSyncBrowserProxy;
  let testElement: SettingsSyncAccountControlElement;

  setup(async function() {
    const prefsBrowserProxy = new TestPrefsBrowserProxy([
      {
        key: 'signin.allowed_on_next_startup',
        type: chrome.settingsPrivate.PrefType.BOOLEAN,
        value: true,
      },
    ]);
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    await PrefService.getInstance().whenInitialized();

    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('settings-sync-account-control');
    testElement.syncStatus = {
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'foo@foo.com',
      statusAction: StatusAction.NO_ACTION,
    };

    document.body.appendChild(testElement);

    await browserProxy.whenCalled('getStoredAccounts');
    await microtasksFinished();
    await simulateStoredAccounts([
      {
        fullName: 'fooName',
        givenName: 'foo',
        email: 'foo@foo.com',
      },
      {
        fullName: 'barName',
        givenName: 'bar',
        email: 'bar@bar.com',
      },
    ]);
  });

  teardown(function() {
    testElement.remove();
  });

  // <if expr="not is_chromeos">
  test('promo header is visible', async function() {
    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      signedInUsername: '',
      statusAction: StatusAction.NO_ACTION,
    };
    testElement.promoLabelWithNoAccount = testElement.promoLabelWithAccount =
        'title';
    await simulateStoredAccounts([]);
    assertTrue(isChildVisible(testElement, '#promo-header'));
  });

  test('not signed in and no stored accounts', async function() {
    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      signedInUsername: '',
      statusAction: StatusAction.NO_ACTION,
    };
    await simulateStoredAccounts([]);

    assertTrue(isChildVisible(testElement, '#promo-header'));
    assertFalse(isChildVisible(testElement, '#avatar-row'));

    // Chrome OS does not use the account switch menu.
    assertFalse(isChildVisible(testElement, '#menu'));

    assertTrue(isChildVisible(testElement, '#signIn'));

    testElement.$.signIn.click();

    return browserProxy.whenCalled('startSignIn');
  });

  test('not signed in but has stored accounts', async function() {
    loadTimeData.overrideValues({isSecondaryUser: true});
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SIGNED_OUT,
      signedInUsername: '',
      statusAction: StatusAction.NO_ACTION,
      hasError: false,
      disabled: false,
    };
    await simulateStoredAccounts([
      {
        fullName: 'fooName',
        givenName: 'foo',
        email: 'foo@foo.com',
      },
      {
        fullName: 'barName',
        givenName: 'bar',
        email: 'bar@bar.com',
      },
    ]);

    const userInfo =
        testElement.shadowRoot.querySelector<HTMLElement>('#user-info')!;

    // Avatar row shows the right account.
    assertTrue(isChildVisible(testElement, '#promo-header'));
    assertTrue(isChildVisible(testElement, '#avatar-row'));
    assertTrue(userInfo.textContent.includes('fooName'));
    assertTrue(userInfo.textContent.includes('foo@foo.com'));
    assertFalse(userInfo.textContent.includes('barName'));
    assertFalse(userInfo.textContent.includes('bar@bar.com'));

    // Menu contains the right items.
    assertTrue(!!testElement.shadowRoot.querySelector('#menu'));
    assertFalse(
        testElement.shadowRoot.querySelector<CrActionMenuElement>(
                                  '#menu')!.open);
    const items =
        testElement.shadowRoot.querySelectorAll<HTMLElement>('.dropdown-item');
    assertEquals(3, items.length);
    assertTrue(items[0]!.textContent.includes('foo@foo.com'));
    assertTrue(items[1]!.textContent.includes('bar@bar.com'));
    assertEquals(items[2]!.id, 'sign-in-item');

    // Switching selected account will update UI with the right name and
    // email.
    items[1]!.click();
    await microtasksFinished();
    assertFalse(userInfo.textContent.includes('fooName'));
    assertFalse(userInfo.textContent.includes('foo@foo.com'));
    assertTrue(userInfo.textContent.includes('barName'));
    assertTrue(userInfo.textContent.includes('bar@bar.com'));

    // Tapping the last menu item will initiate sign-in.
    items[2]!.click();
    await browserProxy.whenCalled('startSignIn');
  });

  test(
      'Updated UI shown when sync off', async function() {
        testElement.syncStatus = {
          signedInState: SignedInState.SIGNED_IN,
          statusAction: StatusAction.NO_ACTION,
        };

        await microtasksFinished();

        assertFalse(isChildVisible(testElement, '#dropdown-arrow'));
        assertTrue(isChildVisible(testElement, '#signout-button'));
      });

  test('recordSigninOffered called when promo shown', async function() {
    Router.getInstance().navigateTo(routes.PEOPLE);
    testElement.accessPoint = ChromeSigninAccessPoint.SETTINGS;
    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      signedInUsername: '',
      statusAction: StatusAction.NO_ACTION,
    };
    await simulateStoredAccounts([]);
    const accessPoint = await browserProxy.whenCalled('recordSigninOffered');
    assertEquals(ChromeSigninAccessPoint.SETTINGS, accessPoint);
  });

  test('Signout buttons not available to managed accounts', async function() {
    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
      domain: 'domain',
    };

    await microtasksFinished();

    assertFalse(isChildVisible(testElement, '#signout-button'));
    assertFalse(isChildVisible(testElement, '#remove-account-button'));

    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_IN_PAUSED,
      statusAction: StatusAction.NO_ACTION,
      domain: 'domain',
    };
    await microtasksFinished();
    assertFalse(isChildVisible(testElement, '#signout-button'));
    assertFalse(isChildVisible(testElement, '#remove-account-button'));
  });

  test('managedUser, Sync off, turn sync off enabled', async function() {
    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      disabled: false,
      hasError: false,
      domain: 'domain',
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();
    // Menu is hidden.
    assertFalse(!!testElement.shadowRoot.querySelector('#menu'));
    assertFalse(isChildVisible(testElement, '#dropdown-arrow'));
  });

  test('signed in, no error', async function() {
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      statusAction: StatusAction.NO_ACTION,
      hasError: false,
      hasUnrecoverableError: false,
      disabled: false,
    };
    await microtasksFinished();

    assertTrue(isChildVisible(testElement, '#avatar-row'));
    assertFalse(isChildVisible(testElement, '#promo-header'));
    assertFalse(
        testElement.shadowRoot
            .querySelector<HTMLElement>('#sync-icon-container')!.hidden);

    assertFalse(isChildVisible(testElement, 'cr-icon-button'));
    assertFalse(!!testElement.shadowRoot.querySelector('#menu'));
    assertFalse(isChildVisible(testElement, '#dropdown-arrow'));

    const userInfo =
        testElement.shadowRoot.querySelector<HTMLElement>('#user-info')!;
    assertTrue(userInfo.textContent.includes('barName'));
    assertTrue(userInfo.textContent.includes('bar@bar.com'));
    assertFalse(userInfo.textContent.includes('fooName'));
    assertFalse(userInfo.textContent.includes('foo@foo.com'));

    assertTrue(isChildVisible(testElement, '#turn-off'));
    assertFalse(isChildVisible(testElement, '#sync-error-button'));

    testElement.shadowRoot.querySelector<HTMLElement>(
                              '#avatar-row #turn-off')!.click();
    await microtasksFinished();

    assertEquals(
        Router.getInstance().getCurrentRoute(),
        Router.getInstance().getRoutes().SIGN_OUT);
  });

  test(
      'signed in, has error', async function() {
        testElement.syncStatus = {
          firstSetupInProgress: false,
          signedInState: SignedInState.SYNCING,
          hasError: true,
          hasUnrecoverableError: false,
          statusAction: StatusAction.CONFIRM_SYNC_SETTINGS,
          statusText: 'error text',
          disabled: false,
        };
        await microtasksFinished();
        const userInfo = testElement.shadowRoot.querySelector('#user-info')!;

        assertTrue(testElement.shadowRoot
                       .querySelector<HTMLElement>('#sync-icon-container')!
                       .classList.contains('sync-problem'));
        assertTrue(!!testElement.shadowRoot.querySelector(
            '[icon="settings:sync-problem"]'));
        const displayedText =
            userInfo.querySelector<HTMLElement>(
                        'div:not([hidden])')!.textContent;
        assertTrue(displayedText.includes('fooName'));
        assertTrue(isChildVisible(testElement, '#sync-error-button'));
        assertTrue(isChildVisible(testElement, '#turn-off'));
        assertFalse(isVisible(testElement.shadowRoot.querySelector('#banner')));
      });
  // </if>

  test(
      'signed in, has passphrase error', async function() {
        testElement.syncStatus = {
          firstSetupInProgress: false,
          signedInState: SignedInState.SIGNED_IN,
          hasError: true,
          statusAction: StatusAction.ENTER_PASSPHRASE,
          statusText: 'error text',
          disabled: false,
        };
        await microtasksFinished();

        // <if expr="not is_chromeos">
        assertTrue(testElement.shadowRoot
                       .querySelector<HTMLElement>('#sync-icon-container')!
                       .classList.contains('sync-problem'));
        assertTrue(!!testElement.shadowRoot.querySelector(
            '[icon="settings:sync-problem"]'));
        // </if>
        assertTrue(isChildVisible(testElement, '#sync-error-button'));
        // <if expr="not is_chromeos">
        assertTrue(isChildVisible(testElement, '#turn-off'));
        assertFalse(isVisible(testElement.shadowRoot.querySelector('#banner')));
        // </if>
      });

  test('signed in, has bookmark limit exceeded error', async function() {
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SIGNED_IN,
      hasError: true,
      statusAction: StatusAction.SHOW_BOOKMARKS_LIMIT_HELP_ARTICLE,
      statusText: 'bookmarks limit exceeded',
      disabled: false,
    };
    await microtasksFinished();

    assertTrue(isChildVisible(testElement, '#sync-error-button'));

    testElement.shadowRoot.querySelector<HTMLElement>(
                              '#sync-error-button')!.click();
    await browserProxy.whenCalled('showBookmarkLimitExceededHelp');
  });

  async function assertPasskeysLockedError(signedInState: SignedInState) {
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState,
      ...(signedInState === SignedInState.SYNCING ?
              {signedInUsername: 'foo@foo.com'} :
              {}),
      hasError: true,
      hasPasswordsOnlyError: false,
      statusAction: StatusAction.UNLOCK_PASSKEYS,
      statusText:
          'To use and save passkeys in your Google Account, verify it\'s you',
      statusActionText: 'Verify it\'s you',
      secondaryButtonActionText: 'Remove account',
      disabled: false,
    };
    await microtasksFinished();

    const userInfo = testElement.shadowRoot.querySelector('#user-info');
    assertTrue(!!userInfo);
    const visibleDivs =
        Array.from(userInfo.querySelectorAll<HTMLElement>('div:not([hidden])'))
            .map(el => el.textContent.trim());
    assertTrue(visibleDivs.includes('fooName'));
    assertTrue(visibleDivs.includes(
        'To use and save passkeys in your Google Account, verify it\'s you'));

    const errorButton =
        testElement.shadowRoot.querySelector<HTMLElement>('#sync-error-button');
    assertTrue(!!errorButton);
    assertTrue(isVisible(errorButton));
    assertEquals('Verify it\'s you', errorButton.textContent.trim());

    // <if expr="not is_chromeos">
    if (signedInState === SignedInState.SYNCING) {
      const syncIconContainer =
          testElement.shadowRoot.querySelector<HTMLElement>(
              '#sync-icon-container');
      assertTrue(!!syncIconContainer);
      assertTrue(syncIconContainer.classList.contains('sync-problem'));
    } else {
      assertFalse(isChildVisible(testElement, '#signout-button'));
    }
    const turnOffButton =
        testElement.shadowRoot.querySelector<HTMLElement>('#turn-off');
    assertTrue(!!turnOffButton);
    assertTrue(isVisible(turnOffButton));
    assertEquals('Remove account', turnOffButton.textContent.trim());
    assertFalse(isVisible(testElement.shadowRoot.querySelector('#banner')));
    // </if>

    errorButton.click();
    await browserProxy.whenCalled('startPasskeyUnlock');
  }

  test('signed in, has passkeys locked error', function() {
    return assertPasskeysLockedError(SignedInState.SIGNED_IN);
  });

  test('syncing, has passkeys locked error', function() {
    return assertPasskeysLockedError(SignedInState.SYNCING);
  });

  test(
      'sync off has passphrase error, clicking error button triggers dialog',
      async function() {
        testElement.syncStatus = {
          firstSetupInProgress: false,
          signedInState: SignedInState.SIGNED_IN,
          hasError: true,
          statusAction: StatusAction.ENTER_PASSPHRASE,
        };
        await microtasksFinished();

        assertTrue(isChildVisible(testElement, '#sync-error-button'));
        testElement.shadowRoot.querySelector<HTMLElement>(
                                  '#sync-error-button')!.click();
        await browserProxy.whenCalled('showSyncPassphraseDialog');
      });

  // <if expr="not is_chromeos">
  test(
      'user in sync paused state', async function() {
        testElement.syncStatus = {
          firstSetupInProgress: false,
          signedInState: SignedInState.SYNCING,
          signedInUsername: 'bar@bar.com',
          hasError: true,
          hasUnrecoverableError: false,
          statusAction: StatusAction.REAUTHENTICATE,
          disabled: false,
        };
        await microtasksFinished();

        const userInfo = testElement.shadowRoot.querySelector('#user-info')!;
        const displayedText =
            userInfo.querySelector<HTMLElement>(
                        'div:not([hidden])')!.textContent;

        assertTrue(
            testElement.shadowRoot
                .querySelector<HTMLElement>(
                    '#sync-icon-container')!.classList.contains('sync-paused'));
        assertTrue(!!testElement.shadowRoot.querySelector(
            '[icon=\'settings:sync-disabled\']'));
        assertFalse(displayedText.includes('barName'));
        assertFalse(displayedText.includes('fooName'));
        assertTrue(displayedText.includes('Sync is paused'));
        // The sync error button is shown to resolve the error.
        assertTrue(isChildVisible(testElement, '#sync-error-button'));
      });


  test('signed in, setup in progress', async function() {
    testElement.syncStatus = {
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      statusAction: StatusAction.NO_ACTION,
      statusText: 'Setup in progress...',
      firstSetupInProgress: true,
      hasError: false,
      hasUnrecoverableError: false,
      disabled: false,
    };
    await microtasksFinished();
    const userInfo = testElement.shadowRoot.querySelector('#user-info')!;
    const setupButtons = testElement.shadowRoot.querySelector('#setup-buttons');

    assertTrue(userInfo.textContent.includes('barName'));
    assertTrue(userInfo.textContent.includes('Setup in progress...'));
    assertTrue(isVisible(setupButtons));
  });

  test('signed in, setup in progress with error', async function() {
    testElement.embeddedInSubpage = true;

    testElement.syncStatus = {
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      statusAction: StatusAction.REAUTHENTICATE,
      statusText: 'Sign in again',
      firstSetupInProgress: true,
      hasError: true,
      hasUnrecoverableError: false,
      disabled: false,
    };
    await microtasksFinished();
    const userInfo = testElement.shadowRoot.querySelector('#user-info')!;
    const setupButtons = testElement.shadowRoot.querySelector('#setup-buttons');

    assertTrue(userInfo.textContent.includes('Sign in again'));
    assertTrue(isVisible(setupButtons));

    // Other buttons are not shown, https://crbug.com/405980868
    assertFalse(isChildVisible(testElement, '#turn-off'));
    assertFalse(isChildVisible(testElement, '#sync-error-button'));
    assertFalse(isChildVisible(testElement, '#signin-paused-buttons'));
    assertFalse(isChildVisible(testElement, '#signout-button'));
    assertFalse(isChildVisible(testElement, '#account-aware'));
  });

  test('embedded in another page', async function() {
    testElement.embeddedInSubpage = true;

    // Force promo reset
    const sync_state = SignedInState.SIGNED_OUT;
    const opposite_syncing = SignedInState.SYNCING;

    testElement.syncStatus = {
      signedInState: opposite_syncing,
      statusAction: StatusAction.NO_ACTION,
    };
    testElement.syncStatus = {
      signedInState: sync_state,
      statusAction: StatusAction.NO_ACTION,
    };
    await microtasksFinished();

    const banner = testElement.shadowRoot.querySelector('#banner');
    assertTrue(isVisible(banner));

    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      statusAction: StatusAction.NO_ACTION,
      hasError: false,
      hasUnrecoverableError: false,
      disabled: false,
    };
    await microtasksFinished();

    assertTrue(isChildVisible(testElement, '#turn-off'));
    assertFalse(isChildVisible(testElement, '#sync-error-button'));

    testElement.embeddedInSubpage = true;
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      hasError: true,
      hasUnrecoverableError: false,
      statusAction: StatusAction.REAUTHENTICATE,
      disabled: false,
    };
    await microtasksFinished();
    assertTrue(isChildVisible(testElement, '#turn-off'));
    assertTrue(isChildVisible(testElement, '#sync-error-button'));

    testElement.embeddedInSubpage = true;
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      hasError: true,
      hasUnrecoverableError: true,
      statusAction: StatusAction.REAUTHENTICATE,
      disabled: false,
    };
    await microtasksFinished();
    assertTrue(isChildVisible(testElement, '#turn-off'));
    assertTrue(isChildVisible(testElement, '#sync-error-button'));

    testElement.embeddedInSubpage = true;
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      hasError: true,
      hasUnrecoverableError: false,
      statusAction: StatusAction.ENTER_PASSPHRASE,
      disabled: false,
    };
    await microtasksFinished();
    assertTrue(isChildVisible(testElement, '#turn-off'));
    // Don't show passphrase error button on embedded page.
    assertFalse(isChildVisible(testElement, '#sync-error-button'));

    testElement.embeddedInSubpage = true;
    testElement.syncStatus = {
      firstSetupInProgress: false,
      signedInState: SignedInState.SYNCING,
      signedInUsername: 'bar@bar.com',
      hasError: true,
      hasUnrecoverableError: true,
      statusAction: StatusAction.NO_ACTION,
      disabled: false,
    };
    await microtasksFinished();
    assertTrue(isChildVisible(testElement, '#turn-off'));
    assertFalse(isChildVisible(testElement, '#sync-error-button'));
  });

  test('signinButtonDisabled', async function() {
    // Ensure that the sync button is disabled when signin is disabled.
    assertFalse(testElement.$.signIn.disabled);
    PrefService.getInstance().setPrefValue(
        'signin.allowed_on_next_startup', false);
    await microtasksFinished();
    assertTrue(testElement.$.signIn.disabled);
  });

  test('signinPaused effects', async function() {
    const signedInAccount: StoredAccount = {
      fullName: 'fooName',
      givenName: 'foo',
      email: 'foo@foo.com',
      isPrimaryAccount: true,
    };
    // Set primary account.
    await simulateStoredAccounts([signedInAccount]);

    // Signed in but not syncing.
    testElement.syncStatus = {
      statusAction: StatusAction.NO_ACTION,
      signedInState: SignedInState.SIGNED_IN,
    };
    await microtasksFinished();

    assertTrue(isChildVisible(testElement, '#avatar-row'));
    const userInfo =
        testElement.shadowRoot.querySelector<HTMLElement>('#user-info')!;
    const secondaryContentSignedIn = userInfo.children[1]!.textContent;
    assertEquals(secondaryContentSignedIn.trim(), signedInAccount.email);
    assertFalse(isChildVisible(testElement, '#signin-paused-buttons'));
    assertFalse(isChildVisible(testElement, '#dropdown-arrow'));

    // Set Signed in Paused state.
    testElement.syncStatus = {
      statusAction: StatusAction.NO_ACTION,
      signedInState: SignedInState.SIGNED_IN_PAUSED,
    };
    await microtasksFinished();

    assertTrue(isChildVisible(testElement, '#avatar-row'));
    const secondaryContentSigninPaused = userInfo.children[1]!.textContent;
    assertEquals(secondaryContentSignedIn, secondaryContentSigninPaused);
    assertEquals(secondaryContentSigninPaused.trim(), signedInAccount.email);
    assertTrue(isChildVisible(testElement, '#signin-paused-buttons'));
    assertTrue(isChildVisible(testElement, '#remove-account-button'));
    assertFalse(isChildVisible(testElement, '#dropdown-arrow'));
  });

  test(
      'signed out with account awareness', async function() {
        testElement.syncStatus = {
          firstSetupInProgress: false,
          signedInState: SignedInState.WEB_ONLY_SIGNED_IN,
          signedInUsername: 'foo@foo.com',
          hasError: false,
          hasUnrecoverableError: false,
          statusAction: StatusAction.REAUTHENTICATE,
          disabled: false,
        };
        await microtasksFinished();

        assertTrue(isVisible(testElement.shadowRoot.querySelector('#banner')));
        assertTrue(isChildVisible(testElement, '#dropdown-arrow'));

        const continueAsButton =
            testElement.shadowRoot.querySelector<HTMLElement>('#account-aware')!
            ;
        assertFalse(continueAsButton.hidden);
        continueAsButton.click();

        const [email, isDefaultPromoAccount] =
            await browserProxy.whenCalled('startSyncingWithEmail');

        assertEquals(email, 'foo@foo.com');
        assertEquals(isDefaultPromoAccount, true);
      });


  test(
      'sync off has passphrase error', async function() {
        testElement.syncStatus = {
          firstSetupInProgress: false,
          signedInState: SignedInState.SIGNED_IN,
          signedInUsername: 'foo@foo.com',
          hasError: true,
          statusAction: StatusAction.ENTER_PASSPHRASE,
        };
        await microtasksFinished();

        assertTrue(isChildVisible(testElement, '#sync-error-button'));
        const signOut =
            testElement.shadowRoot.querySelector<HTMLElement>('#turn-off')!;
        assertFalse(signOut.hidden);
        signOut.click();
        const deleteProfile = await browserProxy.whenCalled('signOut');
        assertFalse(deleteProfile);
      });
  // </if>
});

// <if expr="not is_chromeos">
suite('SyncAccountControlHideBanner', function() {
  let browserProxy: TestSyncBrowserProxy;
  let testElement: SettingsSyncAccountControlElement;

  setup(async function() {
    const prefsBrowserProxy = new TestPrefsBrowserProxy([
      {
        key: 'signin.allowed_on_next_startup',
        type: chrome.settingsPrivate.PrefType.BOOLEAN,
        value: true,
      },
    ]);
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    await PrefService.getInstance().whenInitialized();

    browserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = Object.assign(
        document.createElement('settings-sync-account-control'),
        {hideBanner: true});

    testElement.syncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    };

    document.body.appendChild(testElement);

    await browserProxy.whenCalled('getStoredAccounts');
    await microtasksFinished();
    await simulateStoredAccounts([]);
  });

  teardown(function() {
    testElement.remove();
  });

  test('hide banner', function() {
    assertFalse(isVisible(testElement.shadowRoot.querySelector('#banner')));
  });
});
// </if>
