// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import androidx.activity.result.ActivityResult;
import androidx.fragment.app.FragmentActivity;
import androidx.lifecycle.Lifecycle;
import androidx.test.core.app.ActivityScenario;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowActivity.IntentForResult;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.ObserverList;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcherProvider;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.LifecycleObserver;
import org.chromium.chrome.browser.lifecycle.StartStopWithNativeObserver;
import org.chromium.chrome.browser.lifecycle.WindowFocusChangedObserver;
import org.chromium.chrome.browser.media.MediaCapturePickerHeadlessFragment.CaptureAction;
import org.chromium.chrome.browser.media.MediaCapturePickerManager.Delegate;
import org.chromium.chrome.browser.media.MediaCapturePickerManager.Params;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.media.capture.ScreenCapture;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;
import java.util.concurrent.TimeUnit;

/** Tests for MediaCapturePickerInvoker. */
@RunWith(BaseRobolectricTestRunner.class)
public class MediaCapturePickerInvokerTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Delegate mDelegate;
    @Mock private WebContents mTabWebContents;
    @Mock private MediaCaptureDevicesDispatcherAndroid.Natives mMediaCaptureJni;
    @Mock private Callback<Tab> mBringTabToFront;

    private Activity mActivity;
    private FakeMediaCapturePickerDelegate mPickerDelegate;

    private static class FakeLifecycleDispatcher implements ActivityLifecycleDispatcher {
        private final ObserverList<WindowFocusChangedObserver> mFocusObservers =
                new ObserverList<>();
        private final ObserverList<StartStopWithNativeObserver> mStartStopObservers =
                new ObserverList<>();
        private final ObserverList<DestroyObserver> mDestroyObservers = new ObserverList<>();

        @Override
        public void register(LifecycleObserver observer) {
            if (observer instanceof WindowFocusChangedObserver focusObserver) {
                mFocusObservers.addObserver(focusObserver);
            }
            if (observer instanceof StartStopWithNativeObserver startStopObserver) {
                mStartStopObservers.addObserver(startStopObserver);
            }
            if (observer instanceof DestroyObserver destroyObserver) {
                mDestroyObservers.addObserver(destroyObserver);
            }
        }

        @Override
        public void unregister(LifecycleObserver observer) {
            if (observer instanceof WindowFocusChangedObserver focusObserver) {
                mFocusObservers.removeObserver(focusObserver);
            }
            if (observer instanceof StartStopWithNativeObserver startStopObserver) {
                mStartStopObservers.removeObserver(startStopObserver);
            }
            if (observer instanceof DestroyObserver destroyObserver) {
                mDestroyObservers.removeObserver(destroyObserver);
            }
        }

        @Override
        public @ActivityState int getCurrentActivityState() {
            return ActivityState.RESUMED_WITH_NATIVE;
        }

        @Override
        public boolean isNativeInitializationFinished() {
            return true;
        }

        @Override
        public boolean isActivityFinishingOrDestroyed() {
            return false;
        }

        void dispatchWindowFocusChanged(boolean hasFocus) {
            for (WindowFocusChangedObserver observer : mFocusObservers) {
                observer.onWindowFocusChanged(hasFocus);
            }
        }

        void dispatchStopWithNative() {
            for (StartStopWithNativeObserver observer : mStartStopObservers) {
                observer.onStopWithNative();
            }
        }

        void dispatchDestroy() {
            for (DestroyObserver observer : mDestroyObservers) {
                observer.onDestroy();
            }
        }

        boolean hasRegisteredObservers() {
            return !mFocusObservers.isEmpty()
                    || !mStartStopObservers.isEmpty()
                    || !mDestroyObservers.isEmpty();
        }
    }

    public static class LifecycleTestActivity extends FragmentActivity
            implements ActivityLifecycleDispatcherProvider {
        private final FakeLifecycleDispatcher mLifecycleDispatcher = new FakeLifecycleDispatcher();
        private boolean mHasWindowFocus;

        void setHasWindowFocus(boolean hasFocus) {
            mHasWindowFocus = hasFocus;
        }

        FakeLifecycleDispatcher getFakeLifecycleDispatcher() {
            return mLifecycleDispatcher;
        }

        @Override
        public boolean hasWindowFocus() {
            return mHasWindowFocus;
        }

        @Override
        public ActivityLifecycleDispatcher getLifecycleDispatcher() {
            return mLifecycleDispatcher;
        }
    }

    private static class FakeMediaCapturePickerDelegate implements MediaCapturePickerDelegate {
        private Intent mIntent;
        private Tab mTab;
        private boolean mShouldShareAudio;
        private WebContents mStartedWebContents;
        private WebContents mStoppedWebContents;
        private WebContents mFinishedWebContents;

        @Override
        public Intent createScreenCaptureIntent(Context context, Params params, Delegate delegate) {
            return mIntent;
        }

        @Override
        public Tab getPickedTab() {
            return mTab;
        }

        @Override
        public boolean shouldShareAudio() {
            return mShouldShareAudio;
        }

        @Override
        public void startAppContentMediaProjection(WebContents webContents, ActivityResult result) {
            mStartedWebContents = webContents;
            // Mirror the real implementation: starting the projection consumes the pending
            // selection, after which getPickedTab()/shouldShareAudio() are no longer valid.
            mTab = null;
            mShouldShareAudio = false;
        }

        @Override
        public void stopAppContentMediaProjection(WebContents webContents) {
            mStoppedWebContents = webContents;
        }

        @Override
        public void onFinish(WebContents webContents) {
            mFinishedWebContents = webContents;
        }

        private WebContents getStartedWebContents() {
            return mStartedWebContents;
        }

        private WebContents getStoppedWebContents() {
            return mStoppedWebContents;
        }

        private WebContents getFinishedWebContents() {
            return mFinishedWebContents;
        }

        private void setIntent(Intent intent) {
            mIntent = intent;
        }

        private void setPickedTab(Tab tab) {
            mTab = tab;
        }

        public void setShouldShareAudio(boolean shouldShareAudio) {
            mShouldShareAudio = shouldShareAudio;
        }
    }

    private static MediaCapturePickerManager.Params mediaCaptureParams() {
        return new MediaCapturePickerManager.Params(
                mock(WebContents.class),
                "",
                "",
                /* requestAudio= */ false,
                /* excludeSystemAudio= */ false,
                /* windowAudioPreference= */ 0,
                /* preferredDisplaySurface= */ 0,
                true,
                /* excludeSelfBrowserSurface= */ false,
                /* excludeMonitorTypeSurfaces= */ false,
                AllowedScreenCaptureLevel.DESKTOP);
    }

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        mPickerDelegate = new FakeMediaCapturePickerDelegate();
        ServiceLoaderUtil.setInstanceForTesting(MediaCapturePickerDelegate.class, mPickerDelegate);
        MediaCapturePickerManager.setBringTabToFrontCallbackForTesting(mBringTabToFront);
        MediaCaptureDevicesDispatcherAndroidJni.setInstanceForTesting(mMediaCaptureJni);
    }

    @After
    public void tearDown() {
        ScreenCapture.resetStaticStateForTesting();
        MediaCapturePickerHeadlessFragment.sNextDelegates.clear();
    }

    /** The delegate of the prompt currently showing in {@link #mActivity}'s window. */
    private MediaCapturePickerHeadlessFragment.Delegate pendingDelegate() {
        return MediaCapturePickerHeadlessFragment.sNextDelegates.get(mActivity.getTaskId());
    }

    @Test
    public void testShow_cancel() {
        mPickerDelegate.setIntent(new Intent());
        MediaCapturePickerInvoker.show(mActivity, mediaCaptureParams(), mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_CANCELLED,
                        new ActivityResult(Activity.RESULT_CANCELED, null));
        verify(mDelegate).onCancel();
    }

    @Test
    public void testShow_tabWithAudio() {
        Tab tab = mock(Tab.class);
        doReturn(mTabWebContents).when(tab).getWebContents();

        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        mPickerDelegate.setShouldShareAudio(true);
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(tab).loadIfNeeded(/* forceBackingSize= */ true);
        assertEquals(params.webContents, mPickerDelegate.getStartedWebContents());
        verify(mDelegate).onPickTab(mTabWebContents, true);
    }

    @Test
    public void testShow_tabWithoutAudio() {
        Tab tab = mock(Tab.class);
        doReturn(mTabWebContents).when(tab).getWebContents();

        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        mPickerDelegate.setShouldShareAudio(false);
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(tab).loadIfNeeded(/* forceBackingSize= */ true);
        assertEquals(params.webContents, mPickerDelegate.getStartedWebContents());
        verify(mDelegate).onPickTab(mTabWebContents, false);
    }

    @Test
    public void testShow_pickedTabClosingCancelled() {
        Tab tab = mock(Tab.class);
        doReturn(true).when(tab).isClosing();
        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(mDelegate).onCancel();
        verify(tab, never()).loadIfNeeded(anyBoolean());
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
    }

    @Test
    public void testShow_blockedCancelsBeforePrompt() {
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        doReturn(true).when(mMediaCaptureJni).isMediaCaptureBlocked(params.webContents);

        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);

        verify(mDelegate).onCancel();
        assertNull(pendingDelegate());
    }

    /** A picked tab that this request's filter excludes is not shared. */
    @Test
    public void testShow_pickedTabExcludedByFilter() {
        var resultWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Media.MediaCapture.UI.Android.Picker.Result",
                        MediaCapturePickerManager.Result.CANCELLED);
        Tab tab = mock(Tab.class);
        doReturn(mTabWebContents).when(tab).getWebContents();
        doReturn(true).when(mDelegate).shouldFilterWebContents(mTabWebContents);

        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));

        verify(mDelegate).onCancel();
        verify(mDelegate, never()).onPickTab(any(), anyBoolean());
        verify(mDelegate, never()).onPickWindow();
        assertNull(mPickerDelegate.getStartedWebContents());
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
        resultWatcher.assertExpected();
    }

    /** A picked tab with no WebContents, e.g. closed after it was picked, is not shared. */
    @Test
    public void testShow_pickedTabWithoutWebContents() {
        Tab tab = mock(Tab.class);
        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));

        verify(mDelegate).onCancel();
        verify(mDelegate, never()).onPickTab(any(), anyBoolean());
        assertNull(mPickerDelegate.getStartedWebContents());
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
    }

    @Test
    public void testShow_window() {
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(mDelegate).onPickWindow();
        assertEquals(params.webContents, mPickerDelegate.getStoppedWebContents());
    }

    @Test
    public void testShow_screen() {
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_SCREEN,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(mDelegate).onPickScreen();
        assertEquals(params.webContents, mPickerDelegate.getStoppedWebContents());
    }

    /**
     * Regression test: the Activity is recreated (e.g. ChromeActivity#recreate() on a tablet-mode
     * or night-mode change) while the system prompt is showing. The restored fragment is a new
     * instance; the result must still reach the delegate of the request that launched the prompt.
     */
    @Test
    public void testShow_activityRecreatedWhilePromptShowing() {
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        MediaCapturePickerHeadlessFragment fragmentBefore =
                MediaCapturePickerHeadlessFragment.getInstance((FragmentActivity) mActivity);
        IntentForResult launched = shadowOf(mActivity).getNextStartedActivityForResult();
        assertNotNull(launched);

        ActivityScenario<TestActivity> scenario = mActivityScenarioRule.getScenario();
        scenario.recreate();
        scenario.onActivity(activity -> mActivity = activity);
        assertNotSame(
                fragmentBefore,
                MediaCapturePickerHeadlessFragment.getInstance((FragmentActivity) mActivity));
        verify(mDelegate, never()).onCancel();
        assertNull(mPickerDelegate.getFinishedWebContents());

        // Same path as Activity#onActivityResult -> ActivityResultRegistry#dispatchResult.
        ((FragmentActivity) mActivity)
                .getActivityResultRegistry()
                .dispatchResult(launched.requestCode, Activity.RESULT_OK, new Intent());

        verify(mDelegate).onPickWindow();
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
    }

    /**
     * Closing the window while its prompt is showing cancels the request and finishes the picker.
     */
    @Test
    public void testShow_windowClosedWhilePromptShowing() {
        var resultWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Media.MediaCapture.UI.Android.Picker.Result",
                        MediaCapturePickerManager.Result.CANCELLED);
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        assertNotNull(pendingDelegate());

        // finish() then destroy: onDestroy() runs with isFinishing() == true.
        mActivity.finish();
        mActivityScenarioRule.getScenario().moveToState(Lifecycle.State.DESTROYED);

        assertNull(pendingDelegate());
        verify(mDelegate).onCancel();
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
        resultWatcher.assertExpected();
    }

    /**
     * An Activity destroyed for a reason other than recreation (no relaunch pending) also cancels
     * the request and finishes the picker, even if it is not finishing.
     */
    @Test
    public void testShow_activityDestroyedWhilePromptShowing() {
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        assertNotNull(pendingDelegate());

        // Destroy without finish() and without recreate(): isChangingConfigurations() is false.
        mActivityScenarioRule.getScenario().moveToState(Lifecycle.State.DESTROYED);

        assertNull(pendingDelegate());
        verify(mDelegate).onCancel();
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
    }

    /**
     * If the requesting tab closes while the system prompt is open, a positive picker result
     * cancels cleanly and finishes the picker instead of starting a projection with no requester.
     */
    @Test
    public void testShow_requestingWebContentsDestroyedBeforeResult() {
        var resultWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Media.MediaCapture.UI.Android.Picker.Result",
                        MediaCapturePickerManager.Result.CANCELLED);
        Tab tab = mock(Tab.class);
        doReturn(mTabWebContents).when(tab).getWebContents();
        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);

        doReturn(true).when(params.webContents).isDestroyed();
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));

        verify(mDelegate).onCancel();
        verify(mDelegate, never()).onPickTab(any(), anyBoolean());
        verify(mDelegate, never()).onPickWindow();
        assertNull(mPickerDelegate.getStartedWebContents());
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
        resultWatcher.assertExpected();
    }

    /**
     * If the capture request is torn down while its WebContents stays alive (e.g. frame navigation
     * or iframe detach), a positive picker result cancels cleanly instead of arming ScreenCapture
     * or starting an orphaned projection.
     */
    @Test
    public void testShow_requestDestroyedBeforeResult() {
        var resultWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Media.MediaCapture.UI.Android.Picker.Result",
                        MediaCapturePickerManager.Result.CANCELLED);
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);
        IntentForResult launched = shadowOf(mActivity).getNextStartedActivityForResult();
        assertNotNull(launched);

        doReturn(true).when(mDelegate).isRequestDestroyed();
        ((FragmentActivity) mActivity)
                .getActivityResultRegistry()
                .dispatchResult(launched.requestCode, Activity.RESULT_OK, new Intent());

        verify(mDelegate).onCancel();
        verify(mDelegate, never()).onPickWindow();
        assertNull(mPickerDelegate.getStartedWebContents());
        assertNull(mPickerDelegate.getStoppedWebContents());
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
        resultWatcher.assertExpected();

        // A subsequent window capture must succeed without hitting stale ScreenCapture pick state.
        Delegate nextDelegate = mock(Delegate.class);
        MediaCapturePickerInvoker.show(mActivity, mediaCaptureParams(), nextDelegate);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(nextDelegate).onPickWindow();
    }

    /** A second request from the same window while its prompt is showing is cancelled. */
    @Test
    public void testShow_secondRequestWhilePromptShowingIsCancelled() {
        mPickerDelegate.setIntent(new Intent());
        Delegate secondDelegate = mock(Delegate.class);

        MediaCapturePickerInvoker.show(mActivity, mediaCaptureParams(), mDelegate);
        MediaCapturePickerInvoker.show(mActivity, mediaCaptureParams(), secondDelegate);

        // The second request is cancelled right away and no second prompt is launched.
        verify(secondDelegate).onCancel();
        verify(mDelegate, never()).onCancel();
        assertNotNull(shadowOf(mActivity).getNextStartedActivityForResult());
        assertNull(shadowOf(mActivity).getNextStartedActivityForResult());

        // The first request still completes normally.
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));
        verify(mDelegate).onPickWindow();
    }

    @Test
    public void testShow_requestingWebContentsBlockedCancelled() {
        var resultWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Media.MediaCapture.UI.Android.Picker.Result",
                        MediaCapturePickerManager.Result.CANCELLED);
        mPickerDelegate.setIntent(new Intent());
        Params params = mediaCaptureParams();
        MediaCapturePickerInvoker.show(mActivity, params, mDelegate);

        doReturn(true).when(mMediaCaptureJni).isMediaCaptureBlocked(params.webContents);
        pendingDelegate()
                .onPicked(
                        mActivity,
                        CaptureAction.CAPTURE_WINDOW,
                        new ActivityResult(Activity.RESULT_OK, new Intent()));

        verify(mDelegate).onCancel();
        verify(mDelegate, never()).onPickWindow();
        assertEquals(params.webContents, mPickerDelegate.getFinishedWebContents());
        resultWatcher.assertExpected();
    }

    private Tab mockPickedTab(@Nullable Activity ownerActivity) {
        Tab tab = mock(Tab.class);
        doReturn(mTabWebContents).when(tab).getWebContents();
        if (ownerActivity != null) {
            WindowAndroid tabWindow = mock(WindowAndroid.class);
            doReturn(new WeakReference<>(ownerActivity)).when(tabWindow).getActivity();
            doReturn(tabWindow).when(tab).getWindowAndroid();
        }
        return tab;
    }

    private LifecycleTestActivity buildLifecycleHost(boolean hasWindowFocus) {
        LifecycleTestActivity hostActivity =
                Robolectric.buildActivity(LifecycleTestActivity.class).setup().get();
        hostActivity.setHasWindowFocus(hasWindowFocus);
        return hostActivity;
    }

    private void showAndDispatchOk(LifecycleTestActivity hostActivity, Params params, Tab tab) {
        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);
        MediaCapturePickerInvoker.show(hostActivity, params, mDelegate);
        IntentForResult launched = shadowOf(hostActivity).getNextStartedActivityForResult();
        assertNotNull(launched);
        hostActivity
                .getActivityResultRegistry()
                .dispatchResult(launched.requestCode, Activity.RESULT_OK, new Intent());
    }

    @Test
    public void testShow_tabDeferBringToFrontUntilWindowFocus() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);
        Params params = mediaCaptureParams();

        showAndDispatchOk(hostActivity, params, tab);

        // Projection and delegate hand-off run immediately; bringTabToFront waits for window focus.
        assertEquals(params.webContents, mPickerDelegate.getStartedWebContents());
        verify(mDelegate).onPickTab(mTabWebContents, false);
        verify(mBringTabToFront, never()).onResult(any());
        assertTrue(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(false);
        verify(mBringTabToFront, never()).onResult(any());

        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);
        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        // The timeout must not trigger a second call after focus already fired.
        ShadowLooper.idleMainLooper(
                MediaCapturePickerInvoker.BRING_TO_FRONT_FOCUS_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        verify(mBringTabToFront, times(1)).onResult(tab);
    }

    @Test
    public void testShow_tabDeferBringToFrontTimeoutFallback() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);

        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        ShadowLooper.idleMainLooper(
                MediaCapturePickerInvoker.BRING_TO_FRONT_FOCUS_TIMEOUT_MS - 1,
                TimeUnit.MILLISECONDS);
        verify(mBringTabToFront, never()).onResult(any());

        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        // Late window focus must not trigger a duplicate call.
        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);
        verify(mBringTabToFront, times(1)).onResult(tab);
    }

    @Test
    public void testShow_tabBringToFrontImmediateWhenWindowAlreadyFocused() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ true);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);

        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabBringToFrontImmediateWhenSameWindow() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ hostActivity);

        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.MEDIA_CAPTURE_DEFER_BRING_TAB_TO_FRONT)
    public void testShow_tabBringToFrontImmediateWhenDeferFeatureDisabled() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);

        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabDeferBringToFrontIgnoresSameTurnHostStop() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);
        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        // The stop that comes with result delivery to a stopped host must not cancel the deferral.
        hostActivity.getFakeLifecycleDispatcher().dispatchStopWithNative();
        assertTrue(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);
        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabDeferBringToFrontCancelledOnHostStop() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        showAndDispatchOk(
                hostActivity, mediaCaptureParams(), mockPickedTab(/* ownerActivity= */ mActivity));
        assertTrue(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        // Run the arming task so that the next stop counts as the user leaving the host.
        ShadowLooper.idleMainLooper();
        hostActivity.getFakeLifecycleDispatcher().dispatchStopWithNative();
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        ShadowLooper.idleMainLooper(
                MediaCapturePickerInvoker.BRING_TO_FRONT_FOCUS_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        verify(mBringTabToFront, never()).onResult(any());
    }

    @Test
    public void testShow_tabDeferBringToFrontCancelledOnHostDestroy() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        showAndDispatchOk(
                hostActivity, mediaCaptureParams(), mockPickedTab(/* ownerActivity= */ mActivity));
        assertTrue(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        hostActivity.getFakeLifecycleDispatcher().dispatchDestroy();
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());

        ShadowLooper.idleMainLooper(
                MediaCapturePickerInvoker.BRING_TO_FRONT_FOCUS_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        verify(mBringTabToFront, never()).onResult(any());
    }

    @Test
    public void testShow_tabDeferBringToFrontSkippedWhenHostAlreadyFinishing() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);
        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);

        MediaCapturePickerInvoker.show(hostActivity, mediaCaptureParams(), mDelegate);
        IntentForResult launched = shadowOf(hostActivity).getNextStartedActivityForResult();
        assertNotNull(launched);

        hostActivity.finish();
        hostActivity
                .getActivityResultRegistry()
                .dispatchResult(launched.requestCode, Activity.RESULT_OK, new Intent());

        verify(mDelegate).onPickTab(mTabWebContents, false);
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
        ShadowLooper.idleMainLooper(
                MediaCapturePickerInvoker.BRING_TO_FRONT_FOCUS_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        verify(mBringTabToFront, never()).onResult(any());
    }

    @Test
    public void testShow_tabDeferBringToFrontSuppressedWhenHostFinishing() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        showAndDispatchOk(
                hostActivity, mediaCaptureParams(), mockPickedTab(/* ownerActivity= */ mActivity));

        hostActivity.finish();
        ShadowLooper.idleMainLooper(
                MediaCapturePickerInvoker.BRING_TO_FRONT_FOCUS_TIMEOUT_MS, TimeUnit.MILLISECONDS);

        verify(mBringTabToFront, never()).onResult(any());
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabDeferBringToFrontSuppressedWhenTabDestroyed() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);
        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        doReturn(true).when(tab).isDestroyed();
        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);

        verify(mBringTabToFront, never()).onResult(any());
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabDeferBringToFrontSuppressedWhenTabClosing() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);
        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        doReturn(true).when(tab).isClosing();
        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);

        verify(mBringTabToFront, never()).onResult(any());
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabDeferBringToFrontSuppressedWhenTabWindowNull() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        // A tab with no window is deferred, then dropped instead of crashing in bringTabToFront().
        Tab tab = mockPickedTab(/* ownerActivity= */ null);
        showAndDispatchOk(hostActivity, mediaCaptureParams(), tab);

        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);

        verify(mBringTabToFront, never()).onResult(any());
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabDeferBringToFrontSuppressedWhenRequesterDestroyed() {
        LifecycleTestActivity hostActivity = buildLifecycleHost(/* hasWindowFocus= */ false);
        Params params = mediaCaptureParams();
        showAndDispatchOk(hostActivity, params, mockPickedTab(/* ownerActivity= */ mActivity));

        doReturn(true).when(params.webContents).isDestroyed();
        hostActivity.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);

        verify(mBringTabToFront, never()).onResult(any());
        assertFalse(hostActivity.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }

    @Test
    public void testShow_tabRecreatedWhilePromptShowing_observesRecreatedActivityFocus() {
        ActivityController<LifecycleTestActivity> controller =
                Robolectric.buildActivity(LifecycleTestActivity.class).setup();
        LifecycleTestActivity activityBefore = controller.get();
        activityBefore.setHasWindowFocus(false);

        Tab tab = mockPickedTab(/* ownerActivity= */ mActivity);
        mPickerDelegate.setIntent(new Intent());
        mPickerDelegate.setPickedTab(tab);

        MediaCapturePickerInvoker.show(activityBefore, mediaCaptureParams(), mDelegate);
        IntentForResult launched = shadowOf(activityBefore).getNextStartedActivityForResult();
        assertNotNull(launched);

        controller.recreate();
        LifecycleTestActivity activityAfter = controller.get();
        assertNotSame(activityBefore, activityAfter);
        activityAfter.setHasWindowFocus(false);

        activityAfter
                .getActivityResultRegistry()
                .dispatchResult(launched.requestCode, Activity.RESULT_OK, new Intent());

        assertFalse(activityBefore.getFakeLifecycleDispatcher().hasRegisteredObservers());
        assertTrue(activityAfter.getFakeLifecycleDispatcher().hasRegisteredObservers());
        verify(mBringTabToFront, never()).onResult(any());

        activityAfter.getFakeLifecycleDispatcher().dispatchWindowFocusChanged(true);
        verify(mBringTabToFront, times(1)).onResult(tab);
        assertFalse(activityAfter.getFakeLifecycleDispatcher().hasRegisteredObservers());
    }
}
