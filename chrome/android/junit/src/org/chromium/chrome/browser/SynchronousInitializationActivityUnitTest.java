// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.when;

import android.content.Intent;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;

/** Unit tests for {@link SynchronousInitializationActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SynchronousInitializationActivityUnitTest {
    private static final String PROFILE_DIR = "Profile 1";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ChromeBrowserInitializer mBrowserInitializer;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;

    private TestProfile mDefaultProfile;
    private TestProfile mRegularProfile;
    private TestProfile mOtrProfile;
    private @Nullable Callback<@Nullable Profile> mPendingResolveCallback;
    private @Nullable ActivityController<TestSynchronousInitializationActivity> mController;

    /** Concrete subclass recording token visibility during super.onCreate() and resolution. */
    public static class TestSynchronousInitializationActivity
            extends SynchronousInitializationActivity {
        @Nullable ProfileToken mTokenDuringSuperOnCreate;
        @Nullable ProfileToken mTokenFromContextDuringSuperOnCreate;
        @Nullable Profile mAvailableProfile;
        int mOnProfileAvailableCount;

        @Override
        protected void applyThemeOverlays() {
            super.applyThemeOverlays();
            mTokenDuringSuperOnCreate = getProfileToken();
            mTokenFromContextDuringSuperOnCreate = ProfileTokenProvider.fromContextOrDefault(this);
        }

        @Override
        protected void onProfileAvailable(Profile profile) {
            mAvailableProfile = profile;
            mOnProfileAvailableCount++;
        }
    }

    @Before
    public void setUp() {
        ChromeBrowserInitializer.setForTesting(mBrowserInitializer);
        mDefaultProfile = TestProfile.createRegular(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mRegularProfile = TestProfile.createRegular(PROFILE_DIR);
        mOtrProfile = mRegularProfile.getOrCreatePrimaryOtrProfile();
        ProfileManager.setLastUsedProfileForTesting(mDefaultProfile);
    }

    @After
    public void tearDown() {
        if (mController != null) {
            mController.destroy();
            mController = null;
        }
        ProfileManager.resetForTesting();
    }

    private Intent createIntentWithProfile(Profile profile) {
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        when(mProfileResolverNatives.tokenizeProfileToBytes(any()))
                .thenAnswer(
                        invocation -> {
                            Profile p = invocation.getArgument(0);
                            ProfileToken.Builder builder =
                                    ProfileToken.newBuilder()
                                            .setRelativePath(p.getOriginalProfile().getBaseName());
                            if (p.isOffTheRecord() && p.getOtrProfileId() != null) {
                                builder.setOtrProfileId(
                                        OtrProfileId.serialize(p.getOtrProfileId()));
                            }
                            return builder.build().toByteArray();
                        });
        doAnswer(
                        invocation -> {
                            mPendingResolveCallback = invocation.getArgument(1);
                            return null;
                        })
                .when(mProfileResolverNatives)
                .resolveProfileFromBytes(any(), any());
        Intent intent =
                new Intent(
                        ContextUtils.getApplicationContext(),
                        TestSynchronousInitializationActivity.class);
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        return intent;
    }

    private TestSynchronousInitializationActivity createActivity(Intent intent) {
        mController =
                Robolectric.buildActivity(TestSynchronousInitializationActivity.class, intent);
        mController.get().setTheme(R.style.Theme_BrowserUI_DayNight);
        mController.create();
        return mController.get();
    }

    @Test
    public void testRegularIntentToken_preResolutionAndAsyncResolution() {
        ProfileToken expectedToken = ProfileToken.newBuilder().setRelativePath(PROFILE_DIR).build();
        TestSynchronousInitializationActivity activity =
                createActivity(createIntentWithProfile(mRegularProfile));

        assertEquals(expectedToken, activity.mTokenDuringSuperOnCreate);
        assertEquals(expectedToken, activity.mTokenFromContextDuringSuperOnCreate);
        assertEquals(expectedToken, activity.getProfileToken());
        assertEquals(0, activity.mOnProfileAvailableCount);

        mPendingResolveCallback.onResult(mRegularProfile);
        ShadowLooper.idleMainLooper();

        assertEquals(expectedToken, activity.getProfileToken());
        assertSame(mRegularProfile, activity.mAvailableProfile);
        assertEquals(1, activity.mOnProfileAvailableCount);
        assertFalse(activity.isFinishing());
    }

    @Test
    public void testOtrIntentToken_stripsOtrIdBeforeAndAfterResolution() {
        ProfileToken expectedRegularToken =
                ProfileToken.newBuilder().setRelativePath(PROFILE_DIR).build();
        TestSynchronousInitializationActivity activity =
                createActivity(createIntentWithProfile(mOtrProfile));

        assertEquals(expectedRegularToken, activity.mTokenDuringSuperOnCreate);
        assertEquals(expectedRegularToken, activity.mTokenFromContextDuringSuperOnCreate);
        assertEquals(expectedRegularToken, activity.getProfileToken());
        assertEquals(0, activity.mOnProfileAvailableCount);

        mPendingResolveCallback.onResult(mOtrProfile);
        ShadowLooper.idleMainLooper();

        assertEquals(expectedRegularToken, activity.getProfileToken());
        assertSame(mOtrProfile, activity.mAvailableProfile);
        assertEquals(1, activity.mOnProfileAvailableCount);
    }

    @Test
    public void testAsyncResolution_nullProfileFinishesActivity() {
        TestSynchronousInitializationActivity activity =
                createActivity(createIntentWithProfile(mRegularProfile));

        mPendingResolveCallback.onResult(null);
        ShadowLooper.idleMainLooper();

        assertTrue(activity.isFinishing());
        assertNull(activity.mAvailableProfile);
        assertEquals(0, activity.mOnProfileAvailableCount);
    }

    @Test
    public void testAsyncResolution_afterDestroyIsIgnored() {
        TestSynchronousInitializationActivity activity =
                createActivity(createIntentWithProfile(mRegularProfile));

        mController.destroy();
        mController = null;
        mPendingResolveCallback.onResult(mRegularProfile);
        ShadowLooper.idleMainLooper();

        assertNull(activity.mAvailableProfile);
        assertEquals(0, activity.mOnProfileAvailableCount);
    }

    @Test
    public void testNoTokenFallback_usesLastUsedRegularProfile() {
        ProfileManager.setLastUsedProfileForTesting(mRegularProfile);
        ProfileToken expectedToken = ProfileToken.newBuilder().setRelativePath(PROFILE_DIR).build();
        Intent intent =
                new Intent(
                        ContextUtils.getApplicationContext(),
                        TestSynchronousInitializationActivity.class);

        TestSynchronousInitializationActivity activity = createActivity(intent);

        assertEquals(expectedToken, activity.mTokenDuringSuperOnCreate);
        assertEquals(expectedToken, activity.mTokenFromContextDuringSuperOnCreate);
        assertEquals(expectedToken, activity.getProfileToken());
        assertSame(mRegularProfile, activity.mAvailableProfile);
        assertEquals(1, activity.mOnProfileAvailableCount);
    }
}
