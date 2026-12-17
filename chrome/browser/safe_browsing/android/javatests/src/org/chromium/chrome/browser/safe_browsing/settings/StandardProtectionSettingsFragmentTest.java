// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.safe_browsing.settings;

import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.safe_browsing.SafeBrowsingBridge;
import org.chromium.chrome.browser.safe_browsing.SafeBrowsingState;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.browser_ui.settings.TextMessagePreference;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;

/** Tests for {@link StandardProtectionSettingsFragment}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "This test launches a Settings activity")
public class StandardProtectionSettingsFragmentTest {
    @Rule
    public SettingsTestRule<StandardProtectionSettingsFragment> mTestRule =
            new SettingsTestRule<>(StandardProtectionSettingsFragment.class);

    private TextMessagePreference mStandardProtectionSubtitle;

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
    }

    private void startSettings() {
        mTestRule.startSettingsActivity();
        StandardProtectionSettingsFragment fragment = mTestRule.getFragment();
        mStandardProtectionSubtitle =
                fragment.findPreference(StandardProtectionSettingsFragment.PREF_SUBTITLE);
    }

    private void setSafeBrowsingState(@SafeBrowsingState int state) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    new SafeBrowsingBridge(ProfileManager.getLastUsedRegularProfile())
                            .setSafeBrowsingState(state);
                });
    }

    @Test
    @SmallTest
    @Feature({"SafeBrowsing"})
    public void testSafeBrowsingSettingsStandardProtection() {
        setSafeBrowsingState(SafeBrowsingState.STANDARD_PROTECTION);
        startSettings();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    StandardProtectionSettingsFragment fragment = mTestRule.getFragment();

                    String standardProtectionSubtitle =
                            fragment.getContext()
                                    .getString(R.string.safe_browsing_standard_protection_subtitle);

                    Assert.assertEquals(
                            standardProtectionSubtitle, mStandardProtectionSubtitle.getTitle());
                    Assert.assertEquals(1, fragment.getPreferenceScreen().getPreferenceCount());
                });
    }
}
