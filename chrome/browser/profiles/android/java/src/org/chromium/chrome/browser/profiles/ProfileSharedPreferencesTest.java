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
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

/** Unit tests for {@link ProfileSharedPreferences} and {@link ChromeSharedPreferences}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class ProfileSharedPreferencesTest {
    private static final String TEST_KEY = "Chrome.TestFeature.Key";
    private static final String SIDE_STORE_BASE = "test_side_store";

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

    private static ProfileToken token(String relativePath, String otrProfileId) {
        return ProfileToken.newBuilder()
                .setRelativePath(relativePath)
                .setOtrProfileId(otrProfileId)
                .build();
    }

    @Test
    public void testGetForProfileToken_returnsSameManagerAsProfile() {
        assertSame(
                ProfileSharedPreferences.get(mDefaultProfile),
                ProfileSharedPreferences.getForProfileToken(token("Default", "")));
        assertSame(
                ProfileSharedPreferences.get(mSecondProfile),
                ProfileSharedPreferences.getForProfileToken(token("Profile 1", "")));
    }

    @Test
    public void testGetForProfileToken_rejectsOffTheRecordToken() {
        ProfileToken otrToken = token("Profile 1", "Incognito::1");
        IllegalArgumentException e =
                assertThrows(
                        IllegalArgumentException.class,
                        () -> ProfileSharedPreferences.getForProfileToken(otrToken));
        assertTrue(e.getMessage().contains("requires a regular profile token"));
    }

    @Test
    public void testGetSideStoreForProfileToken_rejectsOffTheRecordToken() {
        ProfileToken otrToken = token("Profile 1", "Incognito::1");
        IllegalArgumentException e =
                assertThrows(
                        IllegalArgumentException.class,
                        () ->
                                ProfileSharedPreferences.getSideStoreForProfileToken(
                                        otrToken, SIDE_STORE_BASE));
        assertTrue(e.getMessage().contains("requires a regular profile token"));
    }

    @Test
    public void testGetForProfileToken_invalidRelativePathThrows() {
        ProfileToken emptyPath = token("", "");
        ProfileToken parentPath = token("..", "");
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileSharedPreferences.getForProfileToken(emptyPath));
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileSharedPreferences.getForProfileToken(parentPath));
    }

    @Test
    public void testGetSideStoreForProfileToken_returnsSameManagerAsProfile() {
        assertSame(
                ProfileSharedPreferences.getSideStore(mSecondProfile, SIDE_STORE_BASE),
                ProfileSharedPreferences.getSideStoreForProfileToken(
                        token("Profile 1", ""), SIDE_STORE_BASE));
        assertSame(
                ProfileSharedPreferences.getSideStore(mDefaultProfile, SIDE_STORE_BASE),
                ProfileSharedPreferences.getSideStoreForProfileToken(
                        token("Default", ""), SIDE_STORE_BASE));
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

    @Test
    public void testSideStore_routesByProfileDir() {
        SharedPreferencesManager defaultStore =
                ProfileSharedPreferences.getSideStore(mDefaultProfile, SIDE_STORE_BASE);
        SharedPreferencesManager secondStore =
                ProfileSharedPreferences.getSideStore(mSecondProfile, SIDE_STORE_BASE);
        assertSame(
                defaultStore,
                ProfileSharedPreferences.getSideStore(
                        TestProfile.createRegular("Default"), SIDE_STORE_BASE));

        defaultStore.writeString(TEST_KEY, "default_val");
        secondStore.writeString(TEST_KEY, "second_val");

        assertEquals("default_val", rawPrefs(SIDE_STORE_BASE).getString(TEST_KEY, null));
        assertEquals(
                "second_val", rawPrefs(SIDE_STORE_BASE + "_Profile 1").getString(TEST_KEY, null));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testSideStore_multiprofileDisabledUsesLegacyFile() {
        assertSame(
                ProfileSharedPreferences.getSideStore(mDefaultProfile, SIDE_STORE_BASE),
                ProfileSharedPreferences.getSideStore(mSecondProfile, SIDE_STORE_BASE));
    }

    @Test
    public void testSideStore_allowsClear() {
        SharedPreferencesManager secondStore =
                ProfileSharedPreferences.getSideStore(mSecondProfile, SIDE_STORE_BASE);
        secondStore.writeString(TEST_KEY, "second_val");

        secondStore.getEditor().clear().commit();

        assertFalse(secondStore.contains(TEST_KEY));
    }

    @Test
    public void testSideStore_rejectsMainPreferenceFile() {
        String mainFileName = ContextUtils.getDefaultSharedPreferencesName();
        IllegalArgumentException e =
                assertThrows(
                        IllegalArgumentException.class,
                        () -> ProfileSharedPreferences.getSideStore(mSecondProfile, mainFileName));
        assertTrue(e.getMessage().contains("ProfileSharedPreferences.get()"));
    }

    @Test
    public void testSideStore_rejectsOffTheRecordProfileAndInvalidNames() {
        TestProfile incognito = mDefaultProfile.getOrCreatePrimaryOtrProfile();
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileSharedPreferences.getSideStore(incognito, SIDE_STORE_BASE));
        TestProfile pathProfile = TestProfile.createRegular("/data/Profile 1");
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileSharedPreferences.getSideStore(pathProfile, SIDE_STORE_BASE));
        assertThrows(
                IllegalArgumentException.class,
                () -> ProfileSharedPreferences.getSideStore(mSecondProfile, ""));
    }

    @Test
    public void testChromeSharedPreferences_getSideStore() {
        SharedPreferencesManager omahaStore =
                ChromeSharedPreferences.getSideStore("com.google.android.apps.chrome.omaha");
        assertNotSame(ChromeSharedPreferences.getInstance(), omahaStore);
        assertSame(
                omahaStore,
                ChromeSharedPreferences.getSideStore("com.google.android.apps.chrome.omaha"));
    }

    @Test
    public void testChromeSharedPreferences_getSideStoreRejectsUnauditedFile() {
        Assume.assumeTrue(BuildConfig.ENABLE_ASSERTS);
        AssertionError e =
                assertThrows(
                        AssertionError.class,
                        () -> ChromeSharedPreferences.getSideStore("not_an_audited_side_store"));
        assertTrue(e.getMessage().contains("not_an_audited_side_store"));
    }
}
