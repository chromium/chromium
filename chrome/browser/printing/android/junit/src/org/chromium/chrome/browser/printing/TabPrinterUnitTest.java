// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.printing;

import static org.junit.Assert.assertFalse;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.printing.PrintingControllerImpl;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;

/** Unit tests for {@link TabPrinter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabPrinterUnitTest {
    private static final int PROCESS_ID = 5;
    private static final int FRAME_ID = 7;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private WebContentsPrinter.Natives mNativeMock;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private SelectionPopupController mSelectionPopupController;
    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private PrintingControllerImpl mPrintingController;

    @Before
    public void setUp() {
        WebContentsPrinterJni.setInstanceForTesting(mNativeMock);
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);
    }

    private ActivityWindowAndroid setUpPrintSelection(
            ActivityController<Activity> activityController) {
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);
        PrintingControllerImpl.setPrintingControllerForTesting(window, mPrintingController);
        TabPrinter.setSelectionPopupControllerForTesting(mSelectionPopupController);
        Profile.setProfileFromWebContentsForTesting(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);

        when(mTab.getWindowAndroid()).thenReturn(window);
        when(mTab.isHidden()).thenReturn(false);
        when(mPrintingController.isBusy()).thenReturn(false);
        when(mSelectionPopupController.hasSelection()).thenReturn(true);
        when(mPrefService.getBoolean(Pref.PRINTING_ENABLED)).thenReturn(true);
        when(mRenderFrameHost.getGlobalRenderFrameHostId())
                .thenReturn(new GlobalRenderFrameHostId(PROCESS_ID, FRAME_ID));
        return window;
    }

    @Test
    public void testFinishPrintWithoutInitiatePrintReachesNative() {
        new TabPrinter(mTab).finishPrint(PROCESS_ID, FRAME_ID);
        verify(mNativeMock).finishPrint(mWebContents, PROCESS_ID, FRAME_ID);
    }

    @Test
    public void testFinishPrintAfterFailedInitiatePrintReachesNative() {
        when(mNativeMock.initiatePrint(mWebContents, PROCESS_ID, FRAME_ID, false)).thenReturn(-1L);
        TabPrinter printer = new TabPrinter(mTab);
        assertFalse(printer.initiatePrint(PROCESS_ID, FRAME_ID));

        printer.finishPrint(PROCESS_ID, FRAME_ID);
        verify(mNativeMock).finishPrint(mWebContents, PROCESS_ID, FRAME_ID);
    }

    @Test
    public void testFinishPrintWithUninitializedTabIsNoOp() {
        when(mTab.isInitialized()).thenReturn(false);
        new TabPrinter(mTab).finishPrint(PROCESS_ID, FRAME_ID);
        verify(mNativeMock, never()).finishPrint(any(), anyInt(), anyInt());
        verify(mNativeMock, never()).initiatePrint(any(), anyInt(), anyInt(), anyBoolean());
    }

    @Test
    public void testPrintSelectionClearsPreserveSelectionWhenStartPrintFails() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        ActivityWindowAndroid window = setUpPrintSelection(activityController);
        when(mPrintingController.startPrint(any(TabPrinter.class))).thenReturn(false);

        TabPrinter.printSelection(mTab, mRenderFrameHost);

        verify(mSelectionPopupController).setPreserveSelectionOnNextLossOfFocus(true);
        verify(mSelectionPopupController).hidePopupsAndPreserveSelection();
        verify(mPrintingController).startPrint(any(TabPrinter.class));
        verify(mSelectionPopupController).setPreserveSelectionOnNextLossOfFocus(false);

        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testPrintSelectionKeepsPreserveSelectionWhenStartPrintSucceeds() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        ActivityWindowAndroid window = setUpPrintSelection(activityController);
        when(mPrintingController.startPrint(any(TabPrinter.class))).thenReturn(true);

        TabPrinter.printSelection(mTab, mRenderFrameHost);

        verify(mSelectionPopupController).setPreserveSelectionOnNextLossOfFocus(true);
        verify(mSelectionPopupController).hidePopupsAndPreserveSelection();
        verify(mPrintingController).startPrint(any(TabPrinter.class));
        verify(mSelectionPopupController, never()).setPreserveSelectionOnNextLossOfFocus(false);

        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testPrintSelectionSkipsFinishingActivityWithoutHidingPopups() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        ActivityWindowAndroid window = setUpPrintSelection(activityController);
        activityController.get().finish();

        TabPrinter.printSelection(mTab, mRenderFrameHost);

        verify(mSelectionPopupController, never()).hidePopupsAndPreserveSelection();
        verify(mPrintingController, never()).startPrint(any());

        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testPrintSelectionSkipsDestroyedWindowWithoutThrowing() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        ActivityWindowAndroid window = setUpPrintSelection(activityController);
        window.destroy();

        TabPrinter.printSelection(mTab, mRenderFrameHost);

        verify(mSelectionPopupController, never()).hidePopupsAndPreserveSelection();
        verify(mPrintingController, never()).startPrint(any());

        activityController.destroy();
    }

    @Test
    public void testPrintSelectionSkipsUnprintableTabWithoutHidingPopups() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        ActivityWindowAndroid window = setUpPrintSelection(activityController);
        when(mTab.isInitialized()).thenReturn(false);

        TabPrinter.printSelection(mTab, mRenderFrameHost);

        verify(mSelectionPopupController, never()).hidePopupsAndPreserveSelection();
        verify(mPrintingController, never()).startPrint(any());

        window.destroy();
        activityController.destroy();
    }
}
