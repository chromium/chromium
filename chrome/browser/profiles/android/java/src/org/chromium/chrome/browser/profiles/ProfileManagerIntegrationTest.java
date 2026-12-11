// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;

/** Tests {@link ProfileManager} with native. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ProfileManagerIntegrationTest {
    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Before
    public void setUp() {
        mActivityTestRule.startOnBlankPage();
    }

    @Test
    @MediumTest
    public void testGetProfileByPath_loadedProfile() {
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
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNull(ProfileManager.getProfileByPath("/non/existent/profile/path"));
                    assertNull(
                            ProfileManager.getProfileByPath(
                                    ProfileManager.DEFAULT_PROFILE_BASE_NAME));
                    assertNull(ProfileManager.getProfileByPath(""));
                });
    }
}
