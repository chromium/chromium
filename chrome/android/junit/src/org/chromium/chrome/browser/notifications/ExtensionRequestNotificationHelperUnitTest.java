// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Intent;
import android.provider.Browser;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowApplication;

import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.TestProfile;

import java.util.List;

/** Unit tests for {@link ExtensionRequestNotificationHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ExtensionRequestNotificationHelperUnitTest {
    private static final String EXTENSION_ID_1 = "abcdefghijklmnopabcdefghijklmnop";
    private static final String EXTENSION_ID_2 = "bcdefghijklmnopabcdefghijklmnopa";
    private static final String WEBSTORE_DETAIL_URL_PREFIX =
            "https://chromewebstore.google.com/detail/";
    private static final String DEFAULT_PROFILE_NAME = "Default";
    private static final String SECOND_PROFILE_NAME = "Profile 1";

    private TestProfile mDefaultProfile;
    private TestProfile mSecondProfile;
    private ShadowApplication mShadowApplication;

    @Before
    public void setUp() {
        mDefaultProfile = TestProfile.createRegular(DEFAULT_PROFILE_NAME);
        mSecondProfile = TestProfile.createRegular(SECOND_PROFILE_NAME);
        mShadowApplication = Shadows.shadowOf(RuntimeEnvironment.getApplication());
    }

    /** Verifies that one extension launches its Web Store page with the owning profile's token. */
    @Test
    public void testLaunchWebStoreUrls_singleExtensionAttachesProfileToken() {
        ExtensionRequestNotificationHelper.launchWebStoreUrls(
                mDefaultProfile, new String[] {EXTENSION_ID_1});

        Intent intent = mShadowApplication.getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(WEBSTORE_DETAIL_URL_PREFIX + EXTENSION_ID_1, intent.getDataString());
        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertTrue(intent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertNull(intent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS));
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(
                DEFAULT_PROFILE_NAME,
                ProfileTokenUtils.getOriginalProfileBaseName(
                        ProfileTokenUtils.getProfileToken(intent)));
    }

    /**
     * Verifies that several extensions open from one intent. The first page is the intent data, the
     * others are additional URLs, IDs are trimmed, and blank IDs are skipped.
     */
    @Test
    public void testLaunchWebStoreUrls_multipleExtensionsAndTrimming() {
        ExtensionRequestNotificationHelper.launchWebStoreUrls(
                mSecondProfile,
                new String[] {" " + EXTENSION_ID_1 + " ", "", "  ", EXTENSION_ID_2});

        Intent intent = mShadowApplication.getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(WEBSTORE_DETAIL_URL_PREFIX + EXTENSION_ID_1, intent.getDataString());
        assertEquals(
                List.of(WEBSTORE_DETAIL_URL_PREFIX + EXTENSION_ID_2),
                intent.getStringArrayListExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(
                SECOND_PROFILE_NAME,
                ProfileTokenUtils.getOriginalProfileBaseName(
                        ProfileTokenUtils.getProfileToken(intent)));
    }

    /** Verifies that nothing launches without a usable ID. */
    @Test
    public void testLaunchWebStoreUrls_emptyInputDoesNothing() {
        ExtensionRequestNotificationHelper.launchWebStoreUrls(mDefaultProfile, new String[] {});
        ExtensionRequestNotificationHelper.launchWebStoreUrls(
                mDefaultProfile, new String[] {"", "   "});

        assertNull(mShadowApplication.getNextStartedActivity());
    }

    /**
     * Verifies that the same extension launched from two profiles produces two distinct intents,
     * each with its own profile's token.
     */
    @Test
    public void testLaunchWebStoreUrls_distinctProfilesProduceDistinctIntents() {
        ExtensionRequestNotificationHelper.launchWebStoreUrls(
                mDefaultProfile, new String[] {EXTENSION_ID_1});
        Intent defaultIntent = mShadowApplication.getNextStartedActivity();

        ExtensionRequestNotificationHelper.launchWebStoreUrls(
                mSecondProfile, new String[] {EXTENSION_ID_1});
        Intent secondIntent = mShadowApplication.getNextStartedActivity();

        assertNotNull(defaultIntent);
        assertNotNull(secondIntent);
        assertTrue(ProfileTokenUtils.hasProfileToken(defaultIntent));
        assertTrue(ProfileTokenUtils.hasProfileToken(secondIntent));
        assertNotEquals(
                ProfileTokenUtils.getProfileToken(defaultIntent),
                ProfileTokenUtils.getProfileToken(secondIntent));
        assertFalse(defaultIntent.filterEquals(secondIntent));
        assertEquals(
                DEFAULT_PROFILE_NAME,
                ProfileTokenUtils.getOriginalProfileBaseName(
                        ProfileTokenUtils.getProfileToken(defaultIntent)));
        assertEquals(
                SECOND_PROFILE_NAME,
                ProfileTokenUtils.getOriginalProfileBaseName(
                        ProfileTokenUtils.getProfileToken(secondIntent)));
    }
}
