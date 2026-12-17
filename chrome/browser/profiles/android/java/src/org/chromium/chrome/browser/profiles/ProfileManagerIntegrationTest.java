// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;

import androidx.test.filters.MediumTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.PayloadCallbackHelper;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;

/** Tests {@link ProfileManager} with native. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ProfileManagerIntegrationTest {
    @Rule
    public final FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Test
    @MediumTest
    public void testGetProfileByPath_loadedProfile() {
        mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var entries = ProfileAttributesStorage.get().getAllProfilesAttributes();
                    assertEquals(1, entries.size());
                    Profile expectedProfile = mActivityTestRule.getProfile(/* incognito= */ false);
                    assertSame(
                            expectedProfile,
                            ProfileManager.getProfileByPath(entries.get(0).getPath()));
                });
    }

    @Test
    @MediumTest
    public void testGetProfileByPath_unknownPath() {
        mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNull(ProfileManager.getProfileByPath("/non/existent/profile/path"));
                    assertNull(
                            ProfileManager.getProfileByPath(
                                    ProfileManager.DEFAULT_PROFILE_BASE_NAME));
                    assertNull(ProfileManager.getProfileByPath(""));
                });
    }

    @Test
    @MediumTest
    @RequiresRestart("Checks ProfileManager behavior before native initialization.")
    public void testGetAndLoadDefaultProfile_beforeInitialized() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(ProfileManager.isInitialized());
                    assertThrows(IllegalStateException.class, ProfileManager::getDefaultProfile);
                    assertThrows(
                            IllegalStateException.class,
                            () -> ProfileManager.loadDefaultProfile(profile -> {}));
                });
    }

    @Test
    @MediumTest
    public void testGetDefaultProfile_loaded() {
        mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile expectedProfile = mActivityTestRule.getProfile(/* incognito= */ false);
                    assertSame(expectedProfile, ProfileManager.getDefaultProfile());
                });
    }

    @Test
    @MediumTest
    public void testLoadDefaultProfile_alreadyLoaded() {
        mActivityTestRule.startOnBlankPage();
        PayloadCallbackHelper<Profile> callbackHelper = new PayloadCallbackHelper<>();
        Profile expectedProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ProfileManager.loadDefaultProfile(callbackHelper::notifyCalled);
                            assertEquals(1, callbackHelper.getCallCount());
                            return mActivityTestRule.getProfile(/* incognito= */ false);
                        });
        assertSame(expectedProfile, callbackHelper.getOnlyPayloadBlocking());
    }
}
