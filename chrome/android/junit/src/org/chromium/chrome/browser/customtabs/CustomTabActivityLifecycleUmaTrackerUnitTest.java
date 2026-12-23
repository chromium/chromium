// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.SystemClock;
import android.text.TextUtils;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabActivityLifecycleUmaTracker.ClientIdentifierType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.concurrent.TimeUnit;

/** Unit test for {@link CustomTabActivityLifecycleUmaTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
public class CustomTabActivityLifecycleUmaTrackerUnitTest {
    private static final String PACKAGE_A = "com.example.test.package";
    private static final String PACKAGE_B = "org.test.mypackage";
    private static final String REFERRER_A = "android-app://" + PACKAGE_A;
    private static final String REFERRER_B = "android-app://" + PACKAGE_B;
    private static final int TASK_ID_123 = 123;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;

    private PrefService mPrefs;

    @Before
    public void setUp() {
        mPrefs = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefs);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        mPrefs.setLong(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP, SystemClock.uptimeMillis());
        mPrefs.setBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION, true);

        ShadowSystemClock.advanceBy(1, TimeUnit.MINUTES);
    }

    @After
    public void tearDown() {
        ShadowSystemClock.reset();
    }

    @Test
    public void testOnResumeWithNative_RecordsLastLaunchInProfilePrefs() {
        String url = "https://example.com/";
        when(mIntentDataProvider.getUrlToLoad()).thenReturn(url);
        when(mIntentDataProvider.getClientPackageName()).thenReturn(PACKAGE_A);

        createTracker().onResumeWithNative();

        Assert.assertEquals(url, mPrefs.getString(Pref.CUSTOM_TABS_LAST_URL));
        Assert.assertEquals(PACKAGE_A, mPrefs.getString(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE));
        Assert.assertTrue(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_TASK_ID));
        // The tab interaction records are reset for the next launch.
        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
    }

    @Test
    public void testOnResumeWithNative_OffTheRecordDoesNotUseProfilePrefs() {
        when(mIntentDataProvider.isOffTheRecord()).thenReturn(true);
        when(mIntentDataProvider.getUrlToLoad()).thenReturn("https://example.com/");
        when(mIntentDataProvider.getClientPackageName()).thenReturn(PACKAGE_A);

        createTracker().onResumeWithNative();

        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_URL));
        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE));
        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_TASK_ID));
        Assert.assertTrue(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
        Assert.assertTrue(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
    }

    private CustomTabActivityLifecycleUmaTracker createTracker() {
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(mProfileProvider);
        return new CustomTabActivityLifecycleUmaTracker(
                Robolectric.buildActivity(Activity.class).get(),
                mIntentDataProvider,
                () -> null,
                profileProviderSupplier,
                mLifecycleDispatcher);
    }

    @Test
    public void testRecord_SamePackageName() {
        recordPrefForTesting(PACKAGE_A, null, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                PACKAGE_A, REFERRER_A, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.PACKAGE_NAME);
    }

    @Test
    public void testRecord_DiffPackageName() {
        recordPrefForTesting(PACKAGE_A, null, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                PACKAGE_B, REFERRER_B, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.DIFFERENT);
    }

    @Test
    public void testRecord_SameReferrer() {
        recordPrefForTesting(null, REFERRER_A, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                null, REFERRER_A, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.REFERRER);
    }

    @Test
    public void testRecord_DiffReferrer() {
        recordPrefForTesting(null, REFERRER_A, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                null, REFERRER_B, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.DIFFERENT);
    }

    @Test
    public void testRecord_Mixed_ReferrerThenPackage() {
        recordPrefForTesting(null, REFERRER_A, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                PACKAGE_A, "Random referral", TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.MIXED);
    }

    @Test
    public void testRecord_Mixed_PackageThenReferrer() {
        recordPrefForTesting(PACKAGE_A, null, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                null, REFERRER_A, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.MIXED);
    }

    @Test
    public void testRecord_DiffUri() {
        recordPrefForTesting(null, REFERRER_A, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                PACKAGE_A, REFERRER_A, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ false);
        assertNoInteractionRecorded();
    }

    @Test
    public void testRecord_DiffTaskId() {
        recordPrefForTesting(PACKAGE_A, null, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                PACKAGE_A, REFERRER_A, 99, mPrefs, /* launchWithSameUrl= */ true);
        assertInteractionRecorded(ClientIdentifierType.PACKAGE_NAME);
    }

    @Test
    public void testRecord_NoInteraction() {
        mPrefs.setBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION, false);

        recordPrefForTesting(PACKAGE_A, null, TASK_ID_123);
        CustomTabActivityLifecycleUmaTracker.recordForRetainableSessions(
                PACKAGE_A, REFERRER_A, TASK_ID_123, mPrefs, /* launchWithSameUrl= */ true);
        assertNoInteractionRecorded();
    }

    @Test
    public void testGetReferrer() {
        String extraActivityReferrer = "android-app://extra.activity.referrer";
        Uri activityReferrer = Uri.parse("android-app://activity.referrer");
        String extraReferrerName = "android-app://extra.referrer.name";

        Assert.assertEquals(
                "IntentHandler.EXTRA_ACTIVITY_REFERRER should be used.",
                extraActivityReferrer,
                getReferrer(
                        buildActivityWithReferrer(
                                extraActivityReferrer, activityReferrer, extraReferrerName)));
        Assert.assertEquals(
                "Activity#getReferrer should be used.",
                activityReferrer.toString(),
                getReferrer(buildActivityWithReferrer(null, activityReferrer, extraReferrerName)));
        Assert.assertEquals(
                "Intent.EXTRA_REFERRER should be used.",
                extraReferrerName,
                getReferrer(buildActivityWithReferrer(null, null, extraReferrerName)));
    }

    @Test
    public void testGetReferrer_InvalidInputs() {
        Assert.assertTrue(TextUtils.isEmpty(getReferrer(null)));
        Activity activityWithNoIntent = Robolectric.buildActivity(Activity.class).get();
        activityWithNoIntent.setIntent(null);
        Assert.assertTrue(TextUtils.isEmpty(getReferrer(activityWithNoIntent)));

        Activity activityWithNoReferral = buildActivityWithReferrer(null, null, null);
        Assert.assertTrue(TextUtils.isEmpty(getReferrer(activityWithNoReferral)));
    }

    private void recordPrefForTesting(String prefPackageName, String prefReferrer, int prefTaskId) {
        setOrClearString(Pref.CUSTOM_TABS_LAST_CLIENT_PACKAGE, prefPackageName);
        setOrClearString(Pref.CUSTOM_TABS_LAST_REFERRER, prefReferrer);
        mPrefs.setInteger(Pref.CUSTOM_TABS_LAST_TASK_ID, prefTaskId);
    }

    private void setOrClearString(String pref, String value) {
        if (value == null) {
            mPrefs.clearPref(pref);
        } else {
            mPrefs.setString(pref, value);
        }
    }

    private void assertInteractionRecorded(@ClientIdentifierType String expectedSuffix) {
        String prefix = "CustomTabs.RetainableSessionsV2.TimeBetweenLaunch";
        String[] suffixes = {
            ClientIdentifierType.REFERRER,
            ClientIdentifierType.PACKAGE_NAME,
            ClientIdentifierType.MIXED,
            ClientIdentifierType.DIFFERENT
        };

        for (String suffix : suffixes) {
            String histogram = prefix + suffix;
            Assert.assertEquals(
                    "<" + histogram + "> record is different.",
                    expectedSuffix.equals(suffix) ? 1 : 0,
                    RecordHistogram.getHistogramTotalCountForTesting(histogram));
        }
    }

    private void assertNoInteractionRecorded() {
        assertInteractionRecorded("");
    }

    // For test readability
    private String getReferrer(Activity activity) {
        return CustomTabActivityLifecycleUmaTracker.getReferrerUriString(activity);
    }

    private Activity buildActivityWithReferrer(
            String extraActivityReferrer, Uri activityReferrer, String extraReferrerName) {
        Intent intent = new Intent();
        intent.putExtra(IntentHandler.EXTRA_ACTIVITY_REFERRER, extraActivityReferrer);
        intent.putExtra(Intent.EXTRA_REFERRER_NAME, extraReferrerName);

        TestReferrerActivity activity =
                Robolectric.buildActivity(TestReferrerActivity.class, intent).get();
        activity.mReferrer = activityReferrer;
        return activity;
    }

    /** An Activity whose {@link Activity#getReferrer()} returns a canned value. */
    private static class TestReferrerActivity extends Activity {
        private Uri mReferrer;

        @Override
        public Uri getReferrer() {
            return mReferrer;
        }
    }

    @Test
    public void testClientId_SamePackageName() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.PACKAGE_NAME,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        PACKAGE_A, PACKAGE_A, REFERRER_A, null, TASK_ID_123, 99));
    }

    @Test
    public void testClientId_DiffPackageName() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.DIFFERENT,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        PACKAGE_A, PACKAGE_B, REFERRER_B, null, TASK_ID_123, TASK_ID_123));
    }

    @Test
    public void testClientId_SameReferrer() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.REFERRER,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        null, null, REFERRER_A, REFERRER_A, TASK_ID_123, TASK_ID_123));
    }

    @Test
    public void testClientId_DiffReferrer() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.DIFFERENT,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        null, null, REFERRER_A, REFERRER_B, TASK_ID_123, TASK_ID_123));
    }

    @Test
    public void testClientId_Mixed_ReferrerThenPackage() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.MIXED,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        PACKAGE_A, null, "Random referral", REFERRER_A, TASK_ID_123, TASK_ID_123));
    }

    @Test
    public void testClientId_Mixed_PackageThenReferrer() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.MIXED,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        null, PACKAGE_A, REFERRER_A, null, TASK_ID_123, TASK_ID_123));
    }

    @Test
    public void testClientId_DiffTaskId() {
        Assert.assertEquals(
                "ClientIdentifierType mismatch.",
                CustomTabActivityLifecycleUmaTracker.ClientIdentifierType.PACKAGE_NAME,
                CustomTabActivityLifecycleUmaTracker.getClientIdentifierType(
                        PACKAGE_A, PACKAGE_A, REFERRER_A, null, 99, TASK_ID_123));
    }
}
