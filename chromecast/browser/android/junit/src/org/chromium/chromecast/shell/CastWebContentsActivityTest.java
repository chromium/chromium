// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chromecast.shell;

import static android.os.Looper.getMainLooper;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.ActivityManager;
import android.app.Application;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.media.AudioManager;
import android.net.Uri;
import android.os.PatternMatcher;
import android.os.PowerManager;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Window;
import android.view.WindowManager;

import androidx.localbroadcastmanager.content.LocalBroadcastManager;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowActivityManager;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowPackageManager;
import org.robolectric.shadows.ShadowPowerManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chromecast.base.Cell;
import org.chromium.chromecast.base.Observer;
import org.chromium.chromecast.base.OwnedScope;
import org.chromium.chromecast.base.Scope;
import org.chromium.chromecast.base.Unit;
import org.chromium.chromecast.shell.CastWebContentsActivity.MediaPlaying;
import org.chromium.content_public.browser.JavaScriptCallback;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;

/**
 * Tests for CastWebContentsActivity.
 *
 * <p>TODO(sanfin): Add more tests.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class CastWebContentsActivityTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    /**
     * A custom Resources wrapper that intentionally throws NotFoundException for back_pressed.js.
     */
    private static class BrokenResources extends android.content.res.Resources {
        public BrokenResources(android.content.res.Resources res) {
            super(res.getAssets(), res.getDisplayMetrics(), res.getConfiguration());
        }

        @Override
        public java.io.InputStream openRawResource(int id)
                throws android.content.res.Resources.NotFoundException {
            if (id == R.raw.back_pressed) {
                throw new android.content.res.Resources.NotFoundException(
                        "Intentional failure for testing");
            }
            return super.openRawResource(id);
        }
    }

    /** Activity test subclass that provides our BrokenResources. */
    public static class CastWebContentsActivityWithBrokenResources extends CastWebContentsActivity {
        @Override
        public android.content.res.Resources getResources() {
            return new BrokenResources(super.getResources());
        }
    }

    /** Activity test subclass that counts calls to finishAndRemoveTask. */
    public static class CastWebContentsActivityWithFinishCounter extends CastWebContentsActivity {
        private int mFinishAndRemoveTaskCount;

        @Override
        public void finishAndRemoveTask() {
            mFinishAndRemoveTaskCount++;
            super.finishAndRemoveTask();
        }

        public int getFinishAndRemoveTaskCount() {
            return mFinishAndRemoveTaskCount;
        }
    }

    private interface ObservableWebContents extends WebContents, WebContentsObserver.Observable {}

    private final Cell<MediaPlaying> mMediaPlaying = new Cell<>(new MediaPlaying(false, false));
    private final OwnedScope mNotifyMediaStatus = new OwnedScope();
    private final @Mock ObservableWebContents mWebContents = mock(ObservableWebContents.class);
    private int mNextMediaId;
    private Application mApplication;
    private ShadowActivityManager mShadowActivityManager;
    private ShadowPowerManager mShadowPowerManager;
    private ShadowPackageManager mShadowPackageManager;
    private ActivityController<CastWebContentsActivity> mActivityLifecycle;
    private CastWebContentsActivity mActivity;
    private ShadowActivity mShadowActivity;
    private String mSessionId;

    @Captor private ArgumentCaptor<Intent> mIntentCaptor;

    private static Intent defaultIntentForCastWebContentsActivity(WebContents webContents) {
        return CastWebContentsIntentUtils.requestStartCastActivity(
                webContents, true, false, true, false, "0");
    }

    @Before
    public void setUp() {
        mApplication = ApplicationProvider.getApplicationContext();
        ContextUtils.initApplicationContextForTests(mApplication);
        Intent defaultIntent = defaultIntentForCastWebContentsActivity(mWebContents);
        mSessionId = CastWebContentsIntentUtils.getSessionId(defaultIntent.getExtras());
        mShadowActivityManager =
                Shadows.shadowOf(
                        (ActivityManager)
                                RuntimeEnvironment.getApplication()
                                        .getSystemService(Context.ACTIVITY_SERVICE));
        mShadowPowerManager =
                Shadows.shadowOf(
                        (PowerManager)
                                RuntimeEnvironment.getApplication()
                                        .getSystemService(Context.POWER_SERVICE));
        mShadowPackageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
        mActivityLifecycle =
                Robolectric.buildActivity(CastWebContentsActivity.class, defaultIntent);
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mShadowActivity = Shadows.shadowOf(mActivity);
        doAnswer(
                        invocation -> {
                            WebContentsObserver observer = invocation.getArgument(0);
                            mNotifyMediaStatus.set(
                                    mMediaPlaying.subscribe(
                                            mediaPlaying -> {
                                                int id = mNextMediaId++;
                                                observer.mediaStartedPlaying(
                                                        id,
                                                        mediaPlaying.hasAudio,
                                                        mediaPlaying.hasVideo);
                                                return () -> observer.mediaStoppedPlaying(id);
                                            }));
                            return null;
                        })
                .when(mWebContents)
                .addObserver(any());
    }

    @After
    public void tearDown() {
        mNotifyMediaStatus.close();
    }

    @Test
    public void testSetsVolumeControlStream() {
        mActivityLifecycle.create();

        assertEquals(AudioManager.STREAM_MUSIC, mActivity.getVolumeControlStream());
    }

    @Test
    public void testNewIntentAfterFinishLaunchesNewActivity() {
        mActivityLifecycle.create();
        mActivity.finishForTesting();
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        null,
                        RuntimeEnvironment.getApplication(),
                        CastWebContentsActivity.class);
        mActivityLifecycle.newIntent(intent);
        Intent next = mShadowActivity.getNextStartedActivity();
        assertEquals(next.getComponent().getClassName(), CastWebContentsActivity.class.getName());
    }

    @Test
    public void testFinishDoesNotLaunchNewActivity() {
        mActivityLifecycle.create();
        mActivity.finishForTesting();
        Intent intent = mShadowActivity.getNextStartedActivity();
        assertNull(intent);
    }

    @Test
    public void testMultipleFinishRequestsCallFinishAndRemoveTaskOnce() {
        ActivityController<CastWebContentsActivityWithFinishCounter> lifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivityWithFinishCounter.class,
                        defaultIntentForCastWebContentsActivity(mWebContents));
        CastWebContentsActivityWithFinishCounter activity = lifecycle.get();
        activity.testingModeForTesting();
        lifecycle.create().start().resume();

        activity.finishForTesting();
        lifecycle.pause().stop();
        assertEquals(1, activity.getFinishAndRemoveTaskCount());
    }

    @Test
    public void testBrowserNotInitializedFinishesWithoutRelaunching() {
        ActivityController<CastWebContentsActivityWithFinishCounter> lifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivityWithFinishCounter.class,
                        defaultIntentForCastWebContentsActivity(mWebContents));
        CastWebContentsActivityWithFinishCounter activity = lifecycle.get();
        // Intentionally omit testingModeForTesting() so createdAndNotTestingState runs with
        // CastBrowserHelper.isBrowserInitialized() == false.
        lifecycle.create().start().stop().destroy();

        assertTrue(activity.isFinishing());
        assertEquals(1, activity.getFinishAndRemoveTaskCount());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testNewIntentWhenBrowserNotInitializedDoesNotRelaunch() {
        ActivityController<CastWebContentsActivityWithFinishCounter> lifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivityWithFinishCounter.class,
                        defaultIntentForCastWebContentsActivity(mWebContents));
        CastWebContentsActivityWithFinishCounter activity = lifecycle.get();
        lifecycle.create();

        Intent newIntent =
                new Intent(
                        Intent.ACTION_VIEW,
                        null,
                        RuntimeEnvironment.getApplication(),
                        CastWebContentsActivity.class);
        lifecycle.newIntent(newIntent);

        assertEquals(1, activity.getFinishAndRemoveTaskCount());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testDropsIntentWithoutUri() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        WebContents newWebContents = mock(ObservableWebContents.class);
        Intent intent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        newWebContents, true, false, true, false, null);
        intent.removeExtra(CastWebContentsIntentUtils.INTENT_EXTRA_URI);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create();
        reset(surfaceHelper);
        mActivityLifecycle.newIntent(intent);
        verify(surfaceHelper, never()).onNewStartParams(any());
    }

    @Test
    public void testDropsIntentWithoutWebContents() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        Intent intent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        null, true, false, true, false, "1");
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create();
        reset(surfaceHelper);
        mActivityLifecycle.newIntent(intent);
        verify(surfaceHelper, never()).onNewStartParams(any());
    }

    @Test
    public void testNotifiesSurfaceHelperWithValidIntent() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        WebContents newWebContents = mock(ObservableWebContents.class);
        Intent intent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        newWebContents, true, false, true, false, "2");
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create();
        reset(surfaceHelper);
        mActivityLifecycle.newIntent(intent);
        verify(surfaceHelper)
                .onNewStartParams(
                        new CastWebContentsSurfaceHelper.StartParams(
                                CastWebContentsIntentUtils.getInstanceUri("2"),
                                newWebContents,
                                false,
                                true));
    }

    @Test
    public void testDropsIntentWithDuplicateUri() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create();
        reset(surfaceHelper);
        // Send duplicate Intent.
        Intent intent = defaultIntentForCastWebContentsActivity(mWebContents);
        mActivityLifecycle.newIntent(intent);
        verify(surfaceHelper, never()).onNewStartParams(any());
    }

    @Test
    public void testTurnsScreenOnIfTurnOnScreen() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        ShadowActivity shadowActivity = Shadows.shadowOf(mActivity);
        mActivityLifecycle.create();

        Assert.assertTrue(shadowActivity.getTurnScreenOn());
        Assert.assertTrue(shadowActivity.getShowWhenLocked());
    }

    @Test
    public void testRemovesTurnScreenOnFlagsOnScreenOff() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        ShadowActivity shadowActivity = Shadows.shadowOf(mActivity);
        mActivityLifecycle.create();

        Assert.assertTrue(shadowActivity.getTurnScreenOn());
        Assert.assertTrue(shadowActivity.getShowWhenLocked());

        Intent intent = new Intent(Intent.ACTION_SCREEN_OFF);
        RuntimeEnvironment.getApplication().sendBroadcast(intent);
        ShadowLooper.idleMainLooper();

        Assert.assertFalse(shadowActivity.getTurnScreenOn());
        Assert.assertFalse(shadowActivity.getShowWhenLocked());
    }

    @Test
    public void testDoesNotTurnScreenOnIfNotTurnOnScreen() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, false, false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        ShadowActivity shadowActivity = Shadows.shadowOf(mActivity);
        mActivityLifecycle.create();

        Assert.assertFalse(shadowActivity.getTurnScreenOn());
        // CastWebContentsActivity declares android:showWhenLocked="true" in AndroidManifest.xml.
        Assert.assertTrue(shadowActivity.getShowWhenLocked());
    }

    @Test
    public void testKeepsScreenOnIfRequested() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, true, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();

        Assert.assertTrue(
                Shadows.shadowOf(mActivity.getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
    }

    @Test
    public void testDoesNotKeepScreenOnIfNotRequested() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();

        Assert.assertFalse(
                Shadows.shadowOf(mActivity.getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
    }

    // TODO(guohuideng): Add unit test for PiP when the Robolectric in internal codebase is
    // ready.

    @Test
    public void testStopDoesNotCauseFinish() {
        mActivityLifecycle.create().start().resume();
        mActivityLifecycle.pause().stop();
        Assert.assertFalse(mActivity.isFinishing());
    }

    @Test
    public void testOnDestroyDestroysSurfaceHelper() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create().start().resume();
        mActivityLifecycle.pause().stop();
        verify(surfaceHelper, never()).onDestroy();
        mActivityLifecycle.destroy();
        verify(surfaceHelper).onDestroy();
    }

    @Test
    public void testBackButtonDoesNotCauseFinish() {
        mActivityLifecycle.create().start().resume();
        mActivity.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK));
        Assert.assertFalse(mActivity.isFinishing());
    }

    @Test
    public void testDispatchTouchEventWithTouchDisabled() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        when(surfaceHelper.isTouchInputEnabled()).thenReturn(false);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create().start().resume();
        MotionEvent event = mock(MotionEvent.class);
        assertFalse(mActivity.dispatchTouchEvent(event));
    }

    @Test
    public void testDispatchTouchEventWithTouchEnabled() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        when(surfaceHelper.isTouchInputEnabled()).thenReturn(true);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        Window window = mock(Window.class);
        MotionEvent event = mock(MotionEvent.class);
        when(event.getAction()).thenReturn(MotionEvent.ACTION_DOWN);
        when(window.superDispatchTouchEvent(event)).thenReturn(true);
        mActivityLifecycle.create().start().resume();
        mShadowActivity.setWindow(window);
        assertTrue(mActivity.dispatchTouchEvent(event));
    }

    @Test
    public void testDispatchTouchEventWithTouchEnabledButWindowDoesNotHandleIt() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        when(surfaceHelper.isTouchInputEnabled()).thenReturn(true);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        Window window = mock(Window.class);
        MotionEvent event = mock(MotionEvent.class);
        when(event.getAction()).thenReturn(MotionEvent.ACTION_DOWN);
        when(window.superDispatchTouchEvent(event)).thenReturn(false);
        mActivityLifecycle.create().start().resume();
        mShadowActivity.setWindow(window);
        assertFalse(mActivity.dispatchTouchEvent(event));
    }

    @Test
    public void testDispatchTouchEventWithNoSurfaceHelper() {
        mActivityLifecycle.create().start().resume();
        MotionEvent event = mock(MotionEvent.class);
        assertFalse(mActivity.dispatchTouchEvent(event));
    }

    @Test
    public void testDispatchTouchEventInPipMode() {
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        when(surfaceHelper.isTouchInputEnabled()).thenReturn(true);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        Window window = mock(Window.class);
        mActivityLifecycle.create().start().resume();
        mShadowActivity.setWindow(window);
        updateMediaState(true, true);
        MotionEvent event = mock(MotionEvent.class);
        when(event.getAction()).thenReturn(MotionEvent.ACTION_DOWN);
        when(window.superDispatchTouchEvent(event)).thenReturn(true);
        // Touch is enabled before entering PiP mode.
        assertTrue(mActivity.dispatchTouchEvent(event));
        verify(window, times(1)).superDispatchTouchEvent(event);
        mActivity.onUserLeaveHint();
        mActivity.onPictureInPictureModeChanged(true, new Configuration());
        // Touch is disabled while in PiP mode.
        assertFalse(mActivity.dispatchTouchEvent(event));
        verify(window, times(1)).superDispatchTouchEvent(event);
        mActivity.onPictureInPictureModeChanged(false, new Configuration());
        // Touch is re-enabled after leaving PiP mode.
        assertTrue(mActivity.dispatchTouchEvent(event));
        verify(window, times(2)).superDispatchTouchEvent(event);
    }

    @Test
    public void testStopWhileNotInPipModeDoesNotCloseActivity() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivityLifecycle.pause().stop();
                    assertFalse(mActivity.isFinishing());
                },
                false);
    }

    @Test
    public void testStopWhileInPipModeDoesNotCloseActivity() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mShadowPowerManager.turnScreenOn(false);
        mActivityLifecycle.create().start().resume();
        updateMediaState(true, true);
        mActivity.onUserLeaveHint();
        mActivity.onPictureInPictureModeChanged(true, new Configuration());
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivityLifecycle.pause().stop();
                    assertFalse(mActivity.isFinishing());
                },
                false);
    }

    @Test
    public void testStopWhileInPipModeWithScreenOnClosesActivity() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mShadowPowerManager.turnScreenOn(true);
        mActivityLifecycle.create().start().resume();
        updateMediaState(true, true);
        mActivity.onUserLeaveHint();
        mActivity.onPictureInPictureModeChanged(true, null);
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivityLifecycle.pause().stop();
                    assertTrue(mActivity.isFinishing());
                },
                true);
    }

    @Test
    public void testStopWhileNoMediaPlayingOnTvClosesActivity() {
        DeviceInfo.setIsTVForTesting(true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        updateMediaState(false, false);
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivity.onUserLeaveHint();
                    assertTrue(mActivity.isFinishing());
                },
                true);
    }

    @Test
    public void testStopWhileNoMediaPlayingOnNonTvDoesNotCloseActivity() {
        DeviceInfo.setIsTVForTesting(false);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        updateMediaState(false, false);
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivity.onUserLeaveHint();
                    assertFalse(mActivity.isFinishing());
                },
                false);
    }

    @Test
    public void testStopWhileAudioIsPlayingOnNonTvDoesNotCloseActivity() {
        DeviceInfo.setIsTVForTesting(false);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        updateMediaState(true, false);
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivity.onUserLeaveHint();
                    assertFalse(mActivity.isFinishing());
                },
                false);
    }

    @Test
    public void testStopWhileAudioIsPlayingOnTvClosesActivity() {
        DeviceInfo.setIsTVForTesting(true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        updateMediaState(true, false);
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivity.onUserLeaveHint();
                    assertTrue(mActivity.isFinishing());
                },
                true);
    }

    @Test
    public void testStopWhenIsFinishingClosesActivity() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivity.finish();
                    mActivityLifecycle.pause().stop();
                },
                true);
    }

    @Test
    public void
            testComponentNotClosedWhenDestroyedBeforeIsFinishingStateAndActitivityIsNotFinishing() {
        mActivityLifecycle.create();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> mActivityLifecycle.destroy(),
                false);
    }

    @Test
    public void testComponentNotClosedWhenDestroyedAfterIsFinishingStateAndActivityIsFinishing() {
        mActivityLifecycle.create();
        mActivity.finishForTesting();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> mActivityLifecycle.destroy(),
                false);
    }

    @Test
    public void testDoesNotCloseAppWhenActivityStops() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivityLifecycle.pause().stop();
                    assertFalse(mActivity.isFinishing());
                },
                false);
    }

    @Test
    public void testClosesWhenActivityStopsInLockTaskMode() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_LOCKED);
        mActivityLifecycle.create().start().resume();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivityLifecycle.pause().stop();
                    assertTrue(mActivity.isFinishing());
                },
                true);
    }

    @Test
    public void testClosesWhenActivityStopsInLockTaskModePinned() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_PINNED);
        mActivityLifecycle.create().start().resume();
        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED),
                () -> {
                    mActivityLifecycle.pause().stop();
                    assertTrue(mActivity.isFinishing());
                },
                true);
    }

    @Test
    public void testKeepsScreenOnInLockTaskModeOnTv() {
        DeviceInfo.setIsTVForTesting(true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_PINNED);
        mActivityLifecycle.create().start().resume();

        Assert.assertTrue(
                Shadows.shadowOf(mActivityLifecycle.get().getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
    }

    @Test
    public void testDoesNotKeepScreenOnInLockTaskModeOnNonTv() {
        DeviceInfo.setIsTVForTesting(false);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_PINNED);
        mActivityLifecycle.create().start().resume();

        Assert.assertFalse(
                Shadows.shadowOf(mActivityLifecycle.get().getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
    }

    @Test
    public void testEntersPipWhenPlayingVideo() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mActivityLifecycle.create().start().resume();

        updateMediaState(true, true);
        mActivity.onUserLeaveHint();

        assertTrue(mActivity.isInPictureInPictureMode());
    }

    @Test
    public void testDoesNotenterPipWhenOnlyPlayingAudio() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mActivityLifecycle.create().start().resume();

        updateMediaState(true, false);
        mActivity.onUserLeaveHint();

        assertFalse(mActivity.isInPictureInPictureMode());
    }

    @Test
    public void testEntersPipWhenVideoIsPlayingOnUserPresent() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mActivityLifecycle.create().start().resume();

        updateMediaState(true, true);
        RuntimeEnvironment.getApplication().sendBroadcast(new Intent(Intent.ACTION_USER_PRESENT));

        Shadows.shadowOf(getMainLooper()).idle();

        assertTrue(mActivity.isInPictureInPictureMode());
    }

    @Test
    public void testDoesNotenterPipWhenVideoNotPlayingOnUserPresent() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mActivityLifecycle.create().start().resume();

        updateMediaState(false, false);
        RuntimeEnvironment.getApplication().sendBroadcast(new Intent(Intent.ACTION_USER_PRESENT));

        Shadows.shadowOf(getMainLooper()).idle();

        assertFalse(mActivity.isInPictureInPictureMode());
    }

    @Test
    @SuppressWarnings("unchecked") // mock(Observer.class) returns raw Observer.
    public void testSurfaceAvailable() {
        DeviceInfo.setIsTVForTesting(true);
        Observer<Unit> observer = mock(Observer.class);
        Scope scope = mock(Scope.class);
        when(observer.open(any())).thenReturn(scope);

        mActivity.mSurfaceAvailable.subscribe(observer);

        mActivityLifecycle.create().start().resume();
        verify(observer).open(any());

        mActivity.onUserLeaveHint();
        verify(scope).close();
    }

    @Test
    public void testAddsRequiredFlagsForDifferentDockedAndMediaPlayingStateTransistions() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, /* keepScreenOn= */ false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        // RuntimeEnvironment.getApplication()
        updateDockState(false);
        updateMediaState(false, false);
        // State: Undocked & No Media Playing
        assertWakeLockFlags(false, false);
        // Media Starts playing
        updateMediaState(true, true);
        // State: Undocked & Media Playing
        assertWakeLockFlags(false, false);
        // Device docked
        updateDockState(true);
        // State: Docked & Media Playing
        assertWakeLockFlags(true, true);
        // Media Stops playing
        updateMediaState(false, false);
        // // State: Docked & No Media Playing
        assertWakeLockFlags(false, true);
        // Media Starts playing again
        updateMediaState(true, true);
        // State: Docked & Media Playing
        assertWakeLockFlags(true, true);
        // Undocks
        updateDockState(false);
        // State: Undocked & Media Playing
        assertWakeLockFlags(false, false);
        updateMediaState(false, false);
        // State: Undocked & No Media Playing
        assertWakeLockFlags(false, false);
    }

    @Test
    public void testDoesNotAddRequiredFlagsForDockedAndAudioPlaying() {
        DeviceInfo.setIsTVForTesting(false);
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, /* keepScreenOn= */ false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        // RuntimeEnvironment.getApplication()
        updateDockState(false);
        updateMediaState(false, false);
        // State: Undocked & No Media Playing
        assertWakeLockFlags(false, false);
        // Audio Starts playing
        updateMediaState(true, false);
        // State: Undocked & Audio Playing
        assertWakeLockFlags(false, false);
        // Device docked
        updateDockState(true);
        // State: Docked & Audio Playing (Should NOT keep screen on, but should allow lock)
        assertWakeLockFlags(false, true);
    }

    @Test
    public void testEnsureDockStateAndMediaStateDoNotImpactKeepScreenOnFlagIfAlwaysKeepScreenOn() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, /* keepScreenOn= */ true, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        updateDockState(false);
        updateMediaState(false, false);
        assertWakeLockFlags(true, false);
        updateDockState(true);
        updateMediaState(true, true);
        assertWakeLockFlags(true, true);
        updateDockState(false);
        updateMediaState(false, false);
        assertWakeLockFlags(true, false);
    }

    @Test
    public void testKeepsScreenOnWhenAudioIsPlayingOnTv() {
        DeviceInfo.setIsTVForTesting(true);
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, /* keepScreenOn= */ false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        updateDockState(false);
        updateMediaState(true, false);
        assertWakeLockFlags(true, false);
    }

    @Test
    public void testDoesNotKeepScreenOnWhenAudioIsPlayingOnNonTv() {
        DeviceInfo.setIsTVForTesting(false);
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, /* keepScreenOn= */ false, "0"));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        updateDockState(false);
        updateMediaState(true, false);
        assertWakeLockFlags(false, false);
    }

    @Test
    public void testBroadcastActivityStartByCastCoreOnCreation() {
        BroadcastReceiver mockReceiver = mock(BroadcastReceiver.class);
        IntentFilter filter = new IntentFilter();
        filter.addAction(CastWebContentsIntentUtils.ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE);
        LocalBroadcastManager.getInstance(RuntimeEnvironment.getApplication())
                .registerReceiver(mockReceiver, filter);
        Intent intent =
                new Intent(RuntimeEnvironment.getApplication(), CastWebContentsActivity.class);
        intent.putExtra(CastWebContentsIntentUtils.INTENT_EXTRA_FROM_CAST_CORE, true);
        mActivityLifecycle = Robolectric.buildActivity(CastWebContentsActivity.class, intent);
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        Shadows.shadowOf(getMainLooper()).idle();
        verify(mockReceiver, times(1)).onReceive(any(Context.class), mIntentCaptor.capture());
        Intent broadcastIntent = mIntentCaptor.getValue();
        assertEquals(
                CastWebContentsIntentUtils.ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE,
                broadcastIntent.getAction());
    }

    @Test
    public void testBroadcastActivityStartByCastCoreOnNewIntentFromCastCoreOnly() {
        BroadcastReceiver mockReceiver = mock(BroadcastReceiver.class);
        IntentFilter filter = new IntentFilter();
        filter.addAction(CastWebContentsIntentUtils.ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE);
        LocalBroadcastManager.getInstance(RuntimeEnvironment.getApplication())
                .registerReceiver(mockReceiver, filter);
        mActivityLifecycle.create().start().resume();

        Intent defaultIntent = defaultIntentForCastWebContentsActivity(mWebContents);
        mActivityLifecycle.newIntent(defaultIntent);
        Shadows.shadowOf(getMainLooper()).idle();
        verify(mockReceiver, times(0)).onReceive(any(Context.class), any(Intent.class));

        Intent castCoreIntent =
                new Intent(RuntimeEnvironment.getApplication(), CastWebContentsActivity.class);
        castCoreIntent.putExtra(CastWebContentsIntentUtils.INTENT_EXTRA_FROM_CAST_CORE, true);
        mActivityLifecycle.newIntent(castCoreIntent);
        verify(mockReceiver, times(1)).onReceive(any(Context.class), mIntentCaptor.capture());
        Intent broadcastIntent = mIntentCaptor.getValue();
        assertEquals(
                CastWebContentsIntentUtils.ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE,
                broadcastIntent.getAction());
    }

    @Test
    public void testTaskRemovedMonitorServiceStartedOnCreation() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, false, mSessionId));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        //  RuntimeEnvironment.getApplication()
        Intent serviceIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService();
        assertNotNull(serviceIntent);
        assertEquals(
                TaskRemovedMonitorService.class.getName(),
                serviceIntent.getComponent().getClassName());
        assertEquals(
                mSessionId,
                serviceIntent.getStringExtra(TaskRemovedMonitorService.ROOT_SESSION_KEY));
        assertEquals(
                mSessionId, serviceIntent.getStringExtra(TaskRemovedMonitorService.SESSION_KEY));
    }

    @Test
    public void testTaskRemovedMonitorServiceUpdatedWithNewIntent() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents, true, false, true, false, mSessionId));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create();
        //  RuntimeEnvironment.getApplication()
        Intent serviceIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService();
        assertNotNull(serviceIntent);
        assertEquals(
                TaskRemovedMonitorService.class.getName(),
                serviceIntent.getComponent().getClassName());
        assertEquals(
                mSessionId,
                serviceIntent.getStringExtra(TaskRemovedMonitorService.ROOT_SESSION_KEY));
        assertEquals(
                mSessionId, serviceIntent.getStringExtra(TaskRemovedMonitorService.SESSION_KEY));
        String newSessionId = "1234-5678-910A";
        Intent newIntent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        mWebContents, true, false, true, false, newSessionId);
        mActivityLifecycle.newIntent(newIntent);
        serviceIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService();
        assertNotNull(serviceIntent);
        assertEquals(
                TaskRemovedMonitorService.class.getName(),
                serviceIntent.getComponent().getClassName());
        assertEquals(
                mSessionId,
                serviceIntent.getStringExtra(TaskRemovedMonitorService.ROOT_SESSION_KEY));
        assertEquals(
                newSessionId, serviceIntent.getStringExtra(TaskRemovedMonitorService.SESSION_KEY));
    }

    @Test
    public void testTaskRemovedMonitorServiceStoppedWhenActivityFinished() {
        mActivityLifecycle.create();
        mActivity.finishForTesting();
        Intent serviceIntent =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStoppedService();
        assertNotNull(serviceIntent);
        assertEquals(
                TaskRemovedMonitorService.class.getName(),
                serviceIntent.getComponent().getClassName());
    }

    @Test
    public void doesNotLeakWebContentsObservers() {
        mActivityLifecycle.create();
        verify(mWebContents, times(1)).addObserver(any());

        // New media sessions shouldn't add additional observers; one WebContentsObserver should be
        // shared between all reactive subscribers to the media session state.
        updateMediaState(true, true);
        verify(mWebContents, times(1)).addObserver(any());
        updateMediaState(true, false);
        verify(mWebContents, times(1)).addObserver(any());
        updateMediaState(false, true);
        verify(mWebContents, times(1)).addObserver(any());

        // When the Activity is destroyed, the WebContentsObserver should be removed.
        mActivityLifecycle.destroy();
        verify(mWebContents, times(1)).removeObserver(any());
    }

    @Test
    public void testRenderProcessGoneWhileBackgroundedFinishesActivity() {
        ArgumentCaptor<WebContentsObserver> observerCaptor =
                ArgumentCaptor.forClass(WebContentsObserver.class);
        mActivityLifecycle.create().start();
        verify(mWebContents).addObserver(observerCaptor.capture());

        mActivityLifecycle.stop();
        observerCaptor.getValue().primaryMainFrameRenderProcessGone(0);
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void testRenderProcessGoneWhileStartedDoesNotFinishActivity() {
        ArgumentCaptor<WebContentsObserver> observerCaptor =
                ArgumentCaptor.forClass(WebContentsObserver.class);
        mActivityLifecycle.create().start();
        verify(mWebContents).addObserver(observerCaptor.capture());

        observerCaptor.getValue().primaryMainFrameRenderProcessGone(0);
        assertFalse(mActivity.isFinishing());
    }

    private void assertWakeLockFlags(boolean keepScreenOn, boolean allowLockWhileScreenOn) {
        if (keepScreenOn) {
            Assert.assertTrue(
                    Shadows.shadowOf(mActivity.getWindow())
                            .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
        } else {
            Assert.assertFalse(
                    Shadows.shadowOf(mActivity.getWindow())
                            .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
        }
        if (allowLockWhileScreenOn) {
            Assert.assertTrue(
                    Shadows.shadowOf(mActivity.getWindow())
                            .getFlag(WindowManager.LayoutParams.FLAG_ALLOW_LOCK_WHILE_SCREEN_ON));
        } else {
            Assert.assertFalse(
                    Shadows.shadowOf(mActivity.getWindow())
                            .getFlag(WindowManager.LayoutParams.FLAG_ALLOW_LOCK_WHILE_SCREEN_ON));
        }
    }

    private void updateDockState(boolean docked) {
        Intent intent = new Intent(Intent.ACTION_DOCK_EVENT);
        intent.putExtra(
                Intent.EXTRA_DOCK_STATE, Intent.EXTRA_DOCK_STATE_UNDOCKED + (docked ? 1 : 0));
        RuntimeEnvironment.getApplication().sendStickyBroadcast(intent);
        Shadows.shadowOf(getMainLooper()).idle();
    }

    private void updateMediaState(boolean playingAudio, boolean playingVideo) {
        mMediaPlaying.set(new MediaPlaying(playingAudio, playingVideo));
    }

    private IntentFilter filterFor(String action) {
        return filterFor(mSessionId, action);
    }

    private static IntentFilter filterFor(String sessionId, String... actions) {
        IntentFilter filter = new IntentFilter();
        Uri instanceUri = CastWebContentsIntentUtils.getInstanceUri(sessionId);
        filter.addDataScheme(instanceUri.getScheme());
        filter.addDataAuthority(instanceUri.getAuthority(), null);
        filter.addDataPath(instanceUri.getPath(), PatternMatcher.PATTERN_LITERAL);
        for (String action : actions) {
            filter.addAction(action);
        }
        return filter;
    }

    private void verifyBroadcastedIntent(
            IntentFilter filter, Runnable runnable, boolean shouldExpect) {
        BroadcastReceiver receiver = mock(BroadcastReceiver.class);
        LocalBroadcastManager.getInstance(RuntimeEnvironment.getApplication())
                .registerReceiver(receiver, filter);
        try {
            runnable.run();
        } finally {
            LocalBroadcastManager.getInstance(RuntimeEnvironment.getApplication())
                    .unregisterReceiver(receiver);
            if (shouldExpect) {
                verify(receiver).onReceive(any(Context.class), any(Intent.class));
            } else {
                verify(receiver, times(0)).onReceive(any(Context.class), any(Intent.class));
            }
        }
    }

    @Test
    public void testBackPressDelegatesToWebContentsAndPreventsDefault() {
        mActivityLifecycle.create().start().resume();
        doAnswer(
                        invocation -> {
                            JavaScriptCallback callback = invocation.getArgument(1);
                            callback.handleJavaScriptResult("true");
                            return null;
                        })
                .when(mWebContents)
                .evaluateJavaScript(any(), any());

        mActivity.getOnBackPressedDispatcher().onBackPressed();

        Assert.assertFalse(mActivity.isFinishing());
    }

    @Test
    public void testBackPressDelegatesToWebContentsAndDoesNotPreventDefault() {
        mActivityLifecycle.create().start().resume();
        doAnswer(
                        invocation -> {
                            JavaScriptCallback callback = invocation.getArgument(1);
                            callback.handleJavaScriptResult("false");
                            return null;
                        })
                .when(mWebContents)
                .evaluateJavaScript(any(), any());

        mActivity.getOnBackPressedDispatcher().onBackPressed();

        Assert.assertTrue(mActivity.isFinishing());
    }

    @Test
    public void testBackPressWithoutWebContentsFinishesActivity() {
        Intent intent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        null, true, false, true, false, "0");
        ActivityController<CastWebContentsActivity> lifecycle =
                Robolectric.buildActivity(CastWebContentsActivity.class, intent);
        CastWebContentsActivity activity = lifecycle.get();
        activity.testingModeForTesting();
        lifecycle.create().start().resume();

        activity.getOnBackPressedDispatcher().onBackPressed();

        Assert.assertTrue(activity.isFinishing());
    }

    @Test
    public void testBackPressWhenJsFailsToLoadFinishesActivity() {
        Intent intent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        mWebContents, true, false, true, false, "0");
        ActivityController<CastWebContentsActivityWithBrokenResources> lifecycle =
                Robolectric.buildActivity(CastWebContentsActivityWithBrokenResources.class, intent);
        CastWebContentsActivityWithBrokenResources activity = lifecycle.get();
        activity.testingModeForTesting();
        lifecycle.create().start().resume();

        activity.getOnBackPressedDispatcher().onBackPressed();

        Assert.assertTrue(activity.isFinishing());
    }

    @Test
    public void testPipDelayedExpansionOnNewIntent() {
        mShadowPackageManager.setSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE, true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();
        updateMediaState(true, true);
        mActivity.onUserLeaveHint();
        mActivity.onPictureInPictureModeChanged(true, new Configuration());

        Intent newIntent = new Intent(mActivity.getIntent());
        mActivity.onNewIntent(newIntent);

        // Initially, startActivity shouldn't have been called yet because of the 300ms delay.
        assertNull(mShadowActivity.getNextStartedActivity());

        // Run delayed tasks.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Now startActivity should have been called to expand the Activity.
        Intent startedIntent = mShadowActivity.getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(
                CastWebContentsActivity.class.getName(),
                startedIntent.getComponent().getClassName());
        assertTrue(
                startedIntent.getBooleanExtra(
                        "com.google.android.apps.castshell.extra.IS_DELAYED_EXPANSION", false));
    }

    @Test
    public void testFromCastCoreNewIntentDoesNotOverwriteSessionIdOrResetKeepScreenOn() {
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents,
                                true,
                                false,
                                true,
                                /* keepScreenOn= */ true,
                                mSessionId));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mActivityLifecycle.create().start().resume();

        // Drain initial TaskRemovedMonitorService start intent.
        assertNotNull(
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService());

        Intent castCoreIntent =
                new Intent(RuntimeEnvironment.getApplication(), CastWebContentsActivity.class);
        castCoreIntent.putExtra(CastWebContentsIntentUtils.INTENT_EXTRA_FROM_CAST_CORE, true);
        castCoreIntent.putExtra(
                CastWebContentsIntentUtils.INTENT_EXTRA_SESSION_ID, "placeholder-root-session-id");

        verifyBroadcastedIntent(
                filterFor(CastWebContentsIntentUtils.ACTION_ON_VISIBILITY_CHANGE),
                () -> mActivityLifecycle.newIntent(castCoreIntent),
                false);

        assertNull(Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService());
        assertEquals(mSessionId, CastWebContentsIntentUtils.getSessionId(mActivity.getIntent()));
        assertTrue(
                Shadows.shadowOf(mActivity.getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
    }

    @Test
    public void testNewIntentWhileFinishingFromUserLeaveHintDoesNotCloseReplacementSession() {
        DeviceInfo.setIsTVForTesting(true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        Intent castCoreIntent =
                new Intent(RuntimeEnvironment.getApplication(), CastWebContentsActivity.class);
        castCoreIntent.putExtra(CastWebContentsIntentUtils.INTENT_EXTRA_FROM_CAST_CORE, true);
        castCoreIntent.putExtra(
                CastWebContentsIntentUtils.INTENT_EXTRA_SESSION_ID, "placeholder-root-session-id");
        mActivityLifecycle =
                Robolectric.buildActivity(CastWebContentsActivity.class, castCoreIntent);
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mShadowActivity = Shadows.shadowOf(mActivity);
        mActivityLifecycle.create().start().resume();

        mActivity.onUserLeaveHint();
        assertTrue(mActivity.isFinishing());

        Intent replacementIntent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        mWebContents, true, false, true, false, mSessionId);
        mActivityLifecycle.newIntent(replacementIntent);

        Intent started = mShadowActivity.getNextStartedActivity();
        assertNotNull(started);
        assertEquals(
                CastWebContentsActivity.class.getName(), started.getComponent().getClassName());
        assertEquals(mSessionId, CastWebContentsIntentUtils.getSessionId(started));
        assertEquals(
                "placeholder-root-session-id",
                CastWebContentsIntentUtils.getSessionId(mActivity.getIntent()));

        verifyBroadcastedIntent(
                filterFor(
                        mSessionId,
                        CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED,
                        CastWebContentsIntentUtils.ACTION_ON_VISIBILITY_CHANGE),
                () -> mActivityLifecycle.pause().stop(),
                false);
    }

    @Test
    public void testNewIntentWhileFinishingDoesNotStopNextAppSession() {
        DeviceInfo.setIsTVForTesting(true);
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle.create().start().resume();

        mActivity.onUserLeaveHint();
        assertTrue(mActivity.isFinishing());

        String replacementSessionId = "replacement-session-id";
        Intent replacementIntent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        mWebContents, true, false, true, false, replacementSessionId);
        mActivityLifecycle.newIntent(replacementIntent);

        Intent started = mShadowActivity.getNextStartedActivity();
        assertNotNull(started);
        assertEquals(replacementSessionId, CastWebContentsIntentUtils.getSessionId(started));
        assertEquals(mSessionId, CastWebContentsIntentUtils.getSessionId(mActivity.getIntent()));

        verifyBroadcastedIntent(
                filterFor(
                        replacementSessionId,
                        CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED,
                        CastWebContentsIntentUtils.ACTION_ON_VISIBILITY_CHANGE),
                () -> mActivityLifecycle.pause().stop(),
                false);
        assertNull(mShadowActivity.getNextStartedActivity());
    }

    @Test
    public void testNewIntentAfterFinishDoesNotAdoptReplacementSessionId() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create().start().resume();
        reset(surfaceHelper);

        mActivity.finish();
        assertTrue(mActivity.isFinishing());

        ObservableWebContents replacementWebContents = mock(ObservableWebContents.class);
        String replacementSessionId = "replacement-session-id";
        Intent replacementIntent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        replacementWebContents, true, false, true, false, replacementSessionId);
        mActivityLifecycle.newIntent(replacementIntent);

        Intent started = mShadowActivity.getNextStartedActivity();
        assertNotNull(started);
        assertEquals(replacementSessionId, CastWebContentsIntentUtils.getSessionId(started));
        verify(surfaceHelper, never()).onNewStartParams(any());
        verify(replacementWebContents, never()).addObserver(any());
        assertEquals(mSessionId, CastWebContentsIntentUtils.getSessionId(mActivity.getIntent()));
        verifyBroadcastedIntent(
                filterFor(
                        replacementSessionId,
                        CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED,
                        CastWebContentsIntentUtils.ACTION_ON_VISIBILITY_CHANGE),
                () -> mActivityLifecycle.pause().stop(),
                false);
        assertNull(mShadowActivity.getNextStartedActivity());
    }

    @Test
    public void testNewIntentAfterUnhandledBackPressLaunchesReplacementWithoutStoppingIt() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        CastWebContentsSurfaceHelper surfaceHelper = mock(CastWebContentsSurfaceHelper.class);
        mActivity.setSurfaceHelperForTesting(surfaceHelper);
        mActivityLifecycle.create().start().resume();
        reset(surfaceHelper);

        doAnswer(
                        invocation -> {
                            JavaScriptCallback callback = invocation.getArgument(1);
                            callback.handleJavaScriptResult("false");
                            return null;
                        })
                .when(mWebContents)
                .evaluateJavaScript(any(), any());
        mActivity.getOnBackPressedDispatcher().onBackPressed();
        assertTrue(mActivity.isFinishing());

        ObservableWebContents replacementWebContents = mock(ObservableWebContents.class);
        String replacementSessionId = "replacement-session-id";
        Intent replacementIntent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        replacementWebContents, true, false, true, false, replacementSessionId);
        mActivityLifecycle.newIntent(replacementIntent);

        Intent started = mShadowActivity.getNextStartedActivity();
        assertNotNull(started);
        assertEquals(replacementSessionId, CastWebContentsIntentUtils.getSessionId(started));
        verify(surfaceHelper, never()).onNewStartParams(any());
        verify(replacementWebContents, never()).addObserver(any());
        assertEquals(mSessionId, CastWebContentsIntentUtils.getSessionId(mActivity.getIntent()));
        verifyBroadcastedIntent(
                filterFor(
                        replacementSessionId,
                        CastWebContentsIntentUtils.ACTION_ACTIVITY_STOPPED,
                        CastWebContentsIntentUtils.ACTION_ON_VISIBILITY_CHANGE),
                () -> mActivityLifecycle.pause().stop(),
                false);
        assertNull(mShadowActivity.getNextStartedActivity());
    }

    @Test
    public void testNewIntentAfterFinishDoesNotTurnOnScreenOrKeepScreenOn() {
        mShadowActivityManager.setLockTaskModeState(ActivityManager.LOCK_TASK_MODE_NONE);
        mActivityLifecycle =
                Robolectric.buildActivity(
                        CastWebContentsActivity.class,
                        CastWebContentsIntentUtils.requestStartCastActivity(
                                mWebContents,
                                true,
                                false,
                                /* turnOnScreen= */ false,
                                /* keepScreenOn= */ false,
                                mSessionId));
        mActivity = mActivityLifecycle.get();
        mActivity.testingModeForTesting();
        mShadowActivity = Shadows.shadowOf(mActivity);
        mActivityLifecycle.create().start().resume();

        // Drain initial TaskRemovedMonitorService start intent.
        assertNotNull(
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService());
        assertFalse(mShadowActivity.getTurnScreenOn());
        assertFalse(
                Shadows.shadowOf(mActivity.getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));

        mActivity.finish();
        assertTrue(mActivity.isFinishing());

        String replacementSessionId = "replacement-session-id";
        Intent replacementIntent =
                CastWebContentsIntentUtils.requestStartCastActivity(
                        mock(ObservableWebContents.class),
                        true,
                        false,
                        /* turnOnScreen= */ true,
                        /* keepScreenOn= */ true,
                        replacementSessionId);
        mActivityLifecycle.newIntent(replacementIntent);

        Intent started = mShadowActivity.getNextStartedActivity();
        assertNotNull(started);
        assertEquals(replacementSessionId, CastWebContentsIntentUtils.getSessionId(started));
        assertFalse(mShadowActivity.getTurnScreenOn());
        assertFalse(
                Shadows.shadowOf(mActivity.getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
        assertNull(Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService());

        // Subsequent onStop() should not transiently re-open not(mIsFinishingState) or apply the
        // replacement intent's screen-on/service state.
        mActivityLifecycle.pause().stop();
        assertFalse(mShadowActivity.getTurnScreenOn());
        assertFalse(
                Shadows.shadowOf(mActivity.getWindow())
                        .getFlag(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
        assertNull(Shadows.shadowOf(RuntimeEnvironment.getApplication()).getNextStartedService());
        assertNull(mShadowActivity.getNextStartedActivity());
    }

    @Test
    public void testCastCoreNewIntentWhileFinishingDoesNotRebroadcastStart() {
        mActivityLifecycle.create().start().resume();
        mActivity.finishForTesting();

        BroadcastReceiver mockReceiver = mock(BroadcastReceiver.class);
        IntentFilter filter =
                new IntentFilter(
                        CastWebContentsIntentUtils.ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE);
        LocalBroadcastManager.getInstance(RuntimeEnvironment.getApplication())
                .registerReceiver(mockReceiver, filter);
        try {
            Intent castCoreIntent =
                    new Intent(RuntimeEnvironment.getApplication(), CastWebContentsActivity.class);
            castCoreIntent.putExtra(CastWebContentsIntentUtils.INTENT_EXTRA_FROM_CAST_CORE, true);
            castCoreIntent.putExtra(
                    CastWebContentsIntentUtils.INTENT_EXTRA_SESSION_ID, "new-root-session");
            mActivityLifecycle.newIntent(castCoreIntent);
            Shadows.shadowOf(getMainLooper()).idle();

            verify(mockReceiver, never()).onReceive(any(Context.class), any(Intent.class));
            assertNotNull(mShadowActivity.getNextStartedActivity());
        } finally {
            LocalBroadcastManager.getInstance(RuntimeEnvironment.getApplication())
                    .unregisterReceiver(mockReceiver);
        }
    }
}
