// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.spy;

import android.app.Activity;
import android.content.Intent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;

import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.runner.lifecycle.Stage;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.download.home.DownloadActivity;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Instrumentation tests for {@link DownloadActivity} profile resolution and lifecycle. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class DownloadActivityTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private ChromeTabbedActivity mCta;
    private Profile mRegularProfile;

    @Before
    public void setUp() {
        mCta = mActivityTestRule.startOnBlankPage().getActivity();
        mRegularProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCta.getProfileProviderSupplier().get().getOriginalProfile());
    }

    @After
    public void tearDown() {
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof DownloadActivity) {
                ApplicationTestUtils.finishActivity(activity);
            }
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mRegularProfile.hasPrimaryOtrProfile()) {
                        ProfileManager.destroyWhenAppropriate(
                                mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ false));
                    }
                });
    }

    private static Intent createProfileTokenIntent(Profile profile, int flags) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Intent intent =
                            new Intent(
                                    ContextUtils.getApplicationContext(), DownloadActivity.class);
                    intent.addFlags(flags);
                    ProfileTokenUtils.addProfileToIntent(profile, intent);
                    return intent;
                });
    }

    /**
     * Makes Profile token resolution wait for the test.
     *
     * @return The callbacks of the pending resolutions, in the order they were requested.
     */
    private static List<Callback<Profile>> deferProfileResolution() {
        List<Callback<Profile>> deferredCallbacks = Collections.synchronizedList(new ArrayList<>());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ProfileResolver.Natives resolverSpy = spy(ProfileResolverJni.get());
                    doAnswer(
                                    invocation -> {
                                        deferredCallbacks.add(invocation.getArgument(1));
                                        return null;
                                    })
                            .when(resolverSpy)
                            .resolveProfileFromBytes(any(), any());
                    ProfileResolverJni.setInstanceForTesting(resolverSpy);
                });
        return deferredCallbacks;
    }

    private static List<EditText> findEditTexts(View view) {
        List<EditText> editTexts = new ArrayList<>();
        if (view instanceof EditText editText) {
            editTexts.add(editText);
        } else if (view instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                editTexts.addAll(findEditTexts(group.getChildAt(i)));
            }
        }
        return editTexts;
    }

    @Test
    @MediumTest
    public void testLaunchWithRegularProfileToken() {
        Intent launchIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity downloadActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(launchIntent));
        assertTrue(ProfileTokenUtils.hasProfileToken(downloadActivity.getIntent()));
        CriteriaHelper.pollUiThread(() -> downloadActivity.getProfileSupplier().get() != null);
        Profile resolvedProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.getProfileSupplier().get());
        assertEquals(mRegularProfile, resolvedProfile);
    }

    @Test
    @MediumTest
    public void testLaunchWithOffTheRecordProfileToken() {
        Profile primaryOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
        Intent launchIntent =
                createProfileTokenIntent(primaryOtrProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity downloadActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(launchIntent));
        assertTrue(ProfileTokenUtils.hasProfileToken(downloadActivity.getIntent()));
        CriteriaHelper.pollUiThread(() -> downloadActivity.getProfileSupplier().get() != null);
        Profile resolvedProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.getProfileSupplier().get());
        assertEquals(primaryOtrProfile, resolvedProfile);
        assertTrue(resolvedProfile.isOffTheRecord());
    }

    @Test
    @MediumTest
    public void testLaunchWithDestroyedOffTheRecordProfileToken_Finishes() {
        OtrProfileId otrId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> OtrProfileId.createUnique("Test:DownloadActivity"));
        Intent intent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile otrProfile =
                                    mRegularProfile.getOffTheRecordProfile(
                                            otrId, /* createIfNeeded= */ true);
                            Intent launchIntent =
                                    new Intent(
                                            ContextUtils.getApplicationContext(),
                                            DownloadActivity.class);
                            launchIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                            ProfileTokenUtils.addProfileToIntent(otrProfile, launchIntent);
                            ProfileManager.destroyWhenAppropriate(otrProfile);
                            return launchIntent;
                        });
        CriteriaHelper.pollUiThread(() -> !mRegularProfile.hasOffTheRecordProfile(otrId));

        DownloadActivity downloadActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.DESTROYED,
                        () -> ContextUtils.getApplicationContext().startActivity(intent));
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.getProfileSupplier().get()));
    }

    @Test
    @MediumTest
    public void testLegacyExtraOtrProfileId_NonExistentOtrFinishes() {
        OtrProfileId missingOtrId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> OtrProfileId.createUnique("Test:MissingDownloadActivity"));
        Intent intent = new Intent(ContextUtils.getApplicationContext(), DownloadActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.putExtra(DownloadUtils.EXTRA_OTR_PROFILE_ID, OtrProfileId.serialize(missingOtrId));

        DownloadActivity downloadActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.DESTROYED,
                        () -> ContextUtils.getApplicationContext().startActivity(intent));
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.getProfileSupplier().get()));
    }

    @Test
    @MediumTest
    public void testAsyncProfileResolution_FinishedBeforeProfileAvailable() {
        List<Callback<Profile>> deferredCallbacks = deferProfileResolution();

        Intent launchIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity downloadActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(launchIntent));
        CriteriaHelper.pollUiThread(() -> deferredCallbacks.size() == 1);
        assertNotNull(ThreadUtils.runOnUiThreadBlocking(downloadActivity::getModalDialogManager));

        ApplicationTestUtils.finishActivity(downloadActivity);

        // Delivering the profile callback after the activity is destroyed should not initialize UI
        // or throw.
        ThreadUtils.runOnUiThreadBlocking(() -> deferredCallbacks.get(0).onResult(mRegularProfile));
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.getProfileSupplier().get()));
        assertEquals(
                0,
                (int)
                        ThreadUtils.runOnUiThreadBlocking(
                                () ->
                                        ((ViewGroup)
                                                        downloadActivity.findViewById(
                                                                android.R.id.content))
                                                .getChildCount()));
    }

    @Test
    @MediumTest
    public void testSingleTopNewIntentWithDifferentProfile_RelaunchesForNewProfile() {
        Intent regularIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity regularActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(regularIntent));
        Profile primaryOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
        CriteriaHelper.pollUiThread(() -> regularActivity.getProfileSupplier().get() != null);
        assertEquals(
                mRegularProfile,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> regularActivity.getProfileSupplier().get()));

        // These are the flags DownloadActivityLauncher uses when starting from an Activity.
        Intent otrIntent =
                createProfileTokenIntent(
                        primaryOtrProfile,
                        Intent.FLAG_ACTIVITY_MULTIPLE_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        DownloadActivity otrActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.CREATED,
                        () -> regularActivity.startActivity(otrIntent));
        assertNotSame(regularActivity, otrActivity);
        assertEquals(regularActivity.getTaskId(), otrActivity.getTaskId());
        assertEquals(0, otrActivity.getIntent().getFlags() & Intent.FLAG_ACTIVITY_SINGLE_TOP);
        CriteriaHelper.pollUiThread(() -> otrActivity.getProfileSupplier().get() != null);
        assertEquals(
                primaryOtrProfile,
                ThreadUtils.runOnUiThreadBlocking(() -> otrActivity.getProfileSupplier().get()));
        ApplicationTestUtils.waitForActivityState(regularActivity, Stage.DESTROYED);
    }

    @Test
    @MediumTest
    public void testSingleTopNewIntentWithDifferentLegacyOtrProfileId_RelaunchesForNewProfile() {
        Intent regularIntent =
                new Intent(ContextUtils.getApplicationContext(), DownloadActivity.class);
        regularIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity regularActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(regularIntent));
        CriteriaHelper.pollUiThread(() -> regularActivity.getProfileSupplier().get() != null);
        assertEquals(
                mRegularProfile,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> regularActivity.getProfileSupplier().get()));

        Profile primaryOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
        // This is the intent DownloadActivityLauncher sends when starting from an Activity.
        Intent otrIntent = new Intent(ContextUtils.getApplicationContext(), DownloadActivity.class);
        otrIntent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        otrIntent.putExtra(
                DownloadUtils.EXTRA_OTR_PROFILE_ID,
                OtrProfileId.serialize(primaryOtrProfile.getOtrProfileId()));
        DownloadActivity otrActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.CREATED,
                        () -> regularActivity.startActivity(otrIntent));
        assertNotSame(regularActivity, otrActivity);
        CriteriaHelper.pollUiThread(() -> otrActivity.getProfileSupplier().get() != null);
        assertEquals(
                primaryOtrProfile,
                ThreadUtils.runOnUiThreadBlocking(() -> otrActivity.getProfileSupplier().get()));
        ApplicationTestUtils.waitForActivityState(regularActivity, Stage.DESTROYED);
    }

    @Test
    @MediumTest
    public void testNewIntentWithDifferentProfile_IgnoresStaleProfileCallback() {
        List<Callback<Profile>> deferredCallbacks = deferProfileResolution();

        Intent regularIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity regularActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(regularIntent));
        CriteriaHelper.pollUiThread(() -> deferredCallbacks.size() == 1);

        Profile primaryOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
        Intent otrIntent =
                createProfileTokenIntent(primaryOtrProfile, Intent.FLAG_ACTIVITY_SINGLE_TOP);
        // The profile of the first intent resolves only after the activity was relaunched for the
        // second intent.
        DownloadActivity otrActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.CREATED,
                        () ->
                                ThreadUtils.runOnUiThreadBlocking(
                                        () -> {
                                            InstrumentationRegistry.getInstrumentation()
                                                    .callActivityOnNewIntent(
                                                            regularActivity, otrIntent);
                                            deferredCallbacks.get(0).onResult(mRegularProfile);
                                        }));
        assertNotSame(regularActivity, otrActivity);
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> regularActivity.getProfileSupplier().get()));

        CriteriaHelper.pollUiThread(() -> deferredCallbacks.size() == 2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> deferredCallbacks.get(1).onResult(primaryOtrProfile));
        CriteriaHelper.pollUiThread(() -> otrActivity.getProfileSupplier().get() != null);
        assertEquals(
                primaryOtrProfile,
                ThreadUtils.runOnUiThreadBlocking(() -> otrActivity.getProfileSupplier().get()));
    }

    @Test
    @MediumTest
    public void testSingleTopNewIntentWithDifferentProfile_DoesNotCarryOverSearchText() {
        Profile primaryOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
        Intent otrIntent =
                createProfileTokenIntent(primaryOtrProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity otrActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(otrIntent));
        CriteriaHelper.pollUiThread(
                () -> !findEditTexts(otrActivity.findViewById(android.R.id.content)).isEmpty());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (EditText editText :
                            findEditTexts(otrActivity.findViewById(android.R.id.content))) {
                        editText.setText("off the record query");
                        assertEquals("off the record query", editText.getText().toString());
                    }
                });

        Intent regularIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_SINGLE_TOP);
        DownloadActivity regularActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.CREATED,
                        () -> otrActivity.startActivity(regularIntent));
        assertNotSame(otrActivity, regularActivity);
        ApplicationTestUtils.waitForActivityState(regularActivity, Stage.RESUMED);
        CriteriaHelper.pollUiThread(
                () -> !findEditTexts(regularActivity.findViewById(android.R.id.content)).isEmpty());
        assertEquals(
                mRegularProfile,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> regularActivity.getProfileSupplier().get()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (EditText editText :
                            findEditTexts(regularActivity.findViewById(android.R.id.content))) {
                        assertEquals("", editText.getText().toString());
                    }
                });
    }

    @Test
    @MediumTest
    public void testLegacyExtraOtrProfileId_ValidOtrResolves() {
        Profile primaryOtrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularProfile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
        Intent legacyIntent =
                new Intent(ContextUtils.getApplicationContext(), DownloadActivity.class);
        legacyIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        legacyIntent.putExtra(
                DownloadUtils.EXTRA_OTR_PROFILE_ID,
                OtrProfileId.serialize(primaryOtrProfile.getOtrProfileId()));

        DownloadActivity downloadActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(legacyIntent));
        CriteriaHelper.pollUiThread(() -> downloadActivity.getProfileSupplier().get() != null);
        assertEquals(
                primaryOtrProfile,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.getProfileSupplier().get()));
        CriteriaHelper.pollUiThread(
                () ->
                        ((ViewGroup) downloadActivity.findViewById(android.R.id.content))
                                        .getChildCount()
                                > 0);
        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> downloadActivity.isFinishing() || downloadActivity.isDestroyed()));
    }

    @Test
    @MediumTest
    public void testSingleTopNewIntentWithSameProfile_DoesNotRelaunch() {
        Intent regularIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_NEW_TASK);
        DownloadActivity regularActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        DownloadActivity.class,
                        Stage.RESUMED,
                        () -> ContextUtils.getApplicationContext().startActivity(regularIntent));
        CriteriaHelper.pollUiThread(() -> regularActivity.getProfileSupplier().get() != null);

        Intent sameProfileIntent =
                createProfileTokenIntent(mRegularProfile, Intent.FLAG_ACTIVITY_SINGLE_TOP);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        InstrumentationRegistry.getInstrumentation()
                                .callActivityOnNewIntent(regularActivity, sameProfileIntent));
        ThreadUtils.runOnUiThreadBlocking(() -> {});

        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> regularActivity.isFinishing() || regularActivity.isDestroyed()));
        assertEquals(
                mRegularProfile,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> regularActivity.getProfileSupplier().get()));
    }
}
