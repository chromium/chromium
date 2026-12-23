// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {ProfileHeaderElement, ProfileInfo} from 'chrome://settings/settings.js';
import {loadTimeData, ProfileInfoBrowserProxyImpl, SignedInState, StatusAction, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
// <if expr="is_chromeos">
import {AccountManagerBrowserProxyImpl} from 'chrome://settings/settings.js';
// </if>
// <if expr="not is_chromeos">
import {resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
// </if>
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

// <if expr="is_chromeos">
import {TestAccountManagerBrowserProxy} from './test_account_manager_browser_proxy.js';
// </if>
import {TestProfileInfoBrowserProxy} from './test_profile_info_browser_proxy.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';
// clang-format on

suite('ProfileHeader', function() {
  // <if expr="is_chromeos">
  const initialIsAccountManagerEnabled =
      loadTimeData.getBoolean('isAccountManagerEnabled');
  // </if>
  // <if expr="not is_chromeos">
  const initialReplaceManageProfileWithDialog =
      loadTimeData.getBoolean('replaceManageProfileWithDialog');
  // </if>
  let profileHeader: ProfileHeaderElement;
  let profileInfoBrowserProxy: TestProfileInfoBrowserProxy;
  let profileInfoResolver: PromiseResolver<ProfileInfo>;
  let syncBrowserProxy: TestSyncBrowserProxy;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // <if expr="is_chromeos">
    loadTimeData.overrideValues({isAccountManagerEnabled: false});
    // </if>
    // <if expr="not is_chromeos">
    resetRouterForTesting();
    // </if>

    profileInfoBrowserProxy = new TestProfileInfoBrowserProxy();
    profileInfoResolver = new PromiseResolver<ProfileInfo>();
    profileInfoBrowserProxy.getProfileInfo = () => profileInfoResolver.promise;
    ProfileInfoBrowserProxyImpl.setInstance(profileInfoBrowserProxy);

    syncBrowserProxy = new TestSyncBrowserProxy();
    syncBrowserProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    };
    SyncBrowserProxyImpl.setInstance(syncBrowserProxy);

    profileHeader = document.createElement('profile-header');
    document.body.appendChild(profileHeader);

    await syncBrowserProxy.whenCalled('getSyncStatus');
    await microtasksFinished();
  });

  teardown(function() {
    // <if expr="is_chromeos">
    loadTimeData.overrideValues({
      isAccountManagerEnabled: initialIsAccountManagerEnabled,
    });
    // </if>
    // <if expr="not is_chromeos">
    loadTimeData.overrideValues({
      replaceManageProfileWithDialog: initialReplaceManageProfileWithDialog,
    });
    resetRouterForTesting();
    // </if>
  });

  test('RendersProfileInfoAndUpdates', async function() {
    assertFalse(isVisible(profileHeader.$.avatar));
    assertFalse(profileHeader.$.avatar.hasAttribute('src'));
    assertFalse(isVisible(profileHeader.$.name));
    assertTrue(
        profileHeader.shadowRoot.querySelector<HTMLElement>('#accountInfo')!
            .getBoundingClientRect()
            .height >= 45);
    assertFalse(!!profileHeader.shadowRoot.querySelector('#email'));

    profileInfoResolver.resolve(profileInfoBrowserProxy.fakeProfileInfo);
    await microtasksFinished();

    assertTrue(isVisible(profileHeader.$.avatar));
    assertTrue(isVisible(profileHeader.$.name));
    assertEquals(
        profileInfoBrowserProxy.fakeProfileInfo.name,
        profileHeader.$.name.textContent.trim());
    assertEquals(
        profileInfoBrowserProxy.fakeProfileInfo.iconUrl,
        profileHeader.$.avatar.getAttribute('src'));
    const background =
        profileHeader.shadowRoot.querySelector<HTMLElement>('#background');
    assertTrue(!!background);
    const backgroundImg = background.querySelector('img');
    assertTrue(!!backgroundImg);
    if (!backgroundImg.complete) {
      await eventToPromise('load', backgroundImg);
    }
    assertTrue(isVisible(background));
    assertEquals(
        './images/profile_header_background.svg',
        backgroundImg.getAttribute('src'));
    assertEquals(
        './images/profile_header_background_dark.svg',
        background
            .querySelector('source[media="(prefers-color-scheme: dark)"]')
            ?.getAttribute('srcset'));

    const updatedIconUrl = 'data:image/gif;base64,' +
        'R0lGODdhAQABAPAAAP8AAAAAACwAAAAAAQABAAACAkQBADs=';
    assertNotEquals(
        updatedIconUrl, profileInfoBrowserProxy.fakeProfileInfo.iconUrl);
    webUIListenerCallback(
        'profile-info-changed',
        {name: 'Camille Walsh', iconUrl: updatedIconUrl});
    await microtasksFinished();

    assertEquals('Camille Walsh', profileHeader.$.name.textContent.trim());
    assertEquals(updatedIconUrl, profileHeader.$.avatar.getAttribute('src'));

    webUIListenerCallback('profile-info-changed', {name: '', iconUrl: ''});
    await microtasksFinished();

    assertFalse(isVisible(profileHeader.$.name));
    assertEquals('', profileHeader.$.name.textContent.trim());
    assertTrue(isVisible(profileHeader.$.avatar));
    assertEquals(
        'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE',
        profileHeader.$.avatar.getAttribute('src'));
  });

  test('RendersPlaceholderWhenEmpty', async function() {
    profileInfoResolver.resolve({name: '', iconUrl: ''});
    await microtasksFinished();

    assertTrue(isVisible(profileHeader.$.avatar));
    assertFalse(isVisible(profileHeader.$.name));
    assertEquals('', profileHeader.$.name.textContent.trim());
    assertEquals(
        'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE',
        profileHeader.$.avatar.getAttribute('src'));
  });

  test('RendersEmailWhenSignedIn', async function() {
    webUIListenerCallback('sync-status-changed', {
      signedInState: SignedInState.SIGNED_IN,
      signedInUsername: 'camille.c.walsh@gmail.com',
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();

    const emailEl =
        profileHeader.shadowRoot.querySelector<HTMLElement>('#email');
    assertTrue(!!emailEl);
    assertTrue(isVisible(emailEl));
    assertEquals('camille.c.walsh@gmail.com', emailEl.textContent.trim());

    webUIListenerCallback('sync-status-changed', {
      signedInState: SignedInState.SIGNED_OUT,
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();
    assertFalse(!!profileHeader.shadowRoot.querySelector('#email'));

    for (const signedInState
             of [SignedInState.SYNCING, SignedInState.SIGNED_IN_PAUSED]) {
      webUIListenerCallback('sync-status-changed', {
        signedInState,
        signedInUsername: 'camille.c.walsh@gmail.com',
        statusAction: StatusAction.NO_ACTION,
      });
      await microtasksFinished();
      const activeEmailEl =
          profileHeader.shadowRoot.querySelector<HTMLElement>('#email');
      assertTrue(!!activeEmailEl);
      assertEquals(
          'camille.c.walsh@gmail.com', activeEmailEl.textContent.trim());
    }

    webUIListenerCallback('sync-status-changed', {
      signedInState: SignedInState.WEB_ONLY_SIGNED_IN,
      signedInUsername: 'webonly@example.com',
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();
    assertFalse(!!profileHeader.shadowRoot.querySelector('#email'));

    webUIListenerCallback('sync-status-changed', {
      signedInUsername: 'undefined@example.com',
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();
    assertFalse(!!profileHeader.shadowRoot.querySelector('#email'));

    webUIListenerCallback('sync-status-changed', {
      signedInState: SignedInState.SIGNED_IN,
      signedInUsername: '',
      statusAction: StatusAction.NO_ACTION,
    });
    await microtasksFinished();
    assertFalse(!!profileHeader.shadowRoot.querySelector('#email'));
  });

  // <if expr="not is_chromeos">
  test('EditProfileButtonOpensDialog', async function() {
    loadTimeData.overrideValues({replaceManageProfileWithDialog: true});
    assertTrue(isVisible(profileHeader.$.editButton));

    profileHeader.$.editButton.click();
    await profileInfoBrowserProxy.whenCalled('openEditProfile');
  });

  test('EditProfileButtonNavigatesWhenDialogDisabled', async function() {
    loadTimeData.overrideValues({replaceManageProfileWithDialog: false});
    resetRouterForTesting();

    profileHeader.$.editButton.click();
    await microtasksFinished();

    assertEquals(0, profileInfoBrowserProxy.getCallCount('openEditProfile'));
    assertEquals(routes.MANAGE_PROFILE, Router.getInstance().getCurrentRoute());
  });
  // </if>

  // <if expr="is_chromeos">
  test('RendersChromeOsAccountManagerInfo', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({isAccountManagerEnabled: true});
    const freshProfileInfoProxy = new TestProfileInfoBrowserProxy();
    ProfileInfoBrowserProxyImpl.setInstance(freshProfileInfoProxy);
    const freshSyncProxy = new TestSyncBrowserProxy();
    freshSyncProxy.testSyncStatus = {
      signedInState: SignedInState.SIGNED_IN,
      statusAction: StatusAction.NO_ACTION,
    };
    SyncBrowserProxyImpl.setInstance(freshSyncProxy);
    const accountManagerBrowserProxy = new TestAccountManagerBrowserProxy();
    AccountManagerBrowserProxyImpl.setInstance(accountManagerBrowserProxy);

    const header = document.createElement('profile-header');
    document.body.appendChild(header);
    await accountManagerBrowserProxy.whenCalled('getAccounts');
    await freshSyncProxy.whenCalled('getSyncStatus');
    await microtasksFinished();

    assertEquals(0, freshProfileInfoProxy.getCallCount('getProfileInfo'));
    assertTrue(isVisible(header.$.avatar));
    assertTrue(isVisible(header.$.name));
    assertEquals('Primary Account', header.$.name.textContent.trim());
    assertEquals(
        'data:image/png;base64,primaryAccountPicData',
        header.$.avatar.getAttribute('src'));

    // Profile info updates should be ignored when Account Manager is enabled.
    webUIListenerCallback('profile-info-changed', {
      name: 'Ignored Profile',
      iconUrl: 'chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE',
    });
    await microtasksFinished();
    assertEquals('Primary Account', header.$.name.textContent.trim());
    assertEquals(
        'data:image/png;base64,primaryAccountPicData',
        header.$.avatar.getAttribute('src'));
    let emailEl = header.shadowRoot.querySelector<HTMLElement>('#email');
    assertTrue(!!emailEl);
    assertEquals('primary@example.com', emailEl.textContent.trim());

    accountManagerBrowserProxy.resetResolver('getAccounts');
    accountManagerBrowserProxy.setAccounts([{
      id: '456',
      accountType: 1,
      isDeviceAccount: true,
      isSignedIn: true,
      unmigrated: false,
      fullName: 'Updated Account',
      email: 'updated@example.com',
      pic: 'data:image/png;base64,updatedAccountPicData',
    }]);
    webUIListenerCallback('accounts-changed');
    await accountManagerBrowserProxy.whenCalled('getAccounts');
    await microtasksFinished();

    assertEquals('Updated Account', header.$.name.textContent.trim());
    assertEquals(
        'data:image/png;base64,updatedAccountPicData',
        header.$.avatar.getAttribute('src'));
    emailEl = header.shadowRoot.querySelector<HTMLElement>('#email');
    assertTrue(!!emailEl);
    assertEquals('updated@example.com', emailEl.textContent.trim());
  });

  test('HandlesEmptyChromeOsAccounts', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({isAccountManagerEnabled: true});
    const accountManagerBrowserProxy = new TestAccountManagerBrowserProxy();
    accountManagerBrowserProxy.setAccounts([]);
    AccountManagerBrowserProxyImpl.setInstance(accountManagerBrowserProxy);

    const header = document.createElement('profile-header');
    document.body.appendChild(header);
    await accountManagerBrowserProxy.whenCalled('getAccounts');
    await microtasksFinished();

    assertFalse(isVisible(header.$.avatar));
    assertFalse(header.$.avatar.hasAttribute('src'));
    assertFalse(isVisible(header.$.name));

    accountManagerBrowserProxy.resetResolver('getAccounts');
    accountManagerBrowserProxy.setAccounts([{
      id: '123',
      accountType: 1,
      isDeviceAccount: true,
      isSignedIn: true,
      unmigrated: false,
      fullName: 'Loaded Account',
      email: 'loaded@example.com',
      pic: 'data:image/png;base64,loadedAccountPicData',
    }]);
    webUIListenerCallback('accounts-changed');
    await accountManagerBrowserProxy.whenCalled('getAccounts');
    await microtasksFinished();

    assertTrue(isVisible(header.$.avatar));
    assertTrue(isVisible(header.$.name));
    assertEquals('Loaded Account', header.$.name.textContent.trim());
    assertEquals(
        'data:image/png;base64,loadedAccountPicData',
        header.$.avatar.getAttribute('src'));
  });

  test('ConvertsChromeOsPngProfileInfo', async function() {
    profileInfoResolver.resolve(profileInfoBrowserProxy.fakeProfileInfo);
    await microtasksFinished();

    const pngIconUrl = 'data:image/png;base64,' +
        'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAE' +
        'hQGAhKmMIQAAAABJRU5ErkJggg==';
    webUIListenerCallback(
        'profile-info-changed', {name: 'ChromeOS User', iconUrl: pngIconUrl});
    await microtasksFinished();

    assertEquals('ChromeOS User', profileHeader.$.name.textContent.trim());
    const renderedSrc = profileHeader.$.avatar.getAttribute('src') || '';
    assertTrue(renderedSrc.startsWith('data:image/png;base64,'));
    assertNotEquals(pngIconUrl, renderedSrc);
  });
  // </if>
});
