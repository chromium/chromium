// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.printing;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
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
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.printing.PrintingControllerImpl;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;

/** Unit tests for {@link PrintHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowToast.class})
public class PrintHelperUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private NativePage mNativePage;
    @Mock private PrintingControllerImpl mPrintingController;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private ActivityWindowAndroid mWindow;

    @Before
    public void setUp() {
        ShadowToast.reset();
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
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);

        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getWindowAndroid()).thenReturn(mWindow);
        when(mPrefService.getBoolean(Pref.PRINTING_ENABLED)).thenReturn(true);
    }

    @After
    public void tearDown() {
        if (!mWindow.isDestroyed()) {
            mWindow.destroy();
        }
        mActivityController.destroy();
    }

    @Test
    public void testPrintTabPropagatesStartPrintFalse() {
        when(mPrintingController.isBusy()).thenReturn(false);
        when(mPrintingController.startPrint(any(TabPrinter.class))).thenReturn(false);
        assertFalse(PrintHelper.printTab(mTab));
        verify(mPrintingController).startPrint(any(TabPrinter.class));
    }

    @Test
    public void testPrintTabPropagatesStartPrintTrue() {
        when(mPrintingController.isBusy()).thenReturn(false);
        when(mPrintingController.startPrint(any(TabPrinter.class))).thenReturn(true);
        assertTrue(PrintHelper.printTab(mTab));
        verify(mPrintingController).startPrint(any(TabPrinter.class));
    }

    @Test
    public void testPrintTabRejectsFinishingActivityOnNonPdfNativePage() {
        mActivity.finish();
        assertFalse(PrintHelper.printTab(mTab));
        assertNull(ShadowToast.getLatestToast());
        verify(mPrintingController, never()).isBusy();
        verify(mPrintingController, never()).startPrint(any());
    }

    @Test
    public void testPrintTabShowsToastForNonPdfNativePage() {
        when(mPrintingController.isBusy()).thenReturn(false);
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getNativePage()).thenReturn(mNativePage);
        when(mNativePage.isPdf()).thenReturn(false);

        assertFalse(PrintHelper.printTab(mTab));
        assertNotNull(ShadowToast.getLatestToast());
        verify(mPrintingController, never()).startPrint(any());
    }

    @Test
    public void testPrintTabRejectsDestroyedWindowWithoutThrowing() {
        mWindow.destroy();
        assertFalse(PrintHelper.printTab(mTab));
        verify(mPrintingController, never()).isBusy();
        verify(mPrintingController, never()).startPrint(any());
    }
}
