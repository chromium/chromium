// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentSender;
import android.content.IntentSender.SendIntentException;
import android.os.Build;

import androidx.annotation.Nullable;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity.IntentForResult;
import org.robolectric.shadows.ShadowApplication;
import org.robolectric.shadows.ShadowPendingIntent;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.browser_ui.share.ShareHelper.TargetChosenReceiver;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.browser_ui.share.ShareParams.TargetChosenCallback;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.WindowAndroid;

/**
 * Robolectric test testing share functionality in multi-instance scenarios. Focusing testing
 * whether related broadcast receivers are registered / unregistered correctly in multi-instance
 * mode.
 */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowPendingIntent.class})
public class ShareHelperMultiInstanceUnitTest {
    private static final ComponentName COMPONENT_NAME_1 = new ComponentName("package", "one");
    private static final ComponentName COMPONENT_NAME_2 = new ComponentName("package", "two");

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ShareHistoryBridge.Natives mShareHistoryBridgeJni;

    private TestProfile mProfile;
    private SingleWindowTestInstance mWindowFoo;
    private SingleWindowTestInstance mWindowBar;

    @Before
    public void setup() {
        ShareHistoryBridgeJni.setInstanceForTesting(mShareHistoryBridgeJni);
        mProfile = TestProfile.createRegular();
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        mWindowFoo = new SingleWindowTestInstance(1, mProfile);
        mWindowBar = new SingleWindowTestInstance(2, mProfile);
    }

    @After
    public void tearDown() {
        RobolectricUtil.runAllBackgroundAndUi();
        mWindowBar.closeWindow();
        mWindowFoo.closeWindow();
    }

    @Test
    public void shareInTwoWindow_FinishInOrder() throws SendIntentException {
        mWindowFoo.startShare().verifyCallbackNotCalled();
        mWindowBar.startShare().verifyCallbackNotCalled();
        mWindowFoo.completeShareWithComponent(COMPONENT_NAME_1).verifyCallbackState();
        mWindowBar
                .verifyCallbackNotCalled()
                .completeShareWithComponent(COMPONENT_NAME_2)
                .verifyCallbackState();
        assertLastComponentRecorded(COMPONENT_NAME_2);
    }

    @Test
    public void shareInTwoWindow_FinishInReverseOrder() throws SendIntentException {
        mWindowFoo.startShare();
        mWindowBar
                .startShare()
                .verifyCallbackNotCalled()
                .completeShareWithComponent(COMPONENT_NAME_2)
                .verifyCallbackState();
        mWindowFoo
                .verifyCallbackNotCalled()
                .completeShareWithComponent(COMPONENT_NAME_1)
                .verifyCallbackState();
        assertLastComponentRecorded(COMPONENT_NAME_1);
    }

    @Test
    public void shareInTwoWindow_FinishFirstThenCancelSecond() throws SendIntentException {
        mWindowFoo.startShare();
        mWindowBar.startShare();
        mWindowFoo.completeShareWithComponent(COMPONENT_NAME_1).verifyCallbackState();
        mWindowBar.cancelShare().verifyCallbackState();
        assertLastComponentRecorded(COMPONENT_NAME_1);
    }

    @Test
    public void shareInTwoWindow_FinishSecondThenCancelFirst() throws SendIntentException {
        mWindowFoo.startShare();
        mWindowBar.startShare().completeShareWithComponent(COMPONENT_NAME_2).verifyCallbackState();
        mWindowFoo.cancelShare().verifyCallbackState();

        assertLastComponentRecorded(COMPONENT_NAME_2);
    }

    @Test
    public void shareInTwoWindow_CancelFirstFinishSecond() throws SendIntentException {
        mWindowFoo.startShare();
        mWindowBar.startShare();
        mWindowFoo.cancelShare().verifyCallbackState();
        mWindowBar.completeShareWithComponent(COMPONENT_NAME_2).verifyCallbackState();

        assertLastComponentRecorded(COMPONENT_NAME_2);
    }

    @Test
    public void shareInTwoWindow_KillFirstWindowThenCompleteSecond() throws SendIntentException {
        mWindowFoo.startShare();
        mWindowBar.startShare();
        mWindowFoo.closeWindow().verifyCallbackCanceled();
        mWindowBar
                .verifyCallbackNotCalled()
                .completeShareWithComponent(COMPONENT_NAME_2)
                .verifyCallbackState()
                .closeWindow();
        assertLastComponentRecorded(COMPONENT_NAME_2);
    }

    @Test
    public void shareInTwoWindow_KillSecondWindowThenCompleteFirst() throws SendIntentException {
        mWindowFoo.startShare();
        mWindowBar.startShare().closeWindow().verifyCallbackCanceled();
        mWindowFoo
                .verifyCallbackNotCalled()
                .completeShareWithComponent(COMPONENT_NAME_1)
                .verifyCallbackState()
                .closeWindow();
        assertLastComponentRecorded(COMPONENT_NAME_1);
    }

    private void assertLastComponentRecorded(ComponentName expected) {
        assertEquals(
                "Last saved component name is different.",
                expected,
                ShareHelper.getLastShareComponentName(mProfile));
    }

    private static class TestTargetChosenCallback implements TargetChosenCallback {
        public boolean onTargetChosenCalled;
        public boolean onCancelCalled;

        @Override
        public void onTargetChosen(ComponentName chosenComponent) {
            onTargetChosenCalled = true;
        }

        @Override
        public void onCancel() {
            onCancelCalled = true;
        }

        public boolean isValid() {
            return (onTargetChosenCalled || onCancelCalled)
                    && (onTargetChosenCalled ^ onCancelCalled);
        }
    }

    /** Robolectric always returns 0 from getTaskId(), so allow each window to have its own. */
    private static class TestSubActivity extends Activity {
        private int mTaskId;

        @Override
        public int getTaskId() {
            return mTaskId;
        }
    }

    /** Class that simulate the share journey. */
    private static class SingleWindowTestInstance {
        private final ActivityController<TestSubActivity> mActivityController;
        private final WindowAndroid mWindow;
        private final IntentRequestTracker mIntentRequestTracker;
        private final TestTargetChosenCallback mCallback = new TestTargetChosenCallback();
        private final TestSubActivity mActivity;
        private final TestProfile mProfile;

        @Nullable private IntentForResult mShareIntent;
        private boolean mClosed;

        public SingleWindowTestInstance(int taskId, TestProfile profile) {
            mProfile = profile;
            mActivityController = Robolectric.buildActivity(TestSubActivity.class);
            mActivity = mActivityController.get();
            mActivity.mTaskId = taskId;
            mActivityController.create().start();
            mIntentRequestTracker = IntentRequestTracker.createFromActivity(mActivity);
            mWindow =
                    new ActivityWindowAndroid(
                            mActivity,
                            /* listenToActivityState= */ false,
                            mIntentRequestTracker,
                            /* insetObserver= */ null,
                            /* occlusionTrackingAllowed= */ true);
        }

        public SingleWindowTestInstance startShare() {
            ShareHelper.shareWithSystemShareSheetUi(getTextParams(), mProfile, true);
            RobolectricUtil.runAllBackgroundAndUi();

            mShareIntent = Shadows.shadowOf(mActivity).peekNextStartedActivityForResult();
            assertNotNull("Share activity is not launched.", mShareIntent);
            assertTrue("Share receiver is not registered.", isShareReceiverRegistered());
            return this;
        }

        public SingleWindowTestInstance completeShareWithComponent(ComponentName componentName)
                throws SendIntentException {
            assertThat(mShareIntent).isNotNull();
            Intent sendBackIntent =
                    new Intent().putExtra(Intent.EXTRA_CHOSEN_COMPONENT, componentName);
            String extraKey =
                    Build.VERSION.SDK_INT >= 35
                            ? Intent.EXTRA_CHOOSER_RESULT_INTENT_SENDER
                            : Intent.EXTRA_CHOSEN_COMPONENT_INTENT_SENDER;
            IntentSender sender = mShareIntent.intent.getParcelableExtra(extraKey);
            sender.sendIntent(
                    mActivity.getApplicationContext(),
                    Activity.RESULT_OK,
                    sendBackIntent,
                    null,
                    null);
            RobolectricUtil.runAllBackgroundAndUi();
            return this;
        }

        public SingleWindowTestInstance cancelShare() throws SendIntentException {
            assertThat(mShareIntent).isNotNull();

            mIntentRequestTracker.onActivityResult(
                    mShareIntent.requestCode, Activity.RESULT_CANCELED, null);
            RobolectricUtil.runAllBackgroundAndUi();
            return this;
        }

        public SingleWindowTestInstance verifyCallbackNotCalled() {
            assertFalse(
                    "Callback should not be called.",
                    mCallback.onTargetChosenCalled || mCallback.onCancelCalled);
            return this;
        }

        public SingleWindowTestInstance verifyCallbackState() {
            assertTrue("Callback is not in a valid state when share ends.", mCallback.isValid());
            assertFalse("Share receiver is not unregistered.", isShareReceiverRegistered());
            return this;
        }

        public SingleWindowTestInstance verifyCallbackCanceled() {
            assertTrue("Callback onCancel should be called.", mCallback.onCancelCalled);
            assertFalse("Share receiver is not unregistered.", isShareReceiverRegistered());
            return this;
        }

        public SingleWindowTestInstance closeWindow() {
            if (mClosed) return this;

            mClosed = true;
            mWindow.destroy();
            mActivity.finish();
            mActivityController.stop().destroy();
            RobolectricUtil.runAllBackgroundAndUi();

            return this;
        }

        /** Returns whether the share TargetChosenReceiver for this window's task is registered. */
        private boolean isShareReceiverRegistered() {
            String action =
                    mActivity.getPackageName()
                            + "/"
                            + TargetChosenReceiver.class.getName()
                            + mActivity.getTaskId()
                            + "_ACTION";
            for (ShadowApplication.Wrapper wrapper :
                    Shadows.shadowOf(mActivity.getApplication()).getRegisteredReceivers()) {
                if (wrapper.getIntentFilter().hasAction(action)) return true;
            }
            return false;
        }

        private ShareParams getTextParams() {
            return new ShareParams.Builder(mWindow, "title", "")
                    .setText("text")
                    .setCallback(mCallback)
                    .setBypassFixingWebDistillerUrl(true)
                    .build();
        }
    }
}
