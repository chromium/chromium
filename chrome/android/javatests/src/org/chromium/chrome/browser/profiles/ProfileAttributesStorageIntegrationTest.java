// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.signin.test.util.TestAccounts;

/** Tests {@link ProfileAttributesStorage} with native. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ProfileAttributesStorageIntegrationTest {
    @Rule(order = 0)
    public final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    @Rule(order = 1)
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private final CallbackHelper mAuthInfoChangedCallbackHelper = new CallbackHelper();
    private @Nullable String mAuthInfoChangedProfilePath;
    private final CallbackHelper mAvatarChangedCallbackHelper = new CallbackHelper();
    private @Nullable String mAvatarChangedProfilePath;
    private final ProfileAttributesStorage.Observer mObserver =
            new ProfileAttributesStorage.Observer() {
                @Override
                public void onProfileAuthInfoChanged(String profilePath) {
                    mAuthInfoChangedProfilePath = profilePath;
                    mAuthInfoChangedCallbackHelper.notifyCalled();
                }

                @Override
                public void onProfileAvatarChanged(String profilePath) {
                    mAvatarChangedProfilePath = profilePath;
                    mAvatarChangedCallbackHelper.notifyCalled();
                }
            };

    @Before
    public void setUp() {
        mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> ProfileAttributesStorage.get().addObserver(mObserver));
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> ProfileAttributesStorage.get().removeObserver(mObserver));
    }

    @Test
    @MediumTest
    public void testSigninAndSignoutUpdateGaiaId() throws Exception {
        int callCount = mAuthInfoChangedCallbackHelper.getCallCount();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        mAuthInfoChangedCallbackHelper.waitForCallback(callCount);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var entries = ProfileAttributesStorage.get().getAllProfilesAttributes();
                    assertEquals(1, entries.size());
                    assertEquals(TestAccounts.ACCOUNT1.getGaiaId(), entries.get(0).getGaiaId());
                    assertEquals(entries.get(0).getPath(), mAuthInfoChangedProfilePath);
                });

        callCount = mAuthInfoChangedCallbackHelper.getCallCount();
        mSigninTestRule.signOut();
        mAuthInfoChangedCallbackHelper.waitForCallback(callCount);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        assertTrue(
                                ProfileAttributesStorage.get()
                                        .getPrimaryAccountIdsForAllProfiles()
                                        .isEmpty()));
    }

    @Test
    @MediumTest
    public void testSigninAndSignoutUpdateAvatar() throws Exception {
        // Verify that signing in sets the profile avatar and notifies observers.
        int avatarCallCount = mAvatarChangedCallbackHelper.getCallCount();

        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        mAvatarChangedCallbackHelper.waitForCallback(avatarCallCount);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var entries = ProfileAttributesStorage.get().getAllProfilesAttributes();
                    assertEquals(1, entries.size());
                    assertEquals(entries.get(0).getPath(), mAvatarChangedProfilePath);
                    var summaries = ProfileAttributesStorage.get().getSummariesForAllProfiles();
                    assertEquals(1, summaries.size());
                    assertNotNull(summaries.get(0).getAvatar());
                });

        // Verify that signing out clears the profile avatar.
        int authCallCount = mAuthInfoChangedCallbackHelper.getCallCount();

        mSigninTestRule.signOut();
        mAuthInfoChangedCallbackHelper.waitForCallback(authCallCount);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var summaries = ProfileAttributesStorage.get().getSummariesForAllProfiles();
                    assertEquals(1, summaries.size());
                    assertNull(summaries.get(0).getAvatar());
                });
    }

    @Test
    @MediumTest
    public void testGetSummariesForAllProfiles() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var summaries = ProfileAttributesStorage.get().getSummariesForAllProfiles();
                    assertEquals(1, summaries.size());
                    Profile profile = mActivityTestRule.getProfile(/* incognito= */ false);
                    assertEquals(profile.getBaseName(), summaries.get(0).getBaseName());
                    assertEquals(
                            ProfileTokenUtils.encodeTokenBytes(
                                    new ProfileResolver().tokenizeToBytes(profile)),
                            summaries.get(0).getProfileToken());
                });
    }

    @Test
    @MediumTest
    public void testChooseNameForNewProfile() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    String name = ProfileAttributesStorage.get().chooseNameForNewProfile();
                    assertFalse(name.isEmpty());
                });
    }
}
