// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.Mockito.mock;

import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.CommandLine;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;

/** Unit tests for {@link ProfileManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ProfileManagerTest {
    @After
    public void tearDown() {
        ProfileManager.resetForTesting();
        if (CommandLine.isInitialized()) {
            CommandLine.getInstance().removeSwitch(ChromeSwitches.PROFILE_DIRECTORY);
        }
    }

    @Test
    public void testLastUsedProfileBaseName() {
        assertNull(ProfileManager.getLastUsedProfileBaseName());

        String baseName = "Profile 1";
        ChromeSharedPreferences.getInstance()
                .writeString(ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, baseName);

        assertEquals(baseName, ProfileManager.getLastUsedProfileBaseName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @CommandLineFlags.Add(ChromeSwitches.PROFILE_DIRECTORY + "=Profile 2")
    public void testLastUsedProfileBaseName_commandLineSwitch() {
        assertEquals("Profile 2", ProfileManager.getLastUsedProfileBaseName());

        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 1");
        assertEquals("Profile 2", ProfileManager.getLastUsedProfileBaseName());

        for (String validDir : new String[] {".hidden", "a..b"}) {
            CommandLine.getInstance()
                    .appendSwitchWithValue(ChromeSwitches.PROFILE_DIRECTORY, validDir);
            assertEquals(validDir, ProfileManager.getLastUsedProfileBaseName());
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @CommandLineFlags.Add(ChromeSwitches.PROFILE_DIRECTORY + "=Profile 2")
    public void testLastUsedProfileBaseName_commandLineSwitchIgnoredWhenMultiprofileDisabled() {
        assertNull(ProfileManager.getLastUsedProfileBaseName());

        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 1");
        assertEquals("Profile 1", ProfileManager.getLastUsedProfileBaseName());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testLastUsedProfileBaseName_invalidCommandLineSwitchFallsBackToPrefs() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 1");

        String[] invalidDirs = {
            "",
            "/",
            "/abs/path",
            ".",
            "..",
            "../escape",
            "a/b",
            "Profile 2/",
            "Profile\0",
            "System Profile",
            "Guest Profile",
        };
        for (String invalidDir : invalidDirs) {
            CommandLine.getInstance()
                    .appendSwitchWithValue(ChromeSwitches.PROFILE_DIRECTORY, invalidDir);
            assertEquals(
                    "Expected fallback for: " + invalidDir,
                    "Profile 1",
                    ProfileManager.getLastUsedProfileBaseName());
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @CommandLineFlags.Add(ChromeSwitches.PROFILE_DIRECTORY + "=Profile 2")
    public void testLastUsedProfileBaseName_usesPrefsAfterInitialized() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME, "Profile 1");
        ProfileManager.onProfileAdded(mock(Profile.class));

        assertEquals("Profile 1", ProfileManager.getLastUsedProfileBaseName());
    }
}
