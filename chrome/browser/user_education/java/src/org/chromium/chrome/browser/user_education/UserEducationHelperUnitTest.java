// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.user_education;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;

import android.app.Activity;
import android.os.Handler;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.SnoozeAction;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.user_education.FeaturePromoClosedReason;
import org.chromium.ui.base.TestActivity;

import java.util.concurrent.TimeUnit;

/** Tests for {@link UserEducationHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
public class UserEducationHelperUnitTest {
    public @Rule MockitoRule mMockitoRule = MockitoJUnit.rule();

    private IphCommand mTestIphCommand1;
    private Activity mActivity;

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private Tracker mTracker;
    @Mock private Profile mProfile;
    @Captor private ArgumentCaptor<Callback<Boolean>> mInitCallbackCaptor;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        Mockito.when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        mTestIphCommand1 =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(), "TEST", 1, 1)
                        .build();
    }

    @After
    public void tearDown() {
        TextBubble.dismissBubbles();
    }

    @Test
    public void testConstructor_ProfileSupplier_DelayedInit() {
        TrackerFactory.setTrackerForTests(mTracker);
        SettableMonotonicObservableSupplier<Profile> profileSupplier =
                ObservableSuppliers.createMonotonic();
        UserEducationHelper educationHelper =
                new UserEducationHelper(new Activity(), profileSupplier, new Handler());
        educationHelper.requestShowIph(mTestIphCommand1);

        Mockito.verifyNoInteractions(mTracker);
        profileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mTracker).addOnInitializedCallback(Mockito.any());
    }

    @Test
    public void testConstructor_ProfileSupplier_EarlyInit() {
        TrackerFactory.setTrackerForTests(mTracker);
        SettableMonotonicObservableSupplier<Profile> profileSupplier =
                ObservableSuppliers.createMonotonic();
        profileSupplier.set(mProfile);
        UserEducationHelper educationHelper =
                new UserEducationHelper(new Activity(), profileSupplier, new Handler());
        educationHelper.requestShowIph(mTestIphCommand1);
        BaseRobolectricTestRule.runAllBackgroundAndUi();
        Mockito.verify(mTracker).addOnInitializedCallback(Mockito.any());
    }

    @Test
    public void testConstructor_Profile() {
        TrackerFactory.setTrackerForTests(mTracker);
        UserEducationHelper educationHelper =
                new UserEducationHelper(new Activity(), mProfile, new Handler());
        educationHelper.requestShowIph(mTestIphCommand1);
        Mockito.verify(mTracker).addOnInitializedCallback(Mockito.any());
    }

    @Test
    public void testDelayedDismissOnTouch() {
        TrackerFactory.setTrackerForTests(mTracker);
        TextBubble.setSkipShowCheckForTesting(true);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        doReturn(true).when(mTracker).shouldTriggerHelpUi("TEST");
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);

        IphCommand testIphCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setDelayedDismissOnTouch(200)
                        .setShowTextBubble(true)
                        .setAnchorView(anchor)
                        .build();
        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());

        mInitCallbackCaptor.getValue().onResult(true);
        TextBubble textBubble = educationHelper.getTextBubbleForTesting();
        assertFalse(textBubble.getDismissOnTouchInteractionForTesting());
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertTrue(textBubble.getDismissOnTouchInteractionForTesting());
        textBubble.onDismissForTesting(/* byInsideTouch= */ false);
    }

    @Test
    public void testEnableSnoozeMode() {
        TrackerFactory.setTrackerForTests(mTracker);
        TextBubble.setSkipShowCheckForTesting(true);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        doReturn(true).when(mTracker).shouldTriggerHelpUi("TEST");
        final String featureName = "TEST";
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);

        IphCommand testIphCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                featureName,
                                "test",
                                "test")
                        .setShowTextBubble(true)
                        .setAnchorView(anchor)
                        .setEnableSnoozeMode(true)
                        .build();

        // 1. Test dismiss by outside touch.
        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());

        mInitCallbackCaptor.getValue().onResult(true);
        TextBubble textBubble = educationHelper.getTextBubbleForTesting();
        textBubble.onDismissForTesting(/* byInsideTouch= */ false);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        Mockito.verify(mTracker).dismissedWithSnooze(featureName, SnoozeAction.SNOOZED);

        // 2. Test dismiss by inside touch.
        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker, Mockito.times(2))
                .addOnInitializedCallback(mInitCallbackCaptor.capture());

        mInitCallbackCaptor.getValue().onResult(true);
        textBubble = educationHelper.getTextBubbleForTesting();
        textBubble.onDismissForTesting(/* byInsideTouch= */ true);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        Mockito.verify(mTracker).dismissedWithSnooze(featureName, SnoozeAction.DISMISSED);
    }

    @Test
    public void testDismissHistogram_Dismiss() {
        TrackerFactory.setTrackerForTests(mTracker);
        TextBubble.setSkipShowCheckForTesting(true);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        doReturn(true).when(mTracker).shouldTriggerHelpUi("TEST");
        final String featureName = "TEST";
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);

        IphCommand testIphCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                featureName,
                                "test",
                                "test")
                        .setShowTextBubble(true)
                        .setAnchorView(anchor)
                        .build();

        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());

        mInitCallbackCaptor.getValue().onResult(true);
        TextBubble textBubble = educationHelper.getTextBubbleForTesting();

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "UserEducation.MessageAction." + featureName,
                                FeaturePromoClosedReason.DISMISS)
                        .build();

        textBubble.onDismissForTesting(/* byInsideTouch= */ true);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        watcher.assertExpected();
    }

    @Test
    public void testDismissHistogram_Timeout() {
        TrackerFactory.setTrackerForTests(mTracker);
        TextBubble.setSkipShowCheckForTesting(true);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        doReturn(true).when(mTracker).shouldTriggerHelpUi("TEST");
        final String featureName = "TEST";
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);

        IphCommand testIphCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                featureName,
                                "test",
                                "test")
                        .setShowTextBubble(true)
                        .setAnchorView(anchor)
                        .setAutoDismissTimeout(5000)
                        .build();

        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());

        mInitCallbackCaptor.getValue().onResult(true);
        TextBubble textBubble = educationHelper.getTextBubbleForTesting();

        // Advance the system clock by more than the 5 second timeout.
        ShadowSystemClock.advanceBy(6000, TimeUnit.MILLISECONDS);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "UserEducation.MessageAction." + featureName,
                                FeaturePromoClosedReason.TIMEOUT)
                        .build();

        textBubble.onDismissForTesting(/* byInsideTouch= */ false);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_BLUE_BUBBLE_COOLDOWN_GROUP
    })
    public void testFeatureProperties_CooldownEnabled() {
        TrackerFactory.setTrackerForTests(mTracker);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        IphCommand testIphCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                FeatureConstants.TAB_SWITCHER_BUTTON_FEATURE,
                                "test",
                                "test")
                        .setShowTextBubble(false)
                        .setAnchorView(new FrameLayout(mActivity))
                        .build();

        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());
        mInitCallbackCaptor.getValue().onResult(true);

        FeatureProperties expectedProps = new FeatureProperties(UiFormat.BLUE_BUBBLE);
        Mockito.verify(mTracker)
                .shouldTriggerHelpUi(FeatureConstants.TAB_SWITCHER_BUTTON_FEATURE, expectedProps);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_BLUE_BUBBLE_COOLDOWN_GROUP
    })
    public void testNonOnboardedFeature_UsesLegacyShouldTriggerHelpUi() {
        TrackerFactory.setTrackerForTests(mTracker);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        IphCommand testIphCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setShowTextBubble(false)
                        .setAnchorView(new FrameLayout(mActivity))
                        .build();

        educationHelper.requestShowIph(testIphCommand);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());
        mInitCallbackCaptor.getValue().onResult(true);

        Mockito.verify(mTracker).shouldTriggerHelpUi("TEST");
    }

    @Test
    public void testCancelPendingIphCancelsInFlightRequestForFeatureOnly() {
        TrackerFactory.setTrackerForTests(mTracker);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        Runnable onBlocked = Mockito.mock(Runnable.class);
        Runnable onOtherBlocked = Mockito.mock(Runnable.class);
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);
        IphCommand command =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setAnchorView(anchor)
                        .setOnNotShownCallback(onBlocked)
                        .build();
        IphCommand otherCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "OTHER",
                                "test",
                                "test")
                        .setShowTextBubble(false)
                        .setAnchorView(anchor)
                        .setOnNotShownCallback(onOtherBlocked)
                        .build();

        educationHelper.requestShowIph(command);
        educationHelper.requestShowIph(otherCommand);
        Mockito.verify(mTracker, Mockito.times(2))
                .addOnInitializedCallback(mInitCallbackCaptor.capture());

        // Dismissing a showing bubble or cancelling "TEST" does not cancel "OTHER".
        doReturn(true).when(mTracker).shouldTriggerHelpUi("OTHER");
        educationHelper.dismissTextBubble();
        educationHelper.cancelPendingIph("TEST");
        mInitCallbackCaptor.getAllValues().get(0).onResult(true);
        mInitCallbackCaptor.getAllValues().get(1).onResult(true);

        Mockito.verify(mTracker, Mockito.never()).shouldTriggerHelpUi("TEST");
        Mockito.verify(onBlocked).run();
        Mockito.verify(mTracker).shouldTriggerHelpUi("OTHER");
        Mockito.verifyNoInteractions(onOtherBlocked);

        // Subsequent request for "TEST" after cancelPendingIph() still triggers normally.
        IphCommand followUp =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setShowTextBubble(false)
                        .setAnchorView(anchor)
                        .build();
        educationHelper.requestShowIph(followUp);
        Mockito.verify(mTracker, Mockito.times(3))
                .addOnInitializedCallback(mInitCallbackCaptor.capture());
        mInitCallbackCaptor.getValue().onResult(true);
        Mockito.verify(mTracker).shouldTriggerHelpUi("TEST");
    }

    @Test
    public void testCancelPendingIphCancelsQueuedCommandsBeforeProfileSetForFeatureOnly() {
        TrackerFactory.setTrackerForTests(mTracker);
        SettableMonotonicObservableSupplier<Profile> profileSupplier =
                ObservableSuppliers.createMonotonic();
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, profileSupplier, new Handler());
        Runnable onBlocked = Mockito.mock(Runnable.class);
        Runnable onOtherBlocked = Mockito.mock(Runnable.class);
        Runnable onFollowUpBlocked = Mockito.mock(Runnable.class);
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);
        IphCommand command =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setAnchorView(anchor)
                        .setOnNotShownCallback(onBlocked)
                        .build();
        IphCommand otherCommand =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "OTHER",
                                "test",
                                "test")
                        .setShowTextBubble(false)
                        .setAnchorView(anchor)
                        .setOnNotShownCallback(onOtherBlocked)
                        .build();
        IphCommand followUp =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setShowTextBubble(false)
                        .setAnchorView(anchor)
                        .setOnNotShownCallback(onFollowUpBlocked)
                        .build();

        educationHelper.requestShowIph(command);
        educationHelper.requestShowIph(otherCommand);
        Mockito.verifyNoInteractions(onBlocked);
        Mockito.verifyNoInteractions(onOtherBlocked);

        educationHelper.dismissTextBubble();
        educationHelper.cancelPendingIph("TEST");
        Mockito.verify(onBlocked).run();
        Mockito.verifyNoInteractions(onOtherBlocked);

        // Uncancelled commands and requests queued after cancelPendingIph() replay on Profile set.
        doReturn(true).when(mTracker).shouldTriggerHelpUi("OTHER");
        doReturn(true).when(mTracker).shouldTriggerHelpUi("TEST");
        educationHelper.requestShowIph(followUp);
        profileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        Mockito.verify(mTracker, Mockito.times(2))
                .addOnInitializedCallback(mInitCallbackCaptor.capture());
        mInitCallbackCaptor.getAllValues().get(0).onResult(true);
        mInitCallbackCaptor.getAllValues().get(1).onResult(true);
        Mockito.verify(mTracker).shouldTriggerHelpUi("OTHER");
        Mockito.verify(mTracker).shouldTriggerHelpUi("TEST");
        Mockito.verifyNoInteractions(onOtherBlocked);
        Mockito.verifyNoInteractions(onFollowUpBlocked);
    }

    @Test
    public void testShowIphBlocksDetachedAnchorViewBeforeTriggeringTracker() {
        TrackerFactory.setTrackerForTests(mTracker);
        UserEducationHelper educationHelper =
                new UserEducationHelper(mActivity, mProfile, new Handler());
        Runnable onBlocked = Mockito.mock(Runnable.class);
        FrameLayout anchor = new FrameLayout(mActivity);
        mActivity.setContentView(anchor);
        IphCommand command =
                new IphCommandBuilder(
                                ContextUtils.getApplicationContext().getResources(),
                                "TEST",
                                "test",
                                "test")
                        .setAnchorView(anchor)
                        .setOnNotShownCallback(onBlocked)
                        .build();

        educationHelper.requestShowIph(command);
        Mockito.verify(mTracker).addOnInitializedCallback(mInitCallbackCaptor.capture());
        ((ViewGroup) anchor.getParent()).removeView(anchor);
        mInitCallbackCaptor.getValue().onResult(true);

        Mockito.verify(mTracker, Mockito.never()).shouldTriggerHelpUi(Mockito.any());
        Mockito.verify(onBlocked).run();
    }
}
