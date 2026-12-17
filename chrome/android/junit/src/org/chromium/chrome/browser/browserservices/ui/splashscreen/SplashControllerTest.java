// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.ui.splashscreen;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.trustedwebactivityui.TwaFinishHandler;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.customtabs.CustomTabOrientationController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;

/** Unit tests for {@link SplashController}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class SplashControllerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock public ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock public TabObserverRegistrar mTabObserverRegistrar;
    @Mock public TwaFinishHandler mFinishHandler;
    @Mock public CustomTabActivityTabProvider mTabProvider;
    @Mock public CustomTabOrientationController mOrientationController;
    @Mock public SplashDelegate mDelegate;
    @Mock public SplashscreenObserver mObserver;
    @Mock public Tab mTab;

    private Activity mActivity;
    private CompositorViewHolder mCompositorViewHolder;
    private View mSplashView;
    private SplashController mSplashController;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mCompositorViewHolder =
                new CompositorViewHolder(
                        mActivity, Robolectric.getAttributeSetFromXml(R.xml.empty_attribute_set));
        mSplashView = new View(mActivity);
        when(mDelegate.buildSplashView()).thenReturn(mSplashView);

        mSplashController =
                new SplashController(
                        mActivity,
                        mLifecycleDispatcher,
                        mTabObserverRegistrar,
                        mFinishHandler,
                        mTabProvider,
                        () -> mCompositorViewHolder,
                        mOrientationController);
    }

    @Test
    @Feature({"Webapps"})
    public void testSplashViewReleasedOnStopWithNullTab() {
        doReturn(null).when(mTabProvider).getTab();
        mSplashController.addObserver(mObserver);
        mSplashController.setConfigAndShowSplash(mDelegate, 0);
        assertSame(mSplashView, mSplashController.getSplashScreenForTests());
        assertNotNull(mSplashView.getParent());

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);

        assertNull(mSplashController.getSplashScreenForTests());
        assertNull(mSplashView.getParent());
        verify(mDelegate).onSplashHidden(isNull(), anyLong(), anyLong());
        verify(mObserver, never()).onSplashscreenHidden(anyLong(), anyLong());
        verify(mFinishHandler).setShouldAttemptFinishingTask(false);
    }

    @Test
    @Feature({"Webapps"})
    public void testLateSurfaceRedrawCallbackAfterStopIsNoOp() {
        doReturn(mTab).when(mTabProvider).getTab();
        mSplashController.setConfigAndShowSplash(mDelegate, 0);

        // Queue a surfaceRedrawNeededAsync() callback that does not run before STOPPED.
        mSplashController.didFirstVisuallyNonEmptyPaint(mTab);
        assertSame(mSplashView, mSplashController.getSplashScreenForTests());

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
        assertNull(mSplashController.getSplashScreenForTests());
        assertNull(mSplashView.getParent());
        verify(mDelegate, times(1)).onSplashHidden(eq(mTab), anyLong(), anyLong());

        // Flushing the pending redraw callback after stop should be a no-op.
        mCompositorViewHolder.getCompositorView().surfaceRedrawNeededAsync(() -> {});
        ShadowLooper.idleMainLooper();

        verify(mDelegate, times(1)).onSplashHidden(any(), anyLong(), anyLong());
    }

    @Test
    @Feature({"Webapps"})
    public void testSplashViewRetainedOnStopWhenWaitingForSubsequentPageLoad() {
        when(mDelegate.shouldWaitForSubsequentPageLoadToHideSplash()).thenReturn(true);
        mSplashController.setConfigAndShowSplash(mDelegate, 0);

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);

        assertSame(mSplashView, mSplashController.getSplashScreenForTests());
        assertNotNull(mSplashView.getParent());
        verify(mDelegate, never()).onSplashHidden(any(), anyLong(), anyLong());
    }

    @Test
    @Feature({"Webapps"})
    public void testOnDestroyReleasesSplashViewWhenRetainedAcrossStop() {
        when(mDelegate.shouldWaitForSubsequentPageLoadToHideSplash()).thenReturn(true);
        mSplashController.addObserver(mObserver);
        mSplashController.setConfigAndShowSplash(mDelegate, 0);

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STOPPED);
        assertSame(mSplashView, mSplashController.getSplashScreenForTests());

        mSplashController.onDestroy();

        assertNull(mSplashController.getSplashScreenForTests());
        assertNull(mSplashView.getParent());
        verify(mObserver, never()).onSplashscreenHidden(anyLong(), anyLong());
    }
}
