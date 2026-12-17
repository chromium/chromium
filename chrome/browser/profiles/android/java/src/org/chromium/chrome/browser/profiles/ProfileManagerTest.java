// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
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
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ProfileManager.Natives mProfileManagerJni;
    @Mock private Callback<Profile> mProfileCallback;
    @Captor private ArgumentCaptor<Callback<Profile>> mCallbackCaptor;

    @Before
    public void setUp() {
        ProfileManagerJni.setInstanceForTesting(mProfileManagerJni);
    }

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

    @Test
    public void testGetDefaultProfile_beforeAndAfterInitialized() {
        Profile defaultProfile = mock(Profile.class);
        when(mProfileManagerJni.getDefaultProfile()).thenReturn(defaultProfile);

        assertThrows(IllegalStateException.class, ProfileManager::getDefaultProfile);
        verify(mProfileManagerJni, never()).getDefaultProfile();

        ProfileManager.onProfileAdded(defaultProfile);
        assertSame(defaultProfile, ProfileManager.getDefaultProfile());

        when(mProfileManagerJni.getDefaultProfile()).thenReturn(null);
        assertNull(ProfileManager.getDefaultProfile());
    }

    @Test
    public void testLoadDefaultProfile_beforeInitializedThrows() {
        assertThrows(
                IllegalStateException.class,
                () -> ProfileManager.loadDefaultProfile(mProfileCallback));
        verify(mProfileManagerJni, never()).loadDefaultProfile(any());
    }

    @Test
    public void testLoadDefaultProfile_afterInitializedForwardsProfile() {
        Profile defaultProfile = mock(Profile.class);
        ProfileManager.onProfileAdded(mock(Profile.class));

        ProfileManager.loadDefaultProfile(mProfileCallback);
        verify(mProfileManagerJni).loadDefaultProfile(mCallbackCaptor.capture());
        mCallbackCaptor.getValue().onResult(defaultProfile);
        verify(mProfileCallback).onResult(defaultProfile);
    }
}
