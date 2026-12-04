// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.merchant_viewer;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.view.View;
import android.view.ViewGroup;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.thinwebview.ThinWebView;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.url.GURL;

/** Tests for {@link MerchantTrustBottomSheetCoordinator}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class MerchantTrustBottomSheetCoordinatorTest {
    private static final GURL TEST_URL = new GURL("https://example.com");

    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mMockBottomSheetController;

    @Mock private BottomSheetController mMockDesktopBottomSheetController;

    @Mock private MerchantTrustMetrics mMockMetrics;

    @Mock private MerchantTrustBottomSheetMediator mMockMediator;

    @Mock private MerchantTrustBottomSheetMediator mMockDesktopMediator;

    @Mock private Runnable mMockOnBottomSheetDismissed;

    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;

    @Captor private ArgumentCaptor<MerchantTrustBottomSheetContent> mSheetContentCaptor;

    private static final String TEST_SHEET_TITLE = "Test Title";
    private static final int CONTAINER_HEIGHT = 1000;
    private static final float PHONE_HANDLEBAR_PADDING_TOP_DP = 6f;
    private static final float HANDLEBAR_DRAWABLE_HEIGHT_DP = 4f;

    private View mDecorView;
    private WindowAndroid mWindowAndroid;
    private MerchantTrustBottomSheetCoordinator mDetailsTabCoordinator;
    private Profile mProfile;

    @BeforeClass
    public static void setupSuite() {
        sActivityTestRule.launchActivity(null);
    }

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mProfile = ProfileManager.getLastUsedRegularProfile();
                    BlankUiTestActivity activity = sActivityTestRule.getActivity();
                    mDecorView = new View(activity);
                    mWindowAndroid =
                            new WindowAndroid(activity, /* occlusionTrackingAllowed= */ true);
                    mDetailsTabCoordinator =
                            new MerchantTrustBottomSheetCoordinator(
                                    activity,
                                    mWindowAndroid,
                                    mMockBottomSheetController,
                                    mDecorView,
                                    mMockMetrics,
                                    IntentRequestTracker.createFromActivity(activity),
                                    ObservableSuppliers.createNonNull(mProfile));
                });
        mDetailsTabCoordinator.setMediatorForTesting(mMockMediator);
        requestOpenSheetAndVerify();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mDetailsTabCoordinator.destroySheet();
                    mWindowAndroid.destroy();
                });
    }

    private void requestOpenSheetAndVerify() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mDetailsTabCoordinator.requestOpenSheet(
                            TEST_URL, TEST_SHEET_TITLE, mMockOnBottomSheetDismissed);
                });
        verify(mMockMediator, times(1))
                .setupSheetWebContents(any(ThinWebView.class), any(PropertyModel.class));
        verify(mMockBottomSheetController, times(1))
                .addObserver(mBottomSheetObserverCaptor.capture());
        verify(mMockMediator, times(1)).navigateToUrl(eq(TEST_URL), eq(TEST_SHEET_TITLE));
        verify(mMockBottomSheetController, times(1))
                .requestShowContent(mSheetContentCaptor.capture(), eq(true));

        // A layout change of the decor view resizes the web view to the container, minus the
        // built-in handlebar height.
        BlankUiTestActivity activity = sActivityTestRule.getActivity();
        View webView = mSheetContentCaptor.getValue().getContentView();
        assertEquals(0, webView.getLayoutParams().height);
        int phoneHandlebarHeightPx =
                ViewUtils.dpToPx(activity, PHONE_HANDLEBAR_PADDING_TOP_DP)
                        + ViewUtils.dpToPx(activity, HANDLEBAR_DRAWABLE_HEIGHT_DP);
        int expectedHeight =
                (int) (CONTAINER_HEIGHT * MerchantTrustBottomSheetContent.FULL_HEIGHT_RATIO)
                        - phoneHandlebarHeightPx;
        when(mMockBottomSheetController.getContainerHeight()).thenReturn(CONTAINER_HEIGHT);
        ThreadUtils.runOnUiThreadBlocking(() -> mDecorView.layout(0, 0, 1, 1));
        assertEquals(expectedHeight, webView.getLayoutParams().height);
        assertEquals(0, ((ViewGroup.MarginLayoutParams) webView.getLayoutParams()).topMargin);
    }

    @Test
    @SmallTest
    public void testBuiltInHandlebar() {
        MerchantTrustBottomSheetContent sheetContent = mSheetContentCaptor.getValue();
        assertTrue(sheetContent.showHandlebar());
        View legacyHandlebar = sheetContent.getToolbarView().findViewById(R.id.drag_handlebar);
        assertNotNull(legacyHandlebar);
        assertEquals(View.GONE, legacyHandlebar.getVisibility());
    }

    @Test
    @SmallTest
    public void testThinWebViewHeight_DesktopHandlebar() {
        BlankUiTestActivity activity = sActivityTestRule.getActivity();
        when(mMockDesktopBottomSheetController.isLargeFormFactorUiEnabled(notNull()))
                .thenReturn(true);
        when(mMockDesktopBottomSheetController.getContainerHeight()).thenReturn(CONTAINER_HEIGHT);
        View desktopDecorView = ThreadUtils.runOnUiThreadBlocking(() -> new View(activity));
        MerchantTrustBottomSheetCoordinator coordinator =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                new MerchantTrustBottomSheetCoordinator(
                                        activity,
                                        mWindowAndroid,
                                        mMockDesktopBottomSheetController,
                                        desktopDecorView,
                                        mMockMetrics,
                                        IntentRequestTracker.createFromActivity(activity),
                                        ObservableSuppliers.createNonNull(mProfile)));
        coordinator.setMediatorForTesting(mMockDesktopMediator);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            coordinator.requestOpenSheet(
                                    TEST_URL, TEST_SHEET_TITLE, mMockOnBottomSheetDismissed));
            ArgumentCaptor<MerchantTrustBottomSheetContent> contentCaptor =
                    ArgumentCaptor.forClass(MerchantTrustBottomSheetContent.class);
            verify(mMockDesktopBottomSheetController)
                    .requestShowContent(contentCaptor.capture(), eq(true));

            int desktopPaddingPx =
                    activity.getResources()
                            .getDimensionPixelSize(
                                    R.dimen.bottom_sheet_handlebar_padding_vertical_desktop);
            int desktopHandlebarHeightPx =
                    2 * desktopPaddingPx + ViewUtils.dpToPx(activity, HANDLEBAR_DRAWABLE_HEIGHT_DP);
            View webView = contentCaptor.getValue().getContentView();
            int expectedInitialHeight =
                    (int) (CONTAINER_HEIGHT * MerchantTrustBottomSheetContent.FULL_HEIGHT_RATIO)
                            - desktopHandlebarHeightPx;
            assertEquals(expectedInitialHeight, webView.getLayoutParams().height);
            assertEquals(0, ((ViewGroup.MarginLayoutParams) webView.getLayoutParams()).topMargin);

            int resizedContainerHeight = CONTAINER_HEIGHT + 200;
            when(mMockDesktopBottomSheetController.getContainerHeight())
                    .thenReturn(resizedContainerHeight);
            ThreadUtils.runOnUiThreadBlocking(() -> desktopDecorView.layout(0, 0, 1, 1));
            int expectedResizedHeight =
                    (int)
                                    (resizedContainerHeight
                                            * MerchantTrustBottomSheetContent.FULL_HEIGHT_RATIO)
                            - desktopHandlebarHeightPx;
            assertEquals(expectedResizedHeight, webView.getLayoutParams().height);
            assertEquals(0, ((ViewGroup.MarginLayoutParams) webView.getLayoutParams()).topMargin);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(coordinator::destroySheet);
        }
    }

    @Test
    @SmallTest
    public void testCloseSheet() {
        mDetailsTabCoordinator.closeSheet();
        verify(mMockBottomSheetController, times(1))
                .hideContent(eq(mSheetContentCaptor.getValue()), eq(true));
    }

    @Test
    @SmallTest
    public void testBottomSheetObserverOnSheetContentChanged() {
        mBottomSheetObserverCaptor.getValue().onSheetClosed(StateChangeReason.BACK_PRESS);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mBottomSheetObserverCaptor.getValue().onSheetContentChanged(null);
                });
        verify(mMockMetrics, times(1))
                .recordMetricsForBottomSheetClosed(eq(StateChangeReason.BACK_PRESS));
        verify(mMockOnBottomSheetDismissed, times(1)).run();
        verify(mMockBottomSheetController, times(1))
                .removeObserver(eq(mBottomSheetObserverCaptor.getValue()));
        verify(mMockBottomSheetController, times(1))
                .hideContent(eq(mSheetContentCaptor.getValue()), eq(true));
        verify(mMockMediator, times(1)).destroyWebContents();
    }

    @Test
    @SmallTest
    public void testBottomSheetObserverOnSheetOpened() {
        mBottomSheetObserverCaptor.getValue().onSheetOpened(StateChangeReason.PROMOTE_TAB);
        verify(mMockMetrics, times(1)).recordMetricsForBottomSheetHalfOpened();
    }

    @Test
    @SmallTest
    public void testBottomSheetObserverOnSheetStateChanged() {
        mBottomSheetObserverCaptor
                .getValue()
                .onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        verify(mMockMetrics, times(1)).recordMetricsForBottomSheetPeeked();
        mBottomSheetObserverCaptor
                .getValue()
                .onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        verify(mMockMetrics, times(1)).recordMetricsForBottomSheetHalfOpened();
        mBottomSheetObserverCaptor
                .getValue()
                .onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        verify(mMockMetrics, times(1)).recordMetricsForBottomSheetFullyOpened();
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testMediatorCreatedLazily() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MerchantTrustBottomSheetCoordinator coordinator =
                            createCoordinator(sActivityTestRule.getActivity());
                    assertNull(coordinator.getMediatorForTesting());
                    coordinator.destroySheet();
                    assertNull(coordinator.getMediatorForTesting());
                });
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testMediatorCreatedEagerlyWhenFeatureDisabled() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MerchantTrustBottomSheetCoordinator coordinator =
                            createCoordinator(sActivityTestRule.getActivity());
                    assertNotNull(coordinator.getMediatorForTesting());
                    coordinator.destroySheet();
                });
    }

    private MerchantTrustBottomSheetCoordinator createCoordinator(BlankUiTestActivity activity) {
        return new MerchantTrustBottomSheetCoordinator(
                activity,
                mWindowAndroid,
                mMockBottomSheetController,
                mDecorView,
                mMockMetrics,
                IntentRequestTracker.createFromActivity(activity),
                ObservableSuppliers.createNonNull(mProfile));
    }
}
