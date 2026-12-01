// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.SharedPreferences;

import org.junit.Assume;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;

/** Unit tests for {@link ProfileSharedPreferences}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class ProfileSharedPreferencesTest {
    private static final String TEST_KEY = "Chrome.TestFeature.Key";

    private TestProfile mDefaultProfile;
    private TestProfile mSecondProfile;

    @Before
    public void setUp() {
        mDefaultProfile = TestProfile.createRegular("Default");
        mSecondProfile = TestProfile.createRegular("Profile 1");
    }

    private static SharedPreferences rawPrefs(String fileName) {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(fileName, Context.MODE_PRIVATE);
    }

    @Test
    public void testDefaultProfile_usesLegacyDefaultFile() {
        SharedPreferencesManager defaultPrefs = ProfileSharedPreferences.get(mDefaultProfile);
        defaultPrefs.disableKeyCheckerForTesting();

        defaultPrefs.writeInt(TEST_KEY, 42);

        assertEquals(42, ContextUtils.getAppSharedPreferences().getInt(TEST_KEY, 0));
        assertFalse(
                rawPrefs(ContextUtils.getDefaultSharedPreferencesName() + "_Profile 1")
                        .contains(TEST_KEY));
    }

    @Test
    public void testSecondaryProfile_isIsolatedFromDefaultAndUsesSuffixedFile() {
        SharedPreferencesManager defaultPrefs = ProfileSharedPreferences.get(mDefaultProfile);
        SharedPreferencesManager secondPrefs = ProfileSharedPreferences.get(mSecondProfile);
        defaultPrefs.disableKeyCheckerForTesting();
        secondPrefs.disableKeyCheckerForTesting();

        assertNotSame(defaultPrefs, secondPrefs);
        defaultPrefs.writeInt(TEST_KEY, 10);
        secondPrefs.writeInt(TEST_KEY, 20);

        assertEquals(10, defaultPrefs.readInt(TEST_KEY));
        assertEquals(20, secondPrefs.readInt(TEST_KEY));
        assertEquals(10, ContextUtils.getAppSharedPreferences().getInt(TEST_KEY, 0));
        assertEquals(
                20,
                rawPrefs(ContextUtils.getDefaultSharedPreferencesName() + "_Profile 1")
                        .getInt(TEST_KEY, 0));
    }

    @Test
    public void testGet_returnsSameManagerForSameBaseName() {
        assertSame(
                ProfileSharedPreferences.get(mDefaultProfile),
                ProfileSharedPreferences.get(TestProfile.createRegular("Default")));
        assertSame(
                ProfileSharedPreferences.get(mSecondProfile),
                ProfileSharedPreferences.get(TestProfile.createRegular("Profile 1")));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testMultiprofileDisabled_routesSecondaryProfileToLegacyFile() {
        SharedPreferencesManager defaultPrefs = ProfileSharedPreferences.get(mDefaultProfile);
        SharedPreferencesManager secondPrefs = ProfileSharedPreferences.get(mSecondProfile);
        defaultPrefs.disableKeyCheckerForTesting();

        assertSame(defaultPrefs, secondPrefs);
        secondPrefs.writeInt(TEST_KEY, 99);

        assertEquals(99, defaultPrefs.readInt(TEST_KEY));
        assertEquals(99, ContextUtils.getAppSharedPreferences().getInt(TEST_KEY, 0));
        assertFalse(
                rawPrefs(ContextUtils.getDefaultSharedPreferencesName() + "_Profile 1")
                        .contains(TEST_KEY));
    }

    @Test
    public void testGet_rejectsOffTheRecordProfile() {
        TestProfile incognito = mDefaultProfile.getOrCreatePrimaryOtrProfile();
        IllegalArgumentException e =
                assertThrows(
                        IllegalArgumentException.class,
                        () -> ProfileSharedPreferences.get(incognito));
        assertTrue(e.getMessage().contains("requires a regular profile"));
    }

    @Test
    public void testProfileSharedPreferences_rejectsGlobalChromePreferenceKey() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);
        // Even though Default shares the legacy XML file with ChromeSharedPreferences,
        // ProfileSharedPreferences is bound to ProfilePreferenceKeys.REGISTRY and rejects global
        // keys registered only in ChromePreferenceKeys.
        SharedPreferencesManager defaultPrefs = ProfileSharedPreferences.get(mDefaultProfile);
        RuntimeException e =
                assertThrows(
                        RuntimeException.class,
                        () ->
                                defaultPrefs.readBoolean(
                                        ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE, false));
        assertTrue(e.getMessage().contains(ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE));
    }

    @Test
    public void testEditorClear_forbiddenOnDefaultAndSecondaryProfileMainFiles() {
        SharedPreferences.Editor defaultEditor =
                ProfileSharedPreferences.get(mDefaultProfile).getEditor();
        assertThrows(UnsupportedOperationException.class, defaultEditor::clear);

        SharedPreferences.Editor secondEditor =
                ProfileSharedPreferences.get(mSecondProfile).getEditor();
        assertThrows(UnsupportedOperationException.class, secondEditor::clear);
    }

    @Test
    public void testGet_rejectsInvalidBaseName() {
        for (String baseName : new String[] {".", "..", "/data/Profile 1", "a/b"}) {
            TestProfile profile = TestProfile.createRegular(baseName);
            assertThrows(
                    IllegalArgumentException.class, () -> ProfileSharedPreferences.get(profile));
        }
    }
}
