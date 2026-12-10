// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webapps.bottomsheet;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.Bitmap;
import android.view.View;
import android.view.View.MeasureSpec;
import android.widget.FrameLayout;

import org.jni_zero.JniUniquePtr;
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

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.ContentPriority;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.TestBottomSheetContent;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.webapps.R;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link PwaBottomSheetController}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class PwaBottomSheetControllerTest {
    private static final int ROOT_SIZE_PX = 2000;

    private static class FakeWebContents extends MockWebContents {
        final List<WebContentsObserver> mObservers = new ArrayList<>();
        private @Visibility int mVisibility = Visibility.VISIBLE;

        void setVisibility(@Visibility int visibility) {
            mVisibility = visibility;
        }

        @Override
        public @Visibility int getVisibility() {
            return mVisibility;
        }

        @Override
        public void addObserver(WebContentsObserver observer) {
            mObservers.add(observer);
        }

        @Override
        public void removeObserver(WebContentsObserver observer) {
            mObservers.remove(observer);
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock
    private JniUniquePtr<PwaBottomSheetController.NativePwaBottomSheetController>
            mNativePwaBottomSheetController;

    @Mock
    private JniUniquePtr<PwaBottomSheetController.NativePwaBottomSheetController>
            mSecondNativePwaBottomSheetController;

    @Mock private PwaBottomSheetController.Natives mNativeMock;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private NavigationHandle mNavigationHandle;
    @Mock private ScrimManager mScrimManager;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private InsetObserver mInsetObserver;
    @Captor private ArgumentCaptor<BottomSheetObserver> mObserverCaptor;
    @Captor private ArgumentCaptor<BottomSheetContent> mContentCaptor;

    private Activity mActivity;
    private PwaBottomSheetController mController;
    private FakeWebContents mWebContents;
    private Bitmap mIcon;
    private FrameLayout mSheetContainer;
    private ManagedBottomSheetController mRealBottomSheetController;
    private BottomSheetTestSupport mBottomSheetTestSupport;

    @Before
    public void setUp() {
        PwaBottomSheetControllerJni.setInstanceForTesting(mNativeMock);
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mController = new PwaBottomSheetController(mActivity);
        mWebContents = new FakeWebContents();
        mIcon = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);

        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        BottomSheetControllerProvider.setInstanceForTesting(mBottomSheetController);
    }

    @After
    public void tearDown() {
        if (mRealBottomSheetController != null) {
            mRealBottomSheetController.destroy();
            mRealBottomSheetController = null;
        }
        mActivity.finish();
    }

    @Test
    public void testHideSheetStopsObservingWebContents() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();
        Assert.assertEquals(1, mWebContents.mObservers.size());
        WebContentsObserver webContentsObserver = mWebContents.mObservers.get(0);

        commitNavigation(mWebContents);
        verify(mBottomSheetController, times(1)).hideContent(eq(content), eq(false));

        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(webContentsObserver.getWebContents());
        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mBottomSheetController).removeObserver(sheetObserver);
        verify(mNativePwaBottomSheetController, times(1)).destroy();

        // Subsequent content destruction after hide settles is a safe no-op.
        content.destroy();
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testRequestShowContentReturnsFalse_cleansUpWithoutObservingWebContents() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ false);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();

        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mBottomSheetController).hideContent(eq(content), eq(false));
        verify(mBottomSheetController, times(1)).removeObserver(sheetObserver);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        mController.addWebAppScreenshot(mIcon);
    }

    @Test
    public void testEarlyReturnWhenBottomSheetControllerNull_cleansUpReferences() {
        BottomSheetControllerProvider.setInstanceForTesting(null);

        requestBottomSheetInstaller();

        Assert.assertNull(mController.getWebContentsForTesting());
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        mController.addWebAppScreenshot(mIcon);
    }

    @Test
    public void testAddWebAppScreenshotAfterDismissal_isNoOp() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(content);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();
        sheetObserver.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.NONE);
        content.destroy();

        mController.addWebAppScreenshot(mIcon);

        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testWebContentsDestroyed_hidesAndCleansUp() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();
        Assert.assertEquals(1, mWebContents.mObservers.size());
        WebContentsObserver webContentsObserver = mWebContents.mObservers.get(0);

        webContentsObserver.webContentsDestroyed();

        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(webContentsObserver.getWebContents());
        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mBottomSheetController).removeObserver(sheetObserver);
        verify(mBottomSheetController).hideContent(eq(content), eq(false));
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testTopLevelNativeWindowChanged_hidesOnlyWhenWindowChanges() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();
        Assert.assertEquals(1, mWebContents.mObservers.size());
        WebContentsObserver webContentsObserver = mWebContents.mObservers.get(0);

        // Re-setting the same window is a no-op.
        webContentsObserver.onTopLevelNativeWindowChanged(mWindowAndroid);
        verify(mBottomSheetController, never()).hideContent(any(), eq(false));
        verify(mNativePwaBottomSheetController, never()).destroy();
        Assert.assertSame(mWebContents, mController.getWebContentsForTesting());

        // Moving to a different window (or detaching to null) hides and tears down synchronously.
        WindowAndroid otherWindow = mock(WindowAndroid.class);
        webContentsObserver.onTopLevelNativeWindowChanged(otherWindow);

        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(webContentsObserver.getWebContents());
        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mBottomSheetController).removeObserver(sheetObserver);
        verify(mBottomSheetController).hideContent(eq(content), eq(false));
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testTopLevelNativeWindowDetached_hidesAndCleansUp() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        WebContentsObserver webContentsObserver = mWebContents.mObservers.get(0);

        webContentsObserver.onTopLevelNativeWindowChanged(null);

        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mBottomSheetController).hideContent(eq(content), eq(false));
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testReentrantRequestDuringFailedShow_preservesNewerSheetAndRetractsOuterContent() {
        FakeWebContents secondWebContents = new FakeWebContents();
        BottomSheetContent[] capturedContents = new BottomSheetContent[2];
        when(mBottomSheetController.requestShowContent(any(), eq(true)))
                .thenAnswer(
                        invocation -> {
                            BottomSheetContent content = invocation.getArgument(0);
                            if (capturedContents[0] == null) {
                                capturedContents[0] = content;
                                // Re-entrantly request a newer sheet while the outer show is in
                                // progress, then fail the outer show.
                                requestBottomSheetInstaller(
                                        mSecondNativePwaBottomSheetController,
                                        secondWebContents,
                                        "Second App",
                                        "https://second.example");
                                return false;
                            }
                            capturedContents[1] = content;
                            return true;
                        });

        requestBottomSheetInstaller();

        Assert.assertNotNull(capturedContents[0]);
        Assert.assertNotNull(capturedContents[1]);
        Assert.assertNotSame(capturedContents[0], capturedContents[1]);
        // Outer content is retracted without tearing down the newer active sheet.
        verify(mBottomSheetController, times(2)).hideContent(eq(capturedContents[0]), eq(false));
        verify(mBottomSheetController, never()).hideContent(eq(capturedContents[1]), eq(false));
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        verify(mSecondNativePwaBottomSheetController, never()).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertEquals(1, secondWebContents.mObservers.size());
        Assert.assertSame(secondWebContents, mController.getWebContentsForTesting());
    }

    @Test
    public void testDetachCleansUpLiveController() {
        PwaBottomSheetControllerFactory.attach(mWindowAndroid, mController);
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();
        Assert.assertEquals(1, mWebContents.mObservers.size());

        PwaBottomSheetControllerFactory.detach(mController);

        Assert.assertNull(PwaBottomSheetControllerProvider.from(mWindowAndroid));
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(mController.getWebContentsForTesting());
        verify(mBottomSheetController).removeObserver(sheetObserver);
        verify(mBottomSheetController).hideContent(eq(content), eq(false));
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testHasCurrentBottomSheetFor_scopesToWebContentsAndHidingState() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(content);
        FakeWebContents otherWebContents = new FakeWebContents();

        Assert.assertTrue(mController.hasCurrentBottomSheetFor(mWebContents));
        Assert.assertFalse(mController.hasCurrentBottomSheetFor(otherWebContents));

        when(mBottomSheetController.isSheetHiding()).thenReturn(true);
        Assert.assertFalse(mController.hasCurrentBottomSheetFor(mWebContents));
    }

    @Test
    public void testTemporarySwipeHideThenNonSwipeDismiss_doesNotNotifySwipeClosed() {
        BottomSheetContent content = requestShowAndCaptureContent(/* showResult= */ true);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(content);
        BottomSheetObserver sheetObserver = mObserverCaptor.getValue();

        sheetObserver.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.SWIPE);
        sheetObserver.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        sheetObserver.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.NONE);
        content.destroy();

        verify(mNativeMock, never()).onSheetClosedWithSwipe(any());
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testSheetSuppressionAndUnsuppression_keepsOwnershipAndAllowsInstall() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertTrue(content instanceof PwaInstallBottomSheetContent);
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());
        Assert.assertEquals(1, mWebContents.mObservers.size());

        int suppressionToken = sheetController.suppressSheet(StateChangeReason.NONE);
        Assert.assertEquals(SheetState.HIDDEN, sheetController.getSheetState());
        verify(mNativePwaBottomSheetController, never()).destroy();
        Assert.assertEquals(1, mWebContents.mObservers.size());
        Assert.assertSame(mWebContents, mController.getWebContentsForTesting());

        sheetController.unsuppressSheet(suppressionToken);
        settleRealSheet();
        Assert.assertSame(content, sheetController.getCurrentSheetContent());
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());

        View installButton = content.getContentView().findViewById(R.id.button_install);
        installButton.performClick();

        verify(mNativeMock, times(1))
                .onAddToHomescreen(mNativePwaBottomSheetController, mWebContents);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(mController.getWebContentsForTesting());
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testNavigationCommitWhileSuppressed_preventsRestoreOnUnsuppress() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        int suppressionToken = sheetController.suppressSheet(StateChangeReason.NONE);
        Assert.assertEquals(SheetState.HIDDEN, sheetController.getSheetState());

        commitNavigation(mWebContents);

        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(mController.getWebContentsForTesting());

        sheetController.unsuppressSheet(suppressionToken);
        settleRealSheet();

        Assert.assertNull(sheetController.getCurrentSheetContent());
        Assert.assertEquals(SheetState.HIDDEN, sheetController.getSheetState());
    }

    @Test
    public void testNavigationCommitAfterSuppressionRoundTrip_dismissesAndGuardsStaleClick() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent firstContent = sheetController.getCurrentSheetContent();
        Assert.assertNotNull(firstContent);
        View firstInstallButton = firstContent.getContentView().findViewById(R.id.button_install);

        int suppressionToken = sheetController.suppressSheet(StateChangeReason.NONE);
        sheetController.unsuppressSheet(suppressionToken);
        settleRealSheet();

        commitNavigation(mWebContents);
        settleRealSheet();

        Assert.assertNull(sheetController.getCurrentSheetContent());
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());

        FakeWebContents secondWebContents = new FakeWebContents();
        requestBottomSheetInstaller(
                mSecondNativePwaBottomSheetController,
                secondWebContents,
                "Second App",
                "https://second.example");
        settleRealSheet();

        BottomSheetContent secondContent = sheetController.getCurrentSheetContent();
        Assert.assertNotNull(secondContent);
        Assert.assertNotSame(firstContent, secondContent);

        // Clicking the stale view's install button must be a no-op and must not affect the new
        // sheet or invoke JNI.
        firstInstallButton.performClick();
        verify(mNativeMock, never()).onAddToHomescreen(any(), any());
        Assert.assertSame(secondContent, sheetController.getCurrentSheetContent());

        View secondInstallButton = secondContent.getContentView().findViewById(R.id.button_install);
        secondInstallButton.performClick();
        verify(mNativeMock, times(1))
                .onAddToHomescreen(mSecondNativePwaBottomSheetController, secondWebContents);
        verify(mSecondNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testHigherPriorityPreemption_requeuesAndAllowsInstallAfterRestore() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent pwaContent = sheetController.getCurrentSheetContent();
        Assert.assertTrue(pwaContent instanceof PwaInstallBottomSheetContent);

        TestBottomSheetContent highPriorityContent = createHighPriorityContent();
        Assert.assertTrue(sheetController.requestShowContent(highPriorityContent, true));
        settleRealSheet();

        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());
        verify(mNativePwaBottomSheetController, never()).destroy();
        Assert.assertEquals(1, mWebContents.mObservers.size());

        sheetController.hideContent(highPriorityContent, false);
        settleRealSheet();

        Assert.assertSame(pwaContent, sheetController.getCurrentSheetContent());
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());

        View installButton = pwaContent.getContentView().findViewById(R.id.button_install);
        installButton.performClick();

        verify(mNativeMock, times(1))
                .onAddToHomescreen(mNativePwaBottomSheetController, mWebContents);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testHigherPriorityPreemption_navigationCommitRetractsQueuedSheet() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        TestBottomSheetContent highPriorityContent = createHighPriorityContent();
        Assert.assertTrue(sheetController.requestShowContent(highPriorityContent, true));
        settleRealSheet();
        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());

        commitNavigation(mWebContents);

        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());

        sheetController.hideContent(highPriorityContent, false);
        settleRealSheet();

        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testHigherPriorityPreemption_newShowRequestReplacesQueuedSheetCleanly() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        TestBottomSheetContent highPriorityContent = createHighPriorityContent();
        Assert.assertTrue(sheetController.requestShowContent(highPriorityContent, true));
        settleRealSheet();
        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());

        // Re-entering requestBottomSheetInstaller while the prior PWA content is still queued must
        // cleanly retract and destroy the prior request without asserting or leaking.
        FakeWebContents secondWebContents = new FakeWebContents();
        requestBottomSheetInstaller(
                mSecondNativePwaBottomSheetController,
                secondWebContents,
                "Second App",
                "https://second.example");

        verify(mNativePwaBottomSheetController, times(1)).destroy();
        verify(mSecondNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertTrue(secondWebContents.mObservers.isEmpty());
        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());

        sheetController.hideContent(highPriorityContent, false);
        settleRealSheet();

        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testSupersedingSuppressibleSheet_keepsOwnershipWhenPreviousSheetHides() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        TestBottomSheetContent iphContent =
                new TestBottomSheetContent(
                        mActivity, ContentPriority.LOW, /* hasCustomLifecycle= */ false);
        iphContent.setSheetType(BottomSheetType.Type.IPH);
        Assert.assertTrue(sheetController.requestShowContent(iphContent, true));
        settleRealSheet();
        Assert.assertSame(iphContent, sheetController.getCurrentSheetContent());

        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent pwaContent = sheetController.getCurrentSheetContent();
        Assert.assertTrue(pwaContent instanceof PwaInstallBottomSheetContent);
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());
        verify(mNativePwaBottomSheetController, never()).destroy();
        Assert.assertEquals(1, mWebContents.mObservers.size());

        View installButton = pwaContent.getContentView().findViewById(R.id.button_install);
        installButton.performClick();

        verify(mNativeMock, times(1))
                .onAddToHomescreen(mNativePwaBottomSheetController, mWebContents);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNotSame(pwaContent, sheetController.getCurrentSheetContent());
    }

    @Test
    public void testSwipeToDismiss_notifiesNativeAndDestroysOnce() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertTrue(content instanceof PwaInstallBottomSheetContent);

        mController.expandBottomSheetInstaller();
        settleRealSheet();
        Assert.assertEquals(SheetState.FULL, sheetController.getSheetState());
        Assert.assertEquals(ContentPriority.HIGH, content.getPriority());

        sheetController.hideContent(content, /* animate= */ true, StateChangeReason.SWIPE);
        settleRealSheet();

        verify(mNativeMock, times(1)).onSheetClosedWithSwipe(mNativePwaBottomSheetController);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testNonSwipeHideAfterCollapse_doesNotNotifySwipeClosed() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertNotNull(content);

        mController.expandBottomSheetInstaller();
        settleRealSheet();
        sheetController.collapseSheet(/* animate= */ false);
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());

        sheetController.hideContent(content, /* animate= */ false, StateChangeReason.NONE);

        verify(mNativeMock, never()).onSheetClosedWithSwipe(any());
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testInstallClickWhileHidingOrAfterDismissal_isNoOp() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertNotNull(content);
        View installButton = content.getContentView().findViewById(R.id.button_install);

        sheetController.hideContent(content, /* animate= */ true);
        Assert.assertTrue(sheetController.isSheetHiding());

        installButton.performClick();
        verify(mNativeMock, never()).onAddToHomescreen(any(), any());

        settleRealSheet();
        Assert.assertNull(sheetController.getCurrentSheetContent());
        verify(mNativePwaBottomSheetController, times(1)).destroy();

        // Clicking again after dismissal must not crash or invoke JNI.
        installButton.performClick();
        verify(mNativeMock, never()).onAddToHomescreen(any(), any());
    }

    @Test
    public void testDoubleInstallClick_triggersInstallOnlyOnce() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertNotNull(content);
        View installButton = content.getContentView().findViewById(R.id.button_install);

        installButton.performClick();
        installButton.performClick();

        verify(mNativeMock, times(1))
                .onAddToHomescreen(mNativePwaBottomSheetController, mWebContents);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
    }

    @Test
    public void testSuppressedSheet_ignoresExpandAndInstallClickUntilUnsuppressed() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertNotNull(content);
        View installButton = content.getContentView().findViewById(R.id.button_install);

        int suppressionToken = sheetController.suppressSheet(StateChangeReason.NONE);
        Assert.assertEquals(SheetState.HIDDEN, sheetController.getSheetState());
        Assert.assertTrue(mController.hasCurrentBottomSheetFor(mWebContents));

        mController.expandBottomSheetInstaller();
        verify(mNativeMock, never()).onSheetExpanded(any());

        installButton.performClick();
        verify(mNativeMock, never()).onAddToHomescreen(any(), any());
        verify(mNativePwaBottomSheetController, never()).destroy();
        Assert.assertSame(content, sheetController.getCurrentSheetContent());
        Assert.assertEquals(1, mWebContents.mObservers.size());

        sheetController.unsuppressSheet(suppressionToken);
        settleRealSheet();
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());

        installButton.performClick();
        verify(mNativeMock, times(1))
                .onAddToHomescreen(mNativePwaBottomSheetController, mWebContents);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testDetach_retractsShownAndQueuedSheetsOnRealController() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        PwaBottomSheetControllerFactory.attach(mWindowAndroid, mController);
        requestBottomSheetInstaller();
        settleRealSheet();

        Assert.assertTrue(
                sheetController.getCurrentSheetContent() instanceof PwaInstallBottomSheetContent);
        PwaBottomSheetControllerFactory.detach(mController);

        Assert.assertNull(sheetController.getCurrentSheetContent());
        Assert.assertEquals(SheetState.HIDDEN, sheetController.getSheetState());
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());

        // Also verify detaching while a sheet is queued behind higher-priority content retracts
        // the queued sheet so it does not appear when the higher-priority sheet closes.
        PwaBottomSheetControllerFactory.attach(mWindowAndroid, mController);
        FakeWebContents secondWebContents = new FakeWebContents();
        requestBottomSheetInstaller(
                mSecondNativePwaBottomSheetController,
                secondWebContents,
                "Second App",
                "https://second.example");
        settleRealSheet();

        TestBottomSheetContent highPriorityContent = createHighPriorityContent();
        Assert.assertTrue(sheetController.requestShowContent(highPriorityContent, true));
        settleRealSheet();
        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());

        PwaBottomSheetControllerFactory.detach(mController);

        verify(mSecondNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(secondWebContents.mObservers.isEmpty());
        Assert.assertSame(highPriorityContent, sheetController.getCurrentSheetContent());

        sheetController.hideContent(highPriorityContent, false);
        settleRealSheet();
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    @Test
    public void testRejectedShowRequestForHiddenWebContents_preservesExistingSheet() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent existingContent = sheetController.getCurrentSheetContent();
        Assert.assertTrue(existingContent instanceof PwaInstallBottomSheetContent);

        FakeWebContents hiddenWebContents = new FakeWebContents();
        hiddenWebContents.setVisibility(Visibility.HIDDEN);
        requestBottomSheetInstaller(
                mSecondNativePwaBottomSheetController,
                hiddenWebContents,
                "Hidden App",
                "https://hidden.example");

        verify(mSecondNativePwaBottomSheetController, times(1)).destroy();
        verify(mNativePwaBottomSheetController, never()).destroy();
        Assert.assertSame(existingContent, sheetController.getCurrentSheetContent());
        Assert.assertSame(mWebContents, mController.getWebContentsForTesting());
        Assert.assertEquals(1, mWebContents.mObservers.size());
        Assert.assertTrue(hiddenWebContents.mObservers.isEmpty());
    }

    @Test
    public void testSwipeToDismissFromPeek_notifiesNativeAndDestroysOnce() {
        ManagedBottomSheetController sheetController = setUpRealBottomSheetController();
        requestBottomSheetInstaller();
        settleRealSheet();

        BottomSheetContent content = sheetController.getCurrentSheetContent();
        Assert.assertTrue(content instanceof PwaInstallBottomSheetContent);
        Assert.assertEquals(SheetState.PEEK, sheetController.getSheetState());

        sheetController.hideContent(content, /* animate= */ true, StateChangeReason.SWIPE);
        settleRealSheet();

        verify(mNativeMock, times(1)).onSheetClosedWithSwipe(mNativePwaBottomSheetController);
        verify(mNativePwaBottomSheetController, times(1)).destroy();
        Assert.assertTrue(mWebContents.mObservers.isEmpty());
        Assert.assertNull(sheetController.getCurrentSheetContent());
    }

    private ManagedBottomSheetController setUpRealBottomSheetController() {
        mSheetContainer = new FrameLayout(mActivity);
        mActivity.setContentView(mSheetContainer);
        layoutSheetContainer();

        when(mInsetObserver.getSupplierForKeyboardInset())
                .thenReturn(ObservableSuppliers.createNonNull(0));
        mRealBottomSheetController =
                BottomSheetControllerFactory.createFullWidthBottomSheetController(
                        () -> mScrimManager,
                        mActivity.getWindow(),
                        mKeyboardDelegate,
                        () -> mSheetContainer,
                        mInsetObserver);
        mBottomSheetTestSupport = new BottomSheetTestSupport(mRealBottomSheetController);
        BottomSheetControllerProvider.setInstanceForTesting(mRealBottomSheetController);
        return mRealBottomSheetController;
    }

    private void layoutSheetContainer() {
        int spec = MeasureSpec.makeMeasureSpec(ROOT_SIZE_PX, MeasureSpec.EXACTLY);
        mSheetContainer.measure(spec, spec);
        mSheetContainer.layout(0, 0, ROOT_SIZE_PX, ROOT_SIZE_PX);
    }

    private void settleRealSheet() {
        layoutSheetContainer();
        mBottomSheetTestSupport.endAllAnimations();
        layoutSheetContainer();
    }

    private TestBottomSheetContent createHighPriorityContent() {
        TestBottomSheetContent content =
                new TestBottomSheetContent(
                        mActivity, ContentPriority.HIGH, /* hasCustomLifecycle= */ false);
        content.setSheetType(
                new BottomSheetType.Builder().setUserInitiated(true).setModal(true).build());
        return content;
    }

    private void commitNavigation(FakeWebContents webContents) {
        when(mNavigationHandle.hasCommitted()).thenReturn(true);
        for (WebContentsObserver observer : new ArrayList<>(webContents.mObservers)) {
            observer.didFinishNavigationInPrimaryMainFrame(mNavigationHandle);
        }
    }

    private void requestBottomSheetInstaller() {
        requestBottomSheetInstaller(
                mNativePwaBottomSheetController, mWebContents, "Test App", "https://example.com");
    }

    private void requestBottomSheetInstaller(
            JniUniquePtr<PwaBottomSheetController.NativePwaBottomSheetController> nativeController,
            FakeWebContents webContents,
            String title,
            String origin) {
        mController.requestBottomSheetInstaller(
                nativeController,
                mWindowAndroid,
                webContents,
                mIcon,
                /* isAdaptiveIcon= */ false,
                title,
                origin,
                "Description");
    }

    private BottomSheetContent requestShowAndCaptureContent(boolean showResult) {
        when(mBottomSheetController.requestShowContent(any(), eq(true))).thenReturn(showResult);
        requestBottomSheetInstaller();
        verify(mBottomSheetController).addObserver(mObserverCaptor.capture());
        verify(mBottomSheetController).requestShowContent(mContentCaptor.capture(), eq(true));
        return mContentCaptor.getValue();
    }
}
