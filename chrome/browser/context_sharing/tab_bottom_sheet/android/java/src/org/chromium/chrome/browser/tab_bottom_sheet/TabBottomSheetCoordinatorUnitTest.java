// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentCaptor.captor;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Color;
import android.view.GestureDetector;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.accessibility.AccessibilityEvent;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.context_sharing.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetCoordinator.SheetEventsCallback;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.widget.RoundedCornerOutlineProvider;
import org.chromium.components.browser_ui.widget.TouchEventObserver;
import org.chromium.components.browser_ui.widget.TouchEventProvider;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogManagerObserver;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link TabBottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
// The detached decor view reports the display size from getWindowVisibleDisplayFrame(), so make
// the display taller than MAX_OFFSET to let the decor view's height determine the viewport height.
@Config(qualifiers = "h2000dp")
@DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW)
public class TabBottomSheetCoordinatorUnitTest {
    private static final float FULL_HEIGHT_RATIO = 0.7f;
    private static final float SMALL_SCREEN_HEIGHT_RATIO = 0.9f;
    private static final int MAX_OFFSET = 1000;
    private static final int CONTAINER_WIDTH = 500;
    private static final int CONTAINER_HEIGHT = 500;
    private static final int INSUFFICIENT_CONTAINER_HEIGHT = 100;
    private static final int LARGE_SCROLL_DP = 120;
    private static final int LARGE_FLING_DP = 60;
    private static final int SMALL_SCROLL_DP = 40;
    private static final int SMALL_FLING_DP = 5;
    private static final float EPSILON = 0.001f;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private SheetEventsCallback mMockSheetEventsCallback;

    @Mock private BottomSheetController mMockBottomSheetController;
    @Mock private Window mMockWindow;
    @Mock private TouchEventProvider mMockTouchEventProvider;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private TabBottomSheetWebUi mMockWebUi;
    @Mock private AuxiliaryWebContentsHost mMockToolbarHost;
    @Mock private CoBrowseComponentProvider mMockContentProvider;
    @Mock private TabBottomSheetContent mMockTabBottomSheetContent;
    @Mock private BottomSheetContent mMockOtherSheetContent;
    @Mock private PeekViewManager mMockPeekViewManager;

    @Captor private ArgumentCaptor<TabBottomSheetContent> mBottomSheetContentArgumentCaptor;
    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverArgumentCaptor;
    @Captor private ArgumentCaptor<ComponentCallbacks> mComponentCallbacksArgumentCaptor;
    @Captor private ArgumentCaptor<TouchEventObserver> mTouchEventObserverArgumentCaptor;

    @Captor
    private ArgumentCaptor<KeyboardVisibilityDelegate.KeyboardVisibilityListener>
            mKeyboardVisibilityListenerCaptor;

    @Mock private ModalDialogManager mMockModalDialogManager;
    @Captor private ArgumentCaptor<ModalDialogManagerObserver> mModalDialogManagerObserverCaptor;

    private CoBrowseViews mCoBrowseViews;
    private Context mContext;
    private View mDecorView;
    private View mView;
    private TabBottomSheetCoordinator mCoordinator;
    private PropertyModel mCoordinatorModel;
    private WebViewResizingHelper mWebViewResizingHelper;
    private boolean mCanCoverBottomControls = true;

    @Before
    public void setUp() {
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mContext = spy(new ContextWrapper(activity));
                            mView =
                                    LayoutInflater.from(mContext)
                                            .inflate(R.layout.tab_bottom_sheet, null);
                            mView.setFocusable(true);
                            mView.setFocusableInTouchMode(true);
                            activity.setContentView(mView);
                        });
        mWebViewResizingHelper =
                new WebViewResizingHelper(
                        mView,
                        mWindowAndroid,
                        /* bottomSheetController= */ null,
                        Color.WHITE,
                        Color.LTGRAY,
                        false,
                        new TestCoBrowseComponentProvider());
        when(mMockWebUi.getWebViewResizingHelper()).thenReturn(mWebViewResizingHelper);
        View webUiView = new View(mContext);
        when(mMockWebUi.getWebUiView()).thenReturn(webUiView);

        mCoBrowseViews =
                spy(
                        new CoBrowseViews(
                                mView,
                                TabBottomSheetClientType.UNKNOWN,
                                CoBrowseContainerType.BOTTOM_SHEET,
                                mMockWebUi,
                                mMockToolbarHost,
                                0,
                                /* placeholderElemColor= */ 0,
                                mMockContentProvider,
                                SupplierUtils.ofNull(),
                                CallbackUtils.emptyRunnable()));
        assertNotNull(
                "peek_view_container should be found in CoBrowseViews",
                mView.findViewById(R.id.peek_view_container));
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mMockModalDialogManager);

        mDecorView = new View(mContext);
        mDecorView.layout(0, 0, CONTAINER_WIDTH, MAX_OFFSET);
        when(mWindowAndroid.getWindow()).thenReturn(mMockWindow);
        when(mMockWindow.getDecorView()).thenReturn(mDecorView);
        when(mMockBottomSheetController.getMaxOffset()).thenReturn(MAX_OFFSET);

        setupMockContentProvider();

        createCoordinator();
    }

    private void createCoordinator() {
        mCoordinator =
                new TabBottomSheetCoordinator(
                        mContext,
                        mWindowAndroid,
                        mMockBottomSheetController,
                        () -> mCanCoverBottomControls,
                        mMockTouchEventProvider,
                        mCoBrowseViews,
                        mMockSheetEventsCallback,
                        CallbackUtils.emptyRunnable());
        mCoordinatorModel = mCoordinator.getModelForTesting();
    }

    /**
     * Helper to simulate a successful request to show content and get the Coordinator's observer.
     *
     * @return The BottomSheetObserver instance used by the Coordinator.
     */
    private BottomSheetObserver simulateShowSuccessAndGetObserver() {
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(true)))
                .thenAnswer(
                        invocation -> {
                            BottomSheetContent content = invocation.getArgument(0);
                            when(mMockBottomSheetController.getCurrentSheetContent())
                                    .thenReturn(content);
                            return ShowContentResult.SHOWN;
                        });
        assertTrue(
                mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true));
        when(mMockBottomSheetController.getCurrentSheetContent())
                .thenReturn(mCoordinator.getSheetContentForTesting());
        verify(mMockBottomSheetController)
                .addObserver(mBottomSheetObserverArgumentCaptor.capture());
        BottomSheetObserver coordinatorObserver = mBottomSheetObserverArgumentCaptor.getValue();
        assertNotNull(
                "Coordinator's observer should be set after successful show.", coordinatorObserver);
        verify(mMockBottomSheetController).addObserver(eq(coordinatorObserver));
        doAnswer(
                        invocation -> {
                            coordinatorObserver.onSheetStateChanged(
                                    SheetState.HIDDEN, StateChangeReason.NONE);
                            return null;
                        })
                .when(mMockBottomSheetController)
                .hideContent(any(), anyBoolean(), anyInt());
        return coordinatorObserver;
    }

    @Test
    public void testShowBottomSheet_Success_ShowsAndObserves() {
        simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(
                        mBottomSheetContentArgumentCaptor.capture(), eq(true));
        verify(mMockBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mContext).registerComponentCallbacks(any(ComponentCallbacks.class));
        verify(mKeyboardDelegate)
                .addKeyboardVisibilityListener(
                        any(KeyboardVisibilityDelegate.KeyboardVisibilityListener.class));
        verify(mMockModalDialogManager).addObserver(any(ModalDialogManagerObserver.class));
        assertNotNull(mBottomSheetContentArgumentCaptor.getValue());
        assertTrue(mCoordinator.isSheetCurrentlyManagedForTesting());
    }

    private void stubMockSheetContent() {
        doReturn(mMockTabBottomSheetContent)
                .when(mMockContentProvider)
                .createContent(
                        any(View.class),
                        anyFloat(),
                        anyFloat(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        any(Runnable.class),
                        any(),
                        any(Runnable.class));
    }

    @Test
    public void testShowBottomSheet_Failed_CleansUpWithoutHiding() {
        stubMockSheetContent();
        when(mMockBottomSheetController.requestShowContentWithResult(
                        eq(mMockTabBottomSheetContent), eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        assertFalse(
                mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true));

        verify(mMockBottomSheetController)
                .requestShowContentWithResult(eq(mMockTabBottomSheetContent), eq(true));
        verify(mMockBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mMockBottomSheetController, never()).addObserver(any(BottomSheetObserver.class));
        verify(mMockTabBottomSheetContent).destroy();
        assertNull(mCoordinator.getSheetContentForTesting());
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());
    }

    @Test
    public void testShowBottomSheet_Unknown_ThrowsIllegalStateException() {
        stubMockSheetContent();
        when(mMockBottomSheetController.requestShowContentWithResult(
                        eq(mMockTabBottomSheetContent), eq(true)))
                .thenReturn(ShowContentResult.UNKNOWN);

        assertThrows(
                IllegalStateException.class,
                () ->
                        mCoordinator.tryToShowBottomSheet(
                                /* animate= */ true, /* startsExpanded= */ true));

        verify(mMockBottomSheetController)
                .requestShowContentWithResult(eq(mMockTabBottomSheetContent), eq(true));
        verify(mMockBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mMockBottomSheetController, never()).addObserver(any(BottomSheetObserver.class));
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());
    }

    @Test
    public void testShowBottomSheet_MultipleCalls_DoesNotAddMultipleObservers() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController, times(1)).addObserver(any(BottomSheetObserver.class));

        // Simulate suppression by setting mIsShowingTabBottomSheet to false via callback.
        observer.onSheetContentChanged(mock(BottomSheetContent.class));
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());

        // Try to show again.
        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);

        // Verify addObserver was not called again (total times should still be 1).
        verify(mMockBottomSheetController, times(1)).addObserver(any(BottomSheetObserver.class));
    }

    @Test
    public void testDestroy_WhenShown_HidesAndCleansUp() {
        simulateShowSuccessAndGetObserver();
        assertTrue(mCoordinator.isSheetCurrentlyManagedForTesting());
        mCoordinator.destroy();

        verify(mMockBottomSheetController)
                .hideContent(
                        any(TabBottomSheetContent.class), eq(false), eq(StateChangeReason.NONE));
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());
    }

    @Test
    public void testDestroy_TearsDownPeekViewManagerThroughCoBrowseViews() {
        PeekViewManager peekViewManager = mock(PeekViewManager.class);
        when(peekViewManager.getModel())
                .thenReturn(
                        new PropertyModel.Builder(TabBottomSheetPeekProperties.ALL_KEYS).build());
        doReturn(peekViewManager).when(mCoBrowseViews).getOrCreatePeekViewManager();
        simulateShowSuccessAndGetObserver();

        mCoordinator.destroy();

        // The manager must be torn down through CoBrowseViews so that its cached reference is
        // cleared as well; otherwise the next show would reuse a destroyed manager that no longer
        // observes state changes. See b/559305257.
        verify(mCoBrowseViews).destroyPeekViewManager();
    }

    @Test
    public void testShowFailure_CleansUpPeekViewManagerThroughCoBrowseViews() {
        PeekViewManager peekViewManager = mock(PeekViewManager.class);
        when(peekViewManager.getModel())
                .thenReturn(
                        new PropertyModel.Builder(TabBottomSheetPeekProperties.ALL_KEYS).build());
        doReturn(peekViewManager).when(mCoBrowseViews).getOrCreatePeekViewManager();
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);

        verify(mCoBrowseViews).destroyPeekViewManager();
    }

    @Test
    public void testDestroy_WhenNotShown_CleansUp() {
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);
        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);
        clearInvocations(mMockBottomSheetController);
        mCoordinator.destroy();

        verify(mMockBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());
    }

    @Test
    public void testShowBottomSheet_Queued_HidesContentBeforeDestroying() {
        stubMockSheetContent();
        when(mMockBottomSheetController.requestShowContentWithResult(
                        eq(mMockTabBottomSheetContent), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        assertFalse(
                mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true));

        verify(mMockBottomSheetController)
                .requestShowContentWithResult(eq(mMockTabBottomSheetContent), eq(true));
        verify(mMockBottomSheetController, never()).addObserver(any(BottomSheetObserver.class));
        InOrder inOrder = inOrder(mMockBottomSheetController, mMockTabBottomSheetContent);
        inOrder.verify(mMockBottomSheetController)
                .hideContent(eq(mMockTabBottomSheetContent), eq(false), eq(StateChangeReason.NONE));
        inOrder.verify(mMockTabBottomSheetContent).destroy();
        assertNull(mCoordinator.getSheetContentForTesting());
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());
    }

    @Test
    public void testDestroy_WhenSuppressed_HidesContent() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        TabBottomSheetContent content = mCoordinator.getSheetContentForTesting();
        assertNotNull(content);

        // Simulate suppression by another sheet so mIsShowingTabBottomSheet becomes false while
        // mSheetContent remains queued.
        observer.onSheetContentChanged(mMockOtherSheetContent);
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());
        clearInvocations(mMockBottomSheetController);

        mCoordinator.destroy();

        verify(mMockBottomSheetController)
                .hideContent(eq(content), eq(false), eq(StateChangeReason.NONE));
        assertNull(mCoordinator.getSheetContentForTesting());
    }

    @Test
    public void testShowBottomSheet_ContentHasCustomLifecycle() {
        simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(
                        mBottomSheetContentArgumentCaptor.capture(), eq(true));
        TabBottomSheetContent content = mBottomSheetContentArgumentCaptor.getValue();
        assertNotNull(content);
        assertTrue(content.hasCustomLifecycle());
    }

    @Test
    public void testCorrectFullHeightRatio_WithoutKeyboard() {
        when(mKeyboardDelegate.isKeyboardObscuring(eq(mView))).thenReturn(false);
        simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(
                        mBottomSheetContentArgumentCaptor.capture(), eq(true));
        TabBottomSheetContent content = mBottomSheetContentArgumentCaptor.getValue();
        assertNotNull(content);
        assertEquals(HeightMode.WRAP_CONTENT, content.getFullHeightRatio(), EPSILON);
    }

    @Test
    public void testMaxResizeContentHeightRatio_Default() {
        simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(
                        mBottomSheetContentArgumentCaptor.capture(), eq(true));
        TabBottomSheetContent content = mBottomSheetContentArgumentCaptor.getValue();
        assertNotNull(content);
        assertEquals(
                BottomSheetContent.MAX_HEIGHT_RATIO,
                content.getMaxResizeContentHeightRatio(),
                EPSILON);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET_FULL_HEIGHT + ":full_height_ratio/0.85")
    public void testMaxResizeContentHeightRatio_WithCustomFinchParam() {
        simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(
                        mBottomSheetContentArgumentCaptor.capture(), eq(true));
        TabBottomSheetContent content = mBottomSheetContentArgumentCaptor.getValue();
        assertNotNull(content);
        assertEquals(0.85f, content.getMaxResizeContentHeightRatio(), EPSILON);
    }

    @Test
    public void testCorrectFullHeightRatio_WithKeyboard() {
        when(mKeyboardDelegate.isKeyboardObscuring(eq(mView))).thenReturn(true);
        simulateShowSuccessAndGetObserver();
        verify(mMockBottomSheetController)
                .requestShowContentWithResult(
                        mBottomSheetContentArgumentCaptor.capture(), eq(true));
        TabBottomSheetContent content = mBottomSheetContentArgumentCaptor.getValue();
        assertNotNull(content);
        assertEquals(HeightMode.WRAP_CONTENT, content.getFullHeightRatio(), EPSILON);
    }

    @Test
    public void testComponentCallbacksRegistration() {
        simulateShowSuccessAndGetObserver();
        verify(mContext).registerComponentCallbacks(any(ComponentCallbacks.class));

        mCoordinator.destroy();
        verify(mContext).unregisterComponentCallbacks(any(ComponentCallbacks.class));
    }

    @Test
    public void testDoNotExpandWhenInsufficientSpace() {
        when(mMockBottomSheetController.getContainerHeight())
                .thenReturn(INSUFFICIENT_CONTAINER_HEIGHT);
        simulateShowSuccessAndGetObserver();

        verify(mMockBottomSheetController, never()).expandSheet();
    }

    @Test
    public void testDoNotExpandWhenInsufficientViewportSpace() {
        // Setup a very small viewport height
        mDecorView.layout(0, 0, CONTAINER_WIDTH, 50);

        simulateShowSuccessAndGetObserver();

        // Flush the looper to run the runnable posted in tryToShowBottomSheet()
        ShadowLooper.idleMainLooper();

        // expandSheet(true) should NOT have been called because viewport height is insufficient
        verify(mMockBottomSheetController, never()).expandSheet(anyBoolean());
        verify(mMockSheetEventsCallback).onBottomSheetOpened(false);
    }

    @Test
    public void testOnConfigurationChanged() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        verify(mContext).registerComponentCallbacks(mComponentCallbacksArgumentCaptor.capture());
        ComponentCallbacks callbacks = mComponentCallbacksArgumentCaptor.getValue();

        // Simulate configuration change
        callbacks.onConfigurationChanged(new Configuration());

        assertTrue(mCoordinator.isExpectingLayoutChangeForTesting());

        // Trigger the layout changed
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        verify(mMockBottomSheetController).collapseSheet(true);
        assertFalse(mCoordinator.isExpectingLayoutChangeForTesting());
    }

    @Test
    public void testAllowFullscreenImeOnLandscape() {
        simulateShowSuccessAndGetObserver();

        verify(mContext).registerComponentCallbacks(mComponentCallbacksArgumentCaptor.capture());
        ComponentCallbacks callbacks = mComponentCallbacksArgumentCaptor.getValue();

        Configuration landscapeConfig = new Configuration();
        landscapeConfig.orientation = Configuration.ORIENTATION_LANDSCAPE;
        callbacks.onConfigurationChanged(landscapeConfig);

        verify(mMockWebUi).setAllowFullscreenIme(true);

        Configuration portraitConfig = new Configuration();
        portraitConfig.orientation = Configuration.ORIENTATION_PORTRAIT;
        callbacks.onConfigurationChanged(portraitConfig);

        verify(mMockWebUi).setAllowFullscreenIme(false);
    }

    @Test
    public void testTouchEventObserverRegistration() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // State HALF should add observer
        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        verify(mMockTouchEventProvider)
                .addTouchEventObserver(mTouchEventObserverArgumentCaptor.capture());
        TouchEventObserver touchEventObserver = mTouchEventObserverArgumentCaptor.getValue();
        assertNotNull(touchEventObserver);

        // State HIDDEN should remove observer
        observer.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.NONE);
        verify(mMockTouchEventProvider, atLeastOnce())
                .removeTouchEventObserver(eq(touchEventObserver));
    }

    @Test
    public void testOnlyUpdateAlphaWhenScrolling() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.PEEK);

        float sentinelAlpha = 0.7f;
        mCoordinatorModel.set(TabBottomSheetProperties.PEEK_STATE_ALPHA, sentinelAlpha);

        observer.onSheetOffsetChanged(0.5f, 500f);

        assertEquals(
                sentinelAlpha,
                mCoordinatorModel.get(TabBottomSheetProperties.PEEK_STATE_ALPHA),
                EPSILON);

        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);

        observer.onSheetOffsetChanged(0.5f, 600f);
        assertTrue(
                sentinelAlpha != mCoordinatorModel.get(TabBottomSheetProperties.PEEK_STATE_ALPHA));
    }

    @Test
    public void testOnSheetOffsetChanged_WhenSheetContentNull_DoesNotThrow() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Destroy coordinator so mSheetContent is cleaned up and null.
        mCoordinator.destroy();
        assertNull(mCoordinator.getSheetContentForTesting());
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());

        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);

        // onSheetOffsetChanged during settle animation when content is null must not throw.
        observer.onSheetOffsetChanged(0.5f, 250f);
    }

    @Test
    public void testOnSheetOffsetChanged_WhenNotShowingTabBottomSheet_DoesNotThrow() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Swap out content to simulate another feature opening in BottomSheetController.
        observer.onSheetContentChanged(mock(BottomSheetContent.class));
        assertFalse(mCoordinator.isSheetCurrentlyManagedForTesting());

        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);

        // onSheetOffsetChanged when tab bottom sheet is not currently showing must not throw.
        observer.onSheetOffsetChanged(0.5f, 250f);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnSheetOffsetChanged_WithResizing_WhenContentNullDuringSettle_DoesNotThrow() {
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Destroy coordinator so mSheetContent is cleaned up and null during settle.
        mCoordinator.destroy();
        assertNull(mCoordinator.getSheetContentForTesting());

        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);

        observer.onSheetOffsetChanged(0.5f, 250f);
        verify(mockStrategy, never())
                .onSheetOffsetChanged(anyFloat(), anyFloat(), anyFloat(), anyFloat());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnSheetOffsetChanged_WithResizing_CallsResizingStrategy() {
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);
        when(mMockBottomSheetController.getContainerHeight()).thenReturn(CONTAINER_HEIGHT);

        observer.onSheetOffsetChanged(0.5f, 500f);

        verify(mockStrategy)
                .onSheetOffsetChanged(anyFloat(), anyFloat(), anyFloat(), eq((float) MAX_OFFSET));
    }

    @Test
    public void testTouchEventObserver_OnInterceptTouchEvent() {
        verifyTouchEventObserverSingleTapCollapses(SheetState.FULL);
    }

    @Test
    public void testTouchEventObserver_OnInterceptTouchEvent_HalfState() {
        verifyTouchEventObserverSingleTapCollapses(SheetState.HALF);
    }

    private void verifyTouchEventObserverSingleTapCollapses(@SheetState int state) {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.getSheetState()).thenReturn(state);
        observer.onSheetStateChanged(state, StateChangeReason.NONE);
        verify(mMockTouchEventProvider)
                .addTouchEventObserver(mTouchEventObserverArgumentCaptor.capture());
        TouchEventObserver touchEventObserver = mTouchEventObserverArgumentCaptor.getValue();

        // Passing a single-tap sequence (ACTION_DOWN + ACTION_UP) should not consume the events
        // (returns false) and should trigger GestureDetector#onSingleTapUp to collapse the sheet.
        MotionEvent downEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        MotionEvent upEvent = MotionEvent.obtain(0, 10, MotionEvent.ACTION_UP, 0, 0, 0);
        assertFalse(touchEventObserver.onInterceptTouchEvent(downEvent));
        assertFalse(touchEventObserver.onInterceptTouchEvent(upEvent));
        verify(mMockBottomSheetController).collapseSheet(true);
    }

    @Test
    public void testOnSheetStateChanged_Peek_recordsMetric() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        UserActionTester userActionTester = new UserActionTester();
        doReturn(TabBottomSheetClientType.GLIC).when(mCoBrowseViews).getClientType();
        try {
            observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
            assertEquals(1, userActionTester.getActionCount("Glic.Instance.Show.PeekView"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnSheetStateChanged_Expanded_recordsMetric() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        UserActionTester userActionTester = new UserActionTester();
        doReturn(TabBottomSheetClientType.GLIC).when(mCoBrowseViews).getClientType();
        try {
            // 1. Transitioning from HIDDEN (non-expanded) to HALF (expanded) should record metric.
            observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
            assertEquals(1, userActionTester.getActionCount("Glic.Instance.Show.BottomSheet"));

            // 2. Transitioning between open expanded states (HALF to FULL) should NOT record metric
            // again.
            observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
            assertEquals(1, userActionTester.getActionCount("Glic.Instance.Show.BottomSheet"));

            // 3. Transitioning from FULL to PEEK (non-expanded) then back to HALF (expanded) should
            // record it a second time.
            observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
            observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
            assertEquals(2, userActionTester.getActionCount("Glic.Instance.Show.BottomSheet"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testGestureListener_Scroll() {
        simulateShowSuccessAndGetObserver();

        GestureDetector.SimpleOnGestureListener listener =
                mCoordinator.getGestureListenerForTesting();

        MotionEvent e1 = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        MotionEvent e2Small =
                MotionEvent.obtain(
                        0,
                        0,
                        MotionEvent.ACTION_MOVE,
                        0,
                        ViewUtils.dpToPx(mContext, SMALL_SCROLL_DP),
                        0);
        MotionEvent e2Large =
                MotionEvent.obtain(
                        0,
                        0,
                        MotionEvent.ACTION_MOVE,
                        0,
                        ViewUtils.dpToPx(mContext, LARGE_SCROLL_DP),
                        0);

        // Small scroll should not collapse
        listener.onScroll(e1, e2Small, 0, SMALL_SCROLL_DP);
        verify(mMockBottomSheetController, never()).collapseSheet(true);

        // Large scroll should collapse
        listener.onScroll(e1, e2Large, 0, LARGE_SCROLL_DP);
        verify(mMockBottomSheetController).collapseSheet(true);
    }

    @Test
    public void testGestureListener_Fling() {
        simulateShowSuccessAndGetObserver();

        GestureDetector.SimpleOnGestureListener listener =
                mCoordinator.getGestureListenerForTesting();

        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);

        // Small fling should not collapse
        listener.onFling(event, event, 0, ViewUtils.dpToPx(mContext, SMALL_FLING_DP));
        verify(mMockBottomSheetController, never()).collapseSheet(true);

        // Large fling should collapse
        listener.onFling(event, event, 0, ViewUtils.dpToPx(mContext, LARGE_FLING_DP));
        verify(mMockBottomSheetController).collapseSheet(true);
    }

    @Test
    public void testGestureListener_SingleTap() {
        simulateShowSuccessAndGetObserver();

        GestureDetector.SimpleOnGestureListener listener =
                mCoordinator.getGestureListenerForTesting();

        MotionEvent upEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 0, 0, 0);

        // Single tap in HALF state should collapse the sheet.
        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.HALF);
        assertTrue(listener.onSingleTapUp(upEvent));
        verify(mMockBottomSheetController).collapseSheet(true);
        clearInvocations(mMockBottomSheetController);

        // Single tap in FULL state should collapse the sheet.
        when(mMockBottomSheetController.getSheetState()).thenReturn(SheetState.FULL);
        assertTrue(listener.onSingleTapUp(upEvent));
        verify(mMockBottomSheetController).collapseSheet(true);
        clearInvocations(mMockBottomSheetController);

        // Single tap in non-expanded states should not collapse the sheet.
        for (@SheetState
        int state : new int[] {SheetState.PEEK, SheetState.SCROLLING, SheetState.HIDDEN}) {
            when(mMockBottomSheetController.getSheetState()).thenReturn(state);
            assertFalse(listener.onSingleTapUp(upEvent));
            verify(mMockBottomSheetController, never()).collapseSheet(anyBoolean());
        }
    }

    @Test
    public void testGestureListener_DoubleTapAndLongPress() {
        simulateShowSuccessAndGetObserver();

        GestureDetector.SimpleOnGestureListener listener =
                mCoordinator.getGestureListenerForTesting();

        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);

        listener.onDoubleTap(event);
        verify(mMockBottomSheetController).collapseSheet(true);

        listener.onLongPress(event);
        // Verify it was called twice now
        verify(mMockBottomSheetController, times(2)).collapseSheet(true);
    }

    @Test
    public void testOnConfigurationChanged_whileNotManaged() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        verify(mContext).registerComponentCallbacks(mComponentCallbacksArgumentCaptor.capture());
        ComponentCallbacks callbacks = mComponentCallbacksArgumentCaptor.getValue();

        // Destroy the coordinator so it's no longer managed
        mCoordinator.destroy();

        // Configuration change should not run its internal logic
        callbacks.onConfigurationChanged(new Configuration());

        assertFalse(mCoordinator.isExpectingLayoutChangeForTesting());

        // Try invoking layout change, nothing should happen
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // Collapse sheet should NOT be called after destruction (aside from the one in destroy())
        // In destroy(), hideContent is called, but collapseSheet is what the runnable does.
        verify(mMockBottomSheetController, never()).collapseSheet(anyBoolean());
        assertFalse(mCoordinator.isExpectingLayoutChangeForTesting());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnContainerSizeChanged_resizingEnabled() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnSheetContentShown_resizingEnabled_setsFlexibleHeight() {
        simulateShowSuccessAndGetObserver();
        ShadowLooper.idleMainLooper();

        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        assertEquals(ViewGroup.LayoutParams.MATCH_PARENT, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW)
    public void testOnSheetContentShown_resizingDisabled_setsDesiredFixedHeight() {
        simulateShowSuccessAndGetObserver();
        ShadowLooper.idleMainLooper();

        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        int expectedFixedHeight = (int) (MAX_OFFSET * FULL_HEIGHT_RATIO);
        assertEquals(expectedFixedHeight, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW)
    public void testOnContainerSizeChanged_resizingDisabled_alwaysSetsDesiredFixedHeight() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        int expectedFixedHeight = (int) (MAX_OFFSET * FULL_HEIGHT_RATIO);

        // First call with matching height
        when(mMockBottomSheetController.getContainerHeight()).thenReturn(expectedFixedHeight);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, expectedFixedHeight);
        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        assertEquals(expectedFixedHeight, expandedContent.getLayoutParams().height);

        // Subsequent call even when container height differs from desired fixed height:
        // does NOT fall back to flexible height (MATCH_PARENT) when resizing is disabled.
        when(mMockBottomSheetController.getContainerHeight()).thenReturn(expectedFixedHeight - 50);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, expectedFixedHeight - 50);
        assertEquals(expectedFixedHeight, expandedContent.getLayoutParams().height);

        // Multiple calls continue to maintain fixed height
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(expectedFixedHeight, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW)
    public void testOnContainerBottomMarginChanged_resizingDisabled_updatesDesiredFixedHeight() {
        int initialBottomMargin = 400;
        when(mMockBottomSheetController.isAnchoredToBottomControls()).thenReturn(true);
        when(mMockBottomSheetController.getContainerBottomMargin()).thenReturn(initialBottomMargin);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        ShadowLooper.idleMainLooper();

        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        // viewportHeight - initialBottomMargin = 1000 - 400 = 600
        assertEquals(600, expandedContent.getLayoutParams().height);

        int newMargin = 500;
        when(mMockBottomSheetController.getContainerBottomMargin()).thenReturn(newMargin);
        observer.onContainerBottomMarginChanged(newMargin);

        // viewportHeight - newMargin = 1000 - 500 = 500
        assertEquals(500, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testFixedHeightCalculation_UsesLandscapeRatio() {
        Configuration landscapeConfig = new Configuration();
        landscapeConfig.orientation = Configuration.ORIENTATION_LANDSCAPE;

        Resources resources = mock();
        when(mContext.getResources()).thenReturn(resources);
        when(resources.getConfiguration()).thenReturn(landscapeConfig);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        int expectedLandscapeHeight = (int) (MAX_OFFSET * SMALL_SCREEN_HEIGHT_RATIO);
        when(mMockBottomSheetController.getContainerHeight()).thenReturn(expectedLandscapeHeight);

        observer.onContainerSizeChanged(CONTAINER_WIDTH, expectedLandscapeHeight);

        View expandedContent = mView.findViewById(R.id.expanded_content_group);

        assertEquals(expectedLandscapeHeight, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnSheetStateChanged_Scrolling_NotSmallScreen_ResizingStatusTrue() {
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.isSmallScreen()).thenReturn(false);

        observer.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        verify(mockStrategy).onSheetResizingStatusChanged(true);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnSheetStateChanged_Scrolling_SmallScreen_ResizingStatusFalse() {
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.isSmallScreen()).thenReturn(true);

        observer.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        verify(mockStrategy).onSheetResizingStatusChanged(false);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testOnSheetStateChanged_NotScrolling_ResizingStatusFalse() {
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.isSmallScreen()).thenReturn(false);

        // HALF state: not scrolling -> onSheetResizingStatusChanged(false)
        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        verify(mockStrategy).onSheetResizingStatusChanged(false);

        clearInvocations(mockStrategy);

        // FULL state: not scrolling -> onSheetResizingStatusChanged(false)
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        verify(mockStrategy).onSheetResizingStatusChanged(false);

        clearInvocations(mockStrategy);

        // PEEK state: not scrolling -> onSheetResizingStatusChanged(false)
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        verify(mockStrategy).onSheetResizingStatusChanged(false);

        clearInvocations(mockStrategy);

        // Small screen and not scrolling -> onSheetResizingStatusChanged(false)
        when(mMockBottomSheetController.isSmallScreen()).thenReturn(true);
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        verify(mockStrategy).onSheetResizingStatusChanged(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testOnSheetStateChanged_ResizingDisabled_ResizingStrategyNotCalled() {
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        when(mMockBottomSheetController.isSmallScreen()).thenReturn(false);

        observer.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        verify(mockStrategy, never()).onSheetResizingStatusChanged(anyBoolean());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_RESIZE_WEBVIEW
    })
    public void testResizingStrategy_Lifecycle() {
        assertNull(mCoordinator.getResizingStrategyForTesting());
        simulateShowSuccessAndGetObserver();
        assertNotNull(mCoordinator.getResizingStrategyForTesting());
        mCoordinator.destroy();
        assertNull(mCoordinator.getResizingStrategyForTesting());

        clearInvocations(mMockBottomSheetController);
        ResizingStrategy mockStrategy = mock(ResizingStrategy.class);
        ResizingStrategyFactory.setForTesting(mockStrategy);
        createCoordinator();
        assertNull(mCoordinator.getResizingStrategyForTesting());
        simulateShowSuccessAndGetObserver();
        assertEquals(mockStrategy, mCoordinator.getResizingStrategyForTesting());

        mCoordinator.destroy();

        verify(mockStrategy).destroy();
        assertNull(mCoordinator.getResizingStrategyForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testResizingStrategy_NullWhenFeatureDisabled() {
        simulateShowSuccessAndGetObserver();
        assertNull(mCoordinator.getResizingStrategyForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testFixedHeightCalculation_AccountsForBottomControls() {
        int bottomMargin = 400;
        when(mMockBottomSheetController.isAnchoredToBottomControls()).thenReturn(true);
        when(mMockBottomSheetController.getContainerBottomMargin()).thenReturn(bottomMargin);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Run the runnable posted in tryToShowBottomSheet()
        ShadowLooper.idleMainLooper();

        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        assertEquals(
                /* viewportHeight - bottomMargin = 1000 - 400 = 600 */ 600,
                expandedContent.getLayoutParams().height);

        int newMargin = 500;
        when(mMockBottomSheetController.getContainerBottomMargin()).thenReturn(newMargin);
        observer.onContainerBottomMarginChanged(newMargin);

        assertEquals(
                /* viewportHeight - newMargin = 1000 - 500 = 500 */ 500,
                expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testOnContainerSizeChanged_ActivityPaused_ChangesHeight() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        View expandedContent = mView.findViewById(R.id.expanded_content_group);

        when(mWindowAndroid.getActivityState()).thenReturn(ActivityState.PAUSED);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // MAX_OFFSET * FULL_HEIGHT_RATIO = 1000 * 0.7 = 700
        int expectedHeight = (int) (MAX_OFFSET * FULL_HEIGHT_RATIO);
        assertEquals(expectedHeight, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testOnContainerSizeChanged_ActivityStopped_DoesNotChangeHeight() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        int initialHeight = expandedContent.getLayoutParams().height;

        when(mWindowAndroid.getActivityState()).thenReturn(ActivityState.STOPPED);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertEquals(initialHeight, expandedContent.getLayoutParams().height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    public void testOnContainerSizeChanged_ActivityDestroyed_DoesNotChangeHeight() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        View expandedContent = mView.findViewById(R.id.expanded_content_group);
        int initialHeight = expandedContent.getLayoutParams().height;

        when(mWindowAndroid.getActivityState()).thenReturn(ActivityState.DESTROYED);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertEquals(initialHeight, expandedContent.getLayoutParams().height);
    }

    @Test
    public void testKeyboardOpen_FocusOutside_Collapses() {
        simulateShowSuccessAndGetObserver();

        verify(mKeyboardDelegate)
                .addKeyboardVisibilityListener(mKeyboardVisibilityListenerCaptor.capture());
        KeyboardVisibilityDelegate.KeyboardVisibilityListener listener =
                mKeyboardVisibilityListenerCaptor.getValue();
        assertNotNull(listener);

        // Ensure focus is not in the bottom sheet.
        mView.clearFocus();

        listener.keyboardObscuringChanged(true);

        verify(mMockBottomSheetController).collapseSheet(true);
    }

    @Test
    public void testKeyboardOpen_FocusInside_DoesNotCollapse() {
        simulateShowSuccessAndGetObserver();

        verify(mKeyboardDelegate)
                .addKeyboardVisibilityListener(mKeyboardVisibilityListenerCaptor.capture());
        KeyboardVisibilityDelegate.KeyboardVisibilityListener listener =
                mKeyboardVisibilityListenerCaptor.getValue();
        assertNotNull(listener);

        // Request focus inside the bottom sheet.
        mView.requestFocus();

        listener.keyboardObscuringChanged(true);

        verify(mMockBottomSheetController, never()).collapseSheet(true);
    }

    @Test
    public void testKeyboardClosed_DoesNotCollapse() {
        simulateShowSuccessAndGetObserver();

        verify(mKeyboardDelegate)
                .addKeyboardVisibilityListener(mKeyboardVisibilityListenerCaptor.capture());
        KeyboardVisibilityDelegate.KeyboardVisibilityListener listener =
                mKeyboardVisibilityListenerCaptor.getValue();
        assertNotNull(listener);

        listener.keyboardObscuringChanged(false);

        verify(mMockBottomSheetController, never()).collapseSheet(anyBoolean());
    }

    @Test
    public void testKeyboardVisibility_SetsIgnoreClearFocusOnWebUi() {
        simulateShowSuccessAndGetObserver();

        verify(mKeyboardDelegate)
                .addKeyboardVisibilityListener(mKeyboardVisibilityListenerCaptor.capture());
        KeyboardVisibilityDelegate.KeyboardVisibilityListener listener =
                mKeyboardVisibilityListenerCaptor.getValue();
        assertNotNull(listener);

        listener.keyboardObscuringChanged(true);
        verify(mMockWebUi).setIgnoreClearFocus(true);

        listener.keyboardObscuringChanged(false);
        verify(mMockWebUi).setIgnoreClearFocus(false);
    }

    @Test
    public void testModalDialogObserver_RegistrationAndUnregistration() {
        // 1. Show sheet and verify observer registration
        simulateShowSuccessAndGetObserver();
        verify(mMockModalDialogManager).addObserver(mModalDialogManagerObserverCaptor.capture());
        ModalDialogManagerObserver observer = mModalDialogManagerObserverCaptor.getValue();
        assertNotNull(observer);

        // 2. Destroy coordinator and verify observer unregistration
        mCoordinator.destroy();
        verify(mMockModalDialogManager).removeObserver(observer);
    }

    @Test
    public void testModalDialogObserver_TabModalCollapsesSheet() {
        simulateShowSuccessAndGetObserver();
        verify(mMockModalDialogManager).addObserver(mModalDialogManagerObserverCaptor.capture());
        ModalDialogManagerObserver observer = mModalDialogManagerObserverCaptor.getValue();

        // Setup: Mock active tab-modal dialog state
        when(mMockModalDialogManager.getCurrentType()).thenReturn(ModalDialogType.TAB);

        // Trigger observer
        observer.onDialogShown(new View(mContext));

        // Verify sheet collapse is called (via bottom sheet controller)
        verify(mMockBottomSheetController).collapseSheet(eq(true));
    }

    @Test
    public void testModalDialogObserver_AppModalDoesNotCollapseSheet() {
        simulateShowSuccessAndGetObserver();
        verify(mMockModalDialogManager).addObserver(mModalDialogManagerObserverCaptor.capture());
        ModalDialogManagerObserver observer = mModalDialogManagerObserverCaptor.getValue();

        // Setup: Mock active app-modal dialog state
        when(mMockModalDialogManager.getCurrentType()).thenReturn(ModalDialogType.APP);

        // Trigger observer
        observer.onDialogShown(new View(mContext));

        // Verify collapse is NOT triggered
        verify(mMockBottomSheetController, never()).collapseSheet(anyBoolean());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_BOTTOM_SHEET,
        ChromeFeatureList.TAB_BOTTOM_SHEET_EDGE_TO_EDGE
    })
    public void testTopMarginRemovedWhenEdgeToEdgeEnabled() {
        simulateShowSuccessAndGetObserver();
        assertNotNull(mCoordinator.getSheetContentForTesting());
        assertTrue(mCoordinator.getSheetContentForTesting().coversBottomControls());

        // When canCoverBottomControlsSupplier returns false (e.g. another bottom control layer
        // like the tab group toolbar is visible), coversBottomControls() returns false so the
        // sheet does not block those controls.
        mCanCoverBottomControls = false;
        assertFalse(mCoordinator.getSheetContentForTesting().coversBottomControls());

        View webUiContainer = mView.findViewById(R.id.web_ui_container);
        assertEquals(
                0, ((ViewGroup.MarginLayoutParams) webUiContainer.getLayoutParams()).topMargin);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET)
    @DisableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET_EDGE_TO_EDGE)
    public void testTopMarginPreservedWhenEdgeToEdgeDisabled() {
        simulateShowSuccessAndGetObserver();
        assertNotNull(mCoordinator.getSheetContentForTesting());
        assertFalse(mCoordinator.getSheetContentForTesting().coversBottomControls());

        int topMarginPx =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.tab_bottom_sheet_web_ui_top_margin);
        View webUiContainer = mView.findViewById(R.id.web_ui_container);
        assertEquals(
                topMarginPx,
                ((ViewGroup.MarginLayoutParams) webUiContainer.getLayoutParams()).topMargin);
    }

    @Test
    public void testMetrics_Glic_CurrentStateAndTransitions() {
        // Re-create coordinator with GLIC client type
        recreateCoordinatorWithClientType(TabBottomSheetClientType.GLIC);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Initial entry to PEEK state via SWIPE (1 = SWIPE)
        HistogramWatcher stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.CurrentState", 1); // 1 = PEEK
        HistogramWatcher reasonWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.StateChangeReason.Peek", 1); // 1 = SWIPE
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.SWIPE);
        stateWatcher.assertExpected();
        reasonWatcher.assertExpected();

        // Transition to FULL
        HistogramWatcher transitionWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.StateTransition", 2); // 2 = PEEK_TO_FULL
        stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.CurrentState", 3); // 3 = FULL
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        transitionWatcher.assertExpected();
        stateWatcher.assertExpected();

        // Transition to HALF
        transitionWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.StateTransition", 6); // 6 = FULL_TO_HALF
        stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.CurrentState", 2); // 2 = HALF
        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        transitionWatcher.assertExpected();
        stateWatcher.assertExpected();

        // Transition to HIDDEN via BACK_PRESS (2 = BACK_PRESS)
        stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.CurrentState", 0); // 0 = HIDDEN
        reasonWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.Glic.StateChangeReason.Hidden",
                        2); // 2 = BACK_PRESS
        observer.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.BACK_PRESS);
        stateWatcher.assertExpected();
        reasonWatcher.assertExpected();
    }

    @Test
    public void testMetrics_ContextualTasks_CurrentStateAndTransitions() {
        // Re-create coordinator with CONTEXTUAL_TASKS client type
        recreateCoordinatorWithClientType(TabBottomSheetClientType.CONTEXTUAL_TASKS);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Initial entry to FULL state
        HistogramWatcher stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.ContextualTasks.CurrentState", 3); // 3 = FULL
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        stateWatcher.assertExpected();

        // Transition to PEEK
        HistogramWatcher transitionWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.ContextualTasks.StateTransition",
                        5); // 5 = FULL_TO_PEEK
        stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.ContextualTasks.CurrentState", 1); // 1 = PEEK
        HistogramWatcher reasonWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.ContextualTasks.StateChangeReason.Peek",
                        3); // 3 = TAP_SCRIM
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.TAP_SCRIM);
        transitionWatcher.assertExpected();
        stateWatcher.assertExpected();
        reasonWatcher.assertExpected();

        // Close sheet via onSheetContentChanged (should record reason as NONE = 0)
        stateWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.ContextualTasks.CurrentState", 0); // 0 = HIDDEN
        reasonWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabBottomSheet.ContextualTasks.StateChangeReason.Hidden",
                        0); // 0 = NONE
        observer.onSheetContentChanged(null);
        stateWatcher.assertExpected();
        reasonWatcher.assertExpected();
    }

    @Test
    public void testUpdateRoundingEdges_FullWidth() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        RoundedCornerOutlineProvider outlineProvider = mCoordinator.getOutlineProviderForTesting();

        when(mMockBottomSheetController.isFullWidth()).thenReturn(true);
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);

        assertFalse(outlineProvider.isTopEdgeRounded());
    }

    @Test
    public void testUpdateRoundingEdges_FullWidth_Expanded() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        RoundedCornerOutlineProvider outlineProvider = mCoordinator.getOutlineProviderForTesting();

        when(mMockBottomSheetController.isFullWidth()).thenReturn(true);
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        assertFalse(outlineProvider.isTopEdgeRounded());

        observer.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);
        assertTrue(outlineProvider.isTopEdgeRounded());

        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        assertTrue(outlineProvider.isTopEdgeRounded());

        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        assertTrue(outlineProvider.isTopEdgeRounded());
    }

    @Test
    public void testUpdateRoundingEdges_NotFullWidth() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        RoundedCornerOutlineProvider outlineProvider = mCoordinator.getOutlineProviderForTesting();

        when(mMockBottomSheetController.isFullWidth()).thenReturn(false);
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);

        assertTrue(outlineProvider.isTopEdgeRounded());
    }

    @Test
    public void testUpdateRoundingEdges_FullWidth_OnContainerSizeChanged() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        RoundedCornerOutlineProvider outlineProvider = mCoordinator.getOutlineProviderForTesting();

        when(mMockBottomSheetController.isFullWidth()).thenReturn(true);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertFalse(outlineProvider.isTopEdgeRounded());
    }

    @Test
    public void testUpdateRoundingEdges_NotFullWidth_OnContainerSizeChanged() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        RoundedCornerOutlineProvider outlineProvider = mCoordinator.getOutlineProviderForTesting();

        when(mMockBottomSheetController.isFullWidth()).thenReturn(false);
        observer.onContainerSizeChanged(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertTrue(outlineProvider.isTopEdgeRounded());
    }

    @Test
    public void testUpdateRoundingEdges_BeforePost() {
        assertShowRoundingBeforePost(true, false, false);
        TabBottomSheetContent content = mCoordinator.getSheetContentForTesting();
        assertNotNull(content);
        assertFalse(content.shouldRoundTopCornersAtPeek());
        assertShowRoundingBeforePost(false, false, true);
        assertShowRoundingBeforePost(true, true, true);
    }

    private void assertShowRoundingBeforePost(
            boolean isFullWidth, boolean startsExpanded, boolean expectedRounded) {
        mCoordinator.destroy();
        createCoordinator();
        when(mMockBottomSheetController.isFullWidth()).thenReturn(isFullWidth);
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        assertTrue(mCoordinator.tryToShowBottomSheet(/* animate= */ true, startsExpanded));
        assertEquals(
                expectedRounded, mCoordinator.getOutlineProviderForTesting().isTopEdgeRounded());
    }

    @Test
    public void testSheetEventsCallback_onBottomSheetOpened_SuppressedDuringHide() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // 1. Initial show should trigger onBottomSheetOpened(true).
        verify(mMockSheetEventsCallback).onBottomSheetOpened(true);

        // 2. Transition to hiding.
        when(mMockBottomSheetController.isSheetHiding()).thenReturn(true);

        // 3. Call onSheetStateChanged to SCROLLING (part of hiding flow).
        observer.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        // 4. Verify onBottomSheetOpened was NOT called again.
        verify(mMockSheetEventsCallback, times(1)).onBottomSheetOpened(anyBoolean());
    }

    @Test
    public void testSheetEventsCallback_onBottomSheetOpened_NotSuppressedDuringNormalTransition() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();

        // Initial show triggers onBottomSheetOpened(true).
        verify(mMockSheetEventsCallback).onBottomSheetOpened(true);

        // Transitioning to SCROLLING but NOT hiding (e.g. manual user drag or normal expansion
        // animation).
        when(mMockBottomSheetController.isSheetHiding()).thenReturn(false);
        observer.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        // Verify onBottomSheetOpened was called with true (expanded).
        verify(mMockSheetEventsCallback, times(2)).onBottomSheetOpened(true);
    }

    @Test
    public void testAccessibilityFocusSentOnStableStates() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        List<Integer> sentEvents = new ArrayList<>();
        mView.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void sendAccessibilityEvent(View host, int eventType) {
                        super.sendAccessibilityEvent(host, eventType);
                        sentEvents.add(eventType);
                    }
                });

        // 1. Transition to a stable showing state (HALF)
        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);

        // Verify accessibility focus event was sent
        assertEquals(List.of(AccessibilityEvent.TYPE_VIEW_FOCUSED), sentEvents);

        sentEvents.clear();

        // 2. Transition to stable showing state (FULL)
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        // Verify it was called again (1 time after clearing)
        assertEquals(List.of(AccessibilityEvent.TYPE_VIEW_FOCUSED), sentEvents);
    }

    @Test
    public void testPlaceholderAllowedSupplier_UpdatesOnSheetStateChanged() {
        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        ArgumentCaptor<NullableObservableSupplier<Boolean>> captor = captor();
        verify(mCoBrowseViews).setPlaceholderAllowedSupplier(captor.capture());
        NullableObservableSupplier<Boolean> supplier = captor.getValue();
        assertNotNull(supplier);

        // Initially false.
        assertEquals(false, supplier.get());

        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        assertEquals(true, supplier.get());

        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        assertEquals(false, supplier.get());

        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        assertEquals(true, supplier.get());

        observer.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.NONE);
        assertEquals(false, supplier.get());
    }

    @Test
    public void testHandleBackPress_TriggersOnBackPressed() {
        boolean[] backPressedCalled = new boolean[1];
        mCoordinator =
                new TabBottomSheetCoordinator(
                        mContext,
                        mWindowAndroid,
                        mMockBottomSheetController,
                        () -> mCanCoverBottomControls,
                        mMockTouchEventProvider,
                        mCoBrowseViews,
                        mMockSheetEventsCallback,
                        () -> backPressedCalled[0] = true);
        simulateShowSuccessAndGetObserver();
        TabBottomSheetContent content = mCoordinator.getSheetContentForTesting();
        assertNotNull(content);
        assertTrue(content.handleBackPress());
        assertTrue(backPressedCalled[0]);
    }

    @Test
    public void testSheetContent_NoCloseWatcher() {
        simulateShowSuccessAndGetObserver();
        TabBottomSheetContent content = mCoordinator.getSheetContentForTesting();
        assertNotNull(content);
        assertFalse(content.getBackPressStateChangedSupplier().get());
    }

    @Test
    public void testSheetContent_RoutesBackToCloseWatcher() {
        SettableNonNullObservableSupplier<Boolean> backPressStateSupplier =
                ObservableSuppliers.createNonNull(false);
        doReturn(backPressStateSupplier)
                .when(mCoBrowseViews)
                .getCloseWatcherBackPressStateSupplier();
        boolean[] backPressedCalled = new boolean[1];
        mCoordinator =
                new TabBottomSheetCoordinator(
                        mContext,
                        mWindowAndroid,
                        mMockBottomSheetController,
                        () -> mCanCoverBottomControls,
                        mMockTouchEventProvider,
                        mCoBrowseViews,
                        mMockSheetEventsCallback,
                        () -> backPressedCalled[0] = true);
        simulateShowSuccessAndGetObserver();
        TabBottomSheetContent content = mCoordinator.getSheetContentForTesting();
        assertNotNull(content);

        assertEquals(backPressStateSupplier, content.getBackPressStateChangedSupplier());
        backPressStateSupplier.set(true);
        clearInvocations(mMockBottomSheetController);
        content.onBackPressed();
        verify(mCoBrowseViews).handleCloseWatcherBackPress();
        // The CloseWatcher, not the sheet, handles the back press.
        assertFalse(backPressedCalled[0]);
        verify(mMockBottomSheetController, never()).collapseSheet(anyBoolean());
    }

    private void setupMockContentProvider() {
        doAnswer(
                        (InvocationOnMock invocation) ->
                                new TestTabBottomSheetContent(
                                        invocation.getArgument(0),
                                        invocation.getArgument(1),
                                        invocation.getArgument(2),
                                        invocation.getArgument(3),
                                        invocation.getArgument(4),
                                        invocation.getArgument(5),
                                        invocation.getArgument(6),
                                        invocation.getArgument(7),
                                        invocation.getArgument(8)))
                .when(mMockContentProvider)
                .createContent(
                        any(View.class),
                        anyFloat(),
                        anyFloat(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        any(Runnable.class),
                        any(),
                        any(Runnable.class));
    }

    private void recreateCoordinatorWithClientType(@TabBottomSheetClientType int clientType) {
        mCoBrowseViews =
                new CoBrowseViews(
                        mView,
                        clientType,
                        CoBrowseContainerType.BOTTOM_SHEET,
                        mMockWebUi,
                        mMockToolbarHost,
                        0,
                        /* placeholderElemColor= */ 0,
                        mMockContentProvider,
                        SupplierUtils.ofNull(),
                        CallbackUtils.emptyRunnable());
        mCoordinator =
                new TabBottomSheetCoordinator(
                        mContext,
                        mWindowAndroid,
                        mMockBottomSheetController,
                        () -> mCanCoverBottomControls,
                        mMockTouchEventProvider,
                        mCoBrowseViews,
                        mMockSheetEventsCallback,
                        CallbackUtils.emptyRunnable());
    }

    @Test
    public void testTryToShowBottomSheet_startsExpanded_ignoresTransientPeek() {
        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);

        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);

        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);

        verify(mMockBottomSheetController).addObserver(observerCaptor.capture());
        BottomSheetObserver observer = observerCaptor.getValue();
        assertNotNull(observer);

        verify(mMockSheetEventsCallback, times(1)).onBottomSheetOpened(true);

        // Simulate SheetState.PEEK callback (ignored during pending).
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        verify(mMockSheetEventsCallback, never()).onBottomSheetOpened(false);

        // Run the posted layout task.
        ShadowLooper.idleMainLooper();
        verify(mMockBottomSheetController).expandSheet(anyBoolean());

        // Simulate transition to SheetState.FULL.
        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        verify(mMockSheetEventsCallback, times(2)).onBottomSheetOpened(true);
        verify(mMockSheetEventsCallback, never()).onBottomSheetOpened(false);
    }

    @Test
    public void testTryToShowBottomSheet_startsExpanded_heightInsufficient_fallsBackToPeek() {
        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);

        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);
        mDecorView.layout(0, 0, CONTAINER_WIDTH, 0);

        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);

        verify(mMockBottomSheetController).addObserver(observerCaptor.capture());
        BottomSheetObserver observer = observerCaptor.getValue();

        verify(mMockSheetEventsCallback, times(1)).onBottomSheetOpened(true);

        // Simulate SheetState.PEEK callback (ignored during pending).
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        verify(mMockSheetEventsCallback, never()).onBottomSheetOpened(false);

        // Run the posted layout task.
        ShadowLooper.idleMainLooper();
        verify(mMockBottomSheetController, never()).expandSheet(anyBoolean());

        // Verify onBottomSheetOpened(false) was called because height was insufficient.
        verify(mMockSheetEventsCallback).onBottomSheetOpened(false);
    }

    @Test
    public void
            testTryToShowBottomSheet_startsExpanded_noAnimate_heightInsufficient_squaresOutline() {
        stubPeekViewManager();
        when(mMockBottomSheetController.isFullWidth()).thenReturn(true);
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(false)))
                .thenReturn(ShowContentResult.SHOWN);
        mDecorView.layout(0, 0, CONTAINER_WIDTH, 0);

        mCoordinator.tryToShowBottomSheet(/* animate= */ false, /* startsExpanded= */ true);
        RoundedCornerOutlineProvider outlineProvider = mCoordinator.getOutlineProviderForTesting();
        assertTrue(outlineProvider.isTopEdgeRounded());
        assertEquals(
                0.0f, mCoordinatorModel.get(TabBottomSheetProperties.PEEK_STATE_ALPHA), EPSILON);
        assertEquals(
                1.0f,
                mCoordinatorModel.get(TabBottomSheetProperties.EXPANDED_STATE_ALPHA),
                EPSILON);

        ShadowLooper.idleMainLooper();
        verify(mMockBottomSheetController, never()).expandSheet(anyBoolean());
        verify(mMockSheetEventsCallback).onBottomSheetOpened(false);
        assertFalse(outlineProvider.isTopEdgeRounded());
        assertEquals(
                1.0f, mCoordinatorModel.get(TabBottomSheetProperties.PEEK_STATE_ALPHA), EPSILON);
        assertEquals(
                0.0f,
                mCoordinatorModel.get(TabBottomSheetProperties.EXPANDED_STATE_ALPHA),
                EPSILON);
    }

    @Test
    public void testTryToShowBottomSheet_suppressedBeforePost_skipsFallback() {
        BottomSheetObserver observer =
                assertPostFallbackSkipped(obs -> obs.onSheetContentChanged(mMockOtherSheetContent));
        observer.onSheetContentChanged(mCoordinator.getSheetContentForTesting());
        observer.onSheetStateChanged(SheetState.PEEK, StateChangeReason.NONE);
        verify(mMockSheetEventsCallback).onBottomSheetOpened(false);
    }

    @Test
    public void testTryToShowBottomSheet_hidingBeforePost_skipsFallback() {
        assertPostFallbackSkipped(
                observer -> when(mMockBottomSheetController.isSheetHiding()).thenReturn(true));
    }

    @Test
    public void testTryToShowBottomSheet_reshownBeforePost_skipsStaleExpand() {
        stubPeekViewManager();
        when(mMockBottomSheetController.isFullWidth()).thenReturn(true);
        mDecorView.layout(0, 0, CONTAINER_WIDTH, MAX_OFFSET);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        observer.onSheetContentChanged(null);

        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(false)))
                .thenReturn(ShowContentResult.SHOWN);
        assertTrue(
                mCoordinator.tryToShowBottomSheet(
                        /* animate= */ false, /* startsExpanded= */ false));

        ShadowLooper.idleMainLooper();
        verify(mMockBottomSheetController, never()).expandSheet(anyBoolean());
    }

    private BottomSheetObserver assertPostFallbackSkipped(
            Callback<BottomSheetObserver> beforeIdle) {
        stubPeekViewManager();
        when(mMockBottomSheetController.isFullWidth()).thenReturn(true);
        mDecorView.layout(0, 0, CONTAINER_WIDTH, 0);

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        beforeIdle.onResult(observer);

        ShadowLooper.idleMainLooper();
        verify(mMockBottomSheetController, never()).expandSheet(anyBoolean());
        verify(mMockSheetEventsCallback, never()).onBottomSheetOpened(false);
        assertEquals(
                0.0f, mCoordinatorModel.get(TabBottomSheetProperties.PEEK_STATE_ALPHA), EPSILON);
        assertEquals(
                1.0f,
                mCoordinatorModel.get(TabBottomSheetProperties.EXPANDED_STATE_ALPHA),
                EPSILON);
        assertTrue(mCoordinator.getOutlineProviderForTesting().isTopEdgeRounded());
        return observer;
    }

    private void stubPeekViewManager() {
        when(mMockPeekViewManager.getModel())
                .thenReturn(
                        new PropertyModel.Builder(TabBottomSheetPeekProperties.ALL_KEYS).build());
        doReturn(mMockPeekViewManager).when(mCoBrowseViews).getOrCreatePeekViewManager();
    }

    @Test
    public void testSecondTryToShowBottomSheet_destroysPriorSheetContent() {
        TabBottomSheetContent content1 = mock(TabBottomSheetContent.class);
        TabBottomSheetContent content2 = mock(TabBottomSheetContent.class);
        doReturn(content1, content2)
                .when(mMockContentProvider)
                .createContent(
                        any(View.class),
                        anyFloat(),
                        anyFloat(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        any(Runnable.class),
                        any(),
                        any(Runnable.class));

        BottomSheetObserver observer = simulateShowSuccessAndGetObserver();
        verify(content1, never()).destroy();

        observer.onSheetContentChanged(null);

        // Showing a second time destroys the prior sheet content.
        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);
        verify(content1).destroy();
        verify(content2, never()).destroy();
    }

    @Test
    public void testOnContainerBottomMarginChanged_forwardsToSheetContent() {
        TabBottomSheetContent content = mock(TabBottomSheetContent.class);
        doReturn(content)
                .when(mMockContentProvider)
                .createContent(
                        any(View.class),
                        anyFloat(),
                        anyFloat(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        any(Runnable.class),
                        any(),
                        any(Runnable.class));
        when(mMockBottomSheetController.getContainerBottomMargin()).thenReturn(56);
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(true)))
                .thenAnswer(
                        invocation -> {
                            when(mMockBottomSheetController.getContainerBottomMargin())
                                    .thenReturn(0);
                            return ShowContentResult.SHOWN;
                        });

        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);
        verify(content).onBottomMarginChanged(0);
        verify(content, never()).onBottomMarginChanged(56);

        verify(mMockBottomSheetController)
                .addObserver(mBottomSheetObserverArgumentCaptor.capture());
        BottomSheetObserver observer = mBottomSheetObserverArgumentCaptor.getValue();
        observer.onContainerBottomMarginChanged(88);
        verify(content).onBottomMarginChanged(88);
    }

    @Test
    public void testBottomSafeAreaInsetObserverForwardsToContentAndClearsOnDestroy() {
        WebViewResizingHelper helper = mock(WebViewResizingHelper.class);
        when(mMockWebUi.getWebViewResizingHelper()).thenReturn(helper);
        TabBottomSheetContent content = mock(TabBottomSheetContent.class);
        doReturn(content)
                .when(mMockContentProvider)
                .createContent(
                        any(View.class),
                        anyFloat(),
                        anyFloat(),
                        anyInt(),
                        anyInt(),
                        anyInt(),
                        any(Runnable.class),
                        any(),
                        any(Runnable.class));
        when(mMockBottomSheetController.requestShowContentWithResult(
                        any(BottomSheetContent.class), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);

        mCoordinator.tryToShowBottomSheet(/* animate= */ true, /* startsExpanded= */ true);

        ArgumentCaptor<Callback<Integer>> captor = captor();
        verify(helper).setBottomSafeAreaInsetObserver(captor.capture());
        captor.getValue().onResult(48);
        verify(content).onBottomSafeAreaInsetChanged(48);

        mCoordinator.destroy();
        InOrder inOrder = inOrder(helper, content);
        inOrder.verify(helper).setBottomSafeAreaInsetObserver(null);
        inOrder.verify(content).destroy();
    }
}
