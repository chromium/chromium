// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {ProfileHeaderElement, ProfileInfo} from 'chrome://settings/settings.js';
import {ProfileInfoBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestProfileInfoBrowserProxy} from './test_profile_info_browser_proxy.js';

suite('ProfileHeader', function() {
  let profileHeader: ProfileHeaderElement;
  let profileInfoBrowserProxy: TestProfileInfoBrowserProxy;
  let profileInfoResolver: PromiseResolver<ProfileInfo>;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    profileInfoBrowserProxy = new TestProfileInfoBrowserProxy();
    profileInfoResolver = new PromiseResolver<ProfileInfo>();
    profileInfoBrowserProxy.getProfileInfo = () => profileInfoResolver.promise;
    ProfileInfoBrowserProxyImpl.setInstance(profileInfoBrowserProxy);

    profileHeader = document.createElement('profile-header');
    document.body.appendChild(profileHeader);
    return microtasksFinished();
  });

  test('RendersProfileInfo', async function() {
    assertFalse(isVisible(profileHeader.$.avatar));
    assertFalse(profileHeader.$.avatar.hasAttribute('src'));
    assertFalse(isVisible(profileHeader.$.name));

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
});
