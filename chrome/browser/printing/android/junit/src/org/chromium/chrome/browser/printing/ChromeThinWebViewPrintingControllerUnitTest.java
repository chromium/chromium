// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.printing;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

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

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.content_public.browser.WebContents;
import org.chromium.printing.PrintingControllerImpl;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;

/** Unit tests for {@link ChromeThinWebViewPrintingController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeThinWebViewPrintingControllerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebContents mWebContents;
    @Mock private PrintingControllerImpl mPrintingController;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private ActivityWindowAndroid mWindow;
    private ChromeThinWebViewPrintingController mController;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mActivityController.get();
        mWindow =
                new ActivityWindowAndroid(
                        mActivity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(mActivity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);
        PrintingControllerImpl.setPrintingControllerForTesting(mWindow, mPrintingController);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindow);
        mController = new ChromeThinWebViewPrintingController();
    }

    @After
    public void tearDown() {
        if (!mWindow.isDestroyed()) {
            mWindow.destroy();
        }
        mActivityController.destroy();
    }

    @Test
    public void testStartPrintDelegatesToPrintingController() {
        mController.startPrint(mWebContents);
        verify(mPrintingController).startPrint(any(WebContentsPrinter.class));
    }

    @Test
    public void testStartPrintSkipsFinishingActivity() {
        mActivity.finish();
        mController.startPrint(mWebContents);
        verify(mPrintingController, never()).startPrint(any());
    }

    @Test
    public void testStartPrintSkipsDestroyedWindowWithoutThrowing() {
        mWindow.destroy();
        mController.startPrint(mWebContents);
        verify(mPrintingController, never()).startPrint(any());
    }
}
