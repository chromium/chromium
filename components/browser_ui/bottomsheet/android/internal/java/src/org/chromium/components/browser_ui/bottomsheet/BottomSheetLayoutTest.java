// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Robolectric.buildActivity;

import static org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.MAX_HEIGHT_RATIO;

import android.app.Activity;
import android.graphics.Rect;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;
import android.widget.ImageView;

import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.MathUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.ContentPriority;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.SheetLayoutMode;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * End-to-end integration tests for {@link BottomSheetControllerImpl} and {@link
 * BottomSheetCoordinator} covering Z-axis and bottom-controls anchoring, large form factor layout
 * mode and caller margin transitions, {@link HeightMode#WRAP_CONTENT} reflow and invalidation,
 * animated {@link BottomSheetContent#coversBottomControls()} inset transitions, and dynamic {@link
 * HeightMode#RESIZE_CONTENT} split-screen transitions.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class BottomSheetLayoutTest {
    private static final int CONTAINER_WIDTH = 1080;
    private static final int CONTAINER_HEIGHT = 2000;

    public @Rule MockitoRule mMockitoRule = MockitoJUnit.rule();

    private @Mock ScrimManager mScrimManager;
    private @Mock KeyboardVisibilityDelegate mKeyboardDelegate;
    private @Mock InsetObserver mInsetObserver;

    private Activity mActivity;
    private FrameLayout mOuterRoot;
    private FrameLayout mSheetContainer;
    private BottomSheetControllerImpl mController;
    private SettableNonNullObservableSupplier<Integer> mKeyboardInsetSupplier;
    private int mE2eBottomInsetDp;
    private final List<BottomSheetCoordinator> mCoordinatorsToDestroy = new ArrayList<>();

    @Before
    public void setUp() {
        mActivity = buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        mOuterRoot = new FrameLayout(mActivity);
        mActivity.setContentView(mOuterRoot);
        mSheetContainer = new FrameLayout(mActivity);
        mOuterRoot.addView(
                mSheetContainer,
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        mKeyboardInsetSupplier = ObservableSuppliers.createNonNull(0);
        when(mInsetObserver.getSupplierForKeyboardInset()).thenReturn(mKeyboardInsetSupplier);

        lenient()
                .doAnswer(
                        inv -> {
                            PropertyModel params = inv.getArgument(0);
                            params.get(ScrimProperties.VISIBILITY_CALLBACK).onResult(true);
                            return null;
                        })
                .when(mScrimManager)
                .showScrim(any());

        lenient()
                .doAnswer(
                        inv -> {
                            PropertyModel params = inv.getArgument(0);
                            params.get(ScrimProperties.VISIBILITY_CALLBACK).onResult(false);
                            return null;
                        })
                .when(mScrimManager)
                .hideScrim(any(), anyBoolean());

        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        OneshotSupplierImpl<ScrimManager> scrimSupplier = new OneshotSupplierImpl<>();
        scrimSupplier.set(mScrimManager);
        OneshotSupplierImpl<ViewGroup> rootSupplier = new OneshotSupplierImpl<>();
        rootSupplier.set(mSheetContainer);
        mController =
                new BottomSheetControllerImpl(
                        scrimSupplier,
                        mActivity.getWindow(),
                        mKeyboardDelegate,
                        rootSupplier,
                        /* alwaysFullWidth= */ false,
                        () -> mE2eBottomInsetDp,
                        /* desktopWindowStateManager= */ null,
                        mInsetObserver,
                        /* enableLargeFormFactorUi= */ false);
    }

    @After
    public void tearDown() {
        LocalizationUtils.setRtlForTesting(false);
        for (BottomSheetCoordinator coordinator : mCoordinatorsToDestroy) {
            coordinator.destroy();
        }
        mCoordinatorsToDestroy.clear();
        mController.destroy();
        mActivity.finish();
    }

    @Test
    public void testControllerAndCoordinator_ModalSheetZAxisAndBottomMarginLifecycle() {
        mE2eBottomInsetDp = 24;
        mController.runSheetInitializerForTesting();
        mController.setBottomControlsOffset(56);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // 1. No content: anchored above bottom controls with Z=0 and bottomMargin=56.
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(56, mController.getContainerBottomMargin());
        assertEquals(56, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(CONTAINER_HEIGHT - 56, mController.getContainerHeight());
        assertEquals(CONTAINER_HEIGHT - 56, mController.getMaxSheetHeight());
        assertEquals(0, mController.getEdgeToEdgeBottomInset());

        // 2. Show modal content in PEEK: scrim is not yet visible, so sheet stays anchored at Z=0.
        TestSheetContent modalContent = new TestSheetContent(mActivity);
        modalContent.mPeekHeight = 120;
        modalContent.mHalfRatio = 0.5f;
        modalContent.mFullRatio = MAX_HEIGHT_RATIO;
        modalContent.mCoversBottomControls = false;
        modalContent.mHasCustomScrimLifecycle = false;

        assertTrue(mController.requestShowContent(modalContent, /* animate= */ false));
        assertEquals(SheetState.PEEK, mController.getSheetState());
        assertFalse(mController.isSheetOpen());
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(56, mController.getContainerBottomMargin());
        assertEquals(120, mController.getCurrentOffset());
        assertEquals(0, mController.getEdgeToEdgeBottomInset());
        assertEquals(
                (CONTAINER_HEIGHT - 56) - 120f,
                mController.getBottomSheetForTesting().getView().getTranslationY(),
                MathUtils.EPSILON);

        // 3. Expand modal sheet to HALF: scrim becomes visible, lifting sheet to Z=1 and margin=0.
        mController.expandSheet(/* animate= */ false);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertEquals(SheetState.HALF, mController.getSheetState());
        assertTrue(mController.isSheetOpen());
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());
        assertEquals(0, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(CONTAINER_HEIGHT, mController.getContainerHeight());
        assertEquals(CONTAINER_HEIGHT, mController.getMaxSheetHeight());
        assertEquals(24, mController.getEdgeToEdgeBottomInset());
        assertEquals(1000, mController.getCurrentOffset());

        // 4. Updating bottomControlsOffset while modal sheet is open keeps Z=1 and margin=0.
        mController.setBottomControlsOffset(80);
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());

        // 5. Collapse modal sheet back to PEEK: scrim hides, restoring Z=0 and margin=80.
        assertTrue(mController.collapseSheet(/* animate= */ false));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertEquals(SheetState.PEEK, mController.getSheetState());
        assertFalse(mController.isSheetOpen());
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(80, mController.getContainerBottomMargin());
        assertEquals(80, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(CONTAINER_HEIGHT - 80, mController.getContainerHeight());
        assertEquals(0, mController.getEdgeToEdgeBottomInset());

        // 6. Updating bottomControlsOffset while in PEEK immediately updates container margin.
        mController.setBottomControlsOffset(40);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(40, mController.getContainerBottomMargin());
        assertEquals(CONTAINER_HEIGHT - 40, mController.getContainerHeight());

        // 7. Expand to FULL then hide: restores anchored state with latest bottomControlsOffset.
        mController.getBottomSheetForTesting().setSheetState(SheetState.FULL, /* animate= */ false);
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());

        mController.hideContent(modalContent, /* animate= */ false);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertNull(mController.getCurrentSheetContent());
        assertEquals(SheetState.HIDDEN, mController.getSheetState());
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(40, mController.getContainerBottomMargin());
        assertEquals(View.GONE, mSheetContainer.getVisibility());
    }

    @Test
    public void testControllerAndCoordinator_CoversBottomControlsAndNonModalAnchoring() {
        mE2eBottomInsetDp = 24;
        mController.runSheetInitializerForTesting();
        mController.setBottomControlsOffset(56);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // 1. Unscrimmed sheet with coversBottomControls() == true covers immediately in PEEK.
        TestSheetContent coversSheet = new TestSheetContent(mActivity);
        coversSheet.mPeekHeight = 100;
        coversSheet.mCoversBottomControls = true;
        coversSheet.mHasCustomScrimLifecycle = true;

        assertTrue(mController.requestShowContent(coversSheet, /* animate= */ false));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        BottomSheetCoordinator coordinator = mController.getBottomSheetForTesting();
        assertEquals(SheetState.PEEK, mController.getSheetState());
        assertFalse(mController.isSheetOpen());
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());
        assertEquals(CONTAINER_HEIGHT, mController.getContainerHeight());
        assertEquals(24, mController.getEdgeToEdgeBottomInset());
        assertEquals(24, coordinator.getContentBottomPadding());
        assertEquals(
                CONTAINER_HEIGHT - 100f - 24f,
                coordinator.getView().getTranslationY(),
                MathUtils.EPSILON);

        // Expanding coversSheet to FULL keeps Z=1 and margin=0, and drops E2E bottom padding to 0.
        coordinator.setSheetState(SheetState.FULL, /* animate= */ false);
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());
        assertEquals(0, coordinator.getContentBottomPadding());
        assertEquals(0f, coordinator.getView().getTranslationY(), MathUtils.EPSILON);

        mController.setBottomControlsOffset(72);
        assertEquals(0, mController.getContainerBottomMargin());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);

        // Hiding coversSheet restores anchored state and applies the updated offset (72).
        mController.hideContent(coversSheet, /* animate= */ false);
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(72, mController.getContainerBottomMargin());
        assertEquals(72, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);

        // 2. Non-modal sheet with coversBottomControls() == false stays anchored even in HALF/FULL.
        TestSheetContent nonModalSheet = new TestSheetContent(mActivity);
        nonModalSheet.mPeekHeight = 100;
        nonModalSheet.mCoversBottomControls = false;
        nonModalSheet.mHasCustomScrimLifecycle = true;

        assertTrue(mController.requestShowContent(nonModalSheet, /* animate= */ false));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(72, mController.getContainerBottomMargin());
        assertEquals(CONTAINER_HEIGHT - 72, mController.getContainerHeight());

        mController.expandSheet(/* animate= */ false);
        assertEquals(SheetState.HALF, mController.getSheetState());
        assertTrue(mController.isSheetOpen());
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(72, mController.getContainerBottomMargin());
        assertEquals(0, mController.getEdgeToEdgeBottomInset());

        coordinator.setSheetState(SheetState.FULL, /* animate= */ false);
        assertEquals(SheetState.FULL, mController.getSheetState());
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(72, mController.getContainerBottomMargin());
    }

    @Test
    public void testControllerAndCoordinator_QueuedSwapAndSuppressionLifecycle() {
        mController.runSheetInitializerForTesting();
        mController.setBottomControlsOffset(56);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        TestSheetContent lowPriorityCoversSheet = new TestSheetContent(mActivity);
        lowPriorityCoversSheet.mPriority = ContentPriority.LOW;
        lowPriorityCoversSheet.mPeekHeight = 100;
        lowPriorityCoversSheet.mCoversBottomControls = true;
        lowPriorityCoversSheet.mHasCustomScrimLifecycle = true;

        TestSheetContent highPriorityNonModalSheet = new TestSheetContent(mActivity);
        highPriorityNonModalSheet.mPriority = ContentPriority.HIGH;
        highPriorityNonModalSheet.mPeekHeight = 100;
        highPriorityNonModalSheet.mCoversBottomControls = false;
        highPriorityNonModalSheet.mHasCustomScrimLifecycle = true;

        // 1. Show low-priority coversBottomControls sheet in PEEK -> Z=1, margin=0.
        assertTrue(mController.requestShowContent(lowPriorityCoversSheet, /* animate= */ false));
        assertEquals(lowPriorityCoversSheet, mController.getCurrentSheetContent());
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());

        // 2. Preempt with high-priority non-modal sheet -> re-queues first sheet and anchors Z=0.
        assertTrue(mController.requestShowContent(highPriorityNonModalSheet, /* animate= */ false));
        mController.endAnimationsForTesting();
        assertEquals(highPriorityNonModalSheet, mController.getCurrentSheetContent());
        assertEquals(0, lowPriorityCoversSheet.mDestroyCount);
        assertTrue(mController.isAnchoredToBottomControls());
        assertEquals(0.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(56, mController.getContainerBottomMargin());

        // 3. Suppress and unsuppress the active sheet -> restores state without losing queue.
        mController.expandSheet(/* animate= */ false);
        assertEquals(SheetState.HALF, mController.getSheetState());
        int token = mController.suppressSheet(StateChangeReason.NONE);
        assertEquals(SheetState.HIDDEN, mController.getSheetState());

        mController.unsuppressSheet(token);
        mController.endAnimationsForTesting();
        assertEquals(highPriorityNonModalSheet, mController.getCurrentSheetContent());
        assertEquals(SheetState.HALF, mController.getSheetState());

        // 4. Hide high-priority sheet -> automatically pops and shows low-priority coversSheet.
        mController.hideContent(highPriorityNonModalSheet, /* animate= */ false);
        mController.endAnimationsForTesting();
        assertEquals(1, highPriorityNonModalSheet.mDestroyCount);
        assertEquals(lowPriorityCoversSheet, mController.getCurrentSheetContent());
        assertEquals(SheetState.PEEK, mController.getSheetState());
        assertFalse(mController.isAnchoredToBottomControls());
        assertEquals(1.0f, mSheetContainer.getZ(), MathUtils.EPSILON);
        assertEquals(0, mController.getContainerBottomMargin());
    }

    @Test
    public void testLargeFormFactor_MultiHopLayoutModeAndMarginTransitions() {
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ true,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        CONTAINER_HEIGHT);

        int desktopMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        int lffWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width);
        int lffEdgeGap =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_edge_gap);
        int narrowThreshold =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width_threshold);
        int narrowWidth =
                mActivity.getResources().getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width);

        List<Integer> marginNotifications = new ArrayList<>();
        sheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onContainerBottomMarginChanged(int bottomMargin) {
                        marginNotifications.add(bottomMargin);
                    }
                });

        sheet.setBottomMargin(40);
        assertEquals(40, sheet.getContainerBottomMargin());
        assertEquals(List.of(40), marginNotifications);

        TestSheetContent popupContent = new TestSheetContent(mActivity);
        popupContent.mSupportsLargeFormFactor = true;
        popupContent.mHasCustomScrimLifecycle = true;

        TestSheetContent fallbackContent = new TestSheetContent(mActivity);
        fallbackContent.mSupportsLargeFormFactor = false;
        fallbackContent.mHasCustomScrimLifecycle = true;

        // Hop 1: null -> DESKTOP_POPUP.
        sheet.showContent(popupContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(SheetLayoutMode.DESKTOP_POPUP, sheet.getView().getSheetLayoutMode());
        assertTrue(sheet.isLargeFormFactorUiEnabled());
        assertEquals(40 + desktopMargin, sheet.getContainerBottomMargin());
        assertEquals(
                40 + desktopMargin,
                ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(List.of(40, 40 + desktopMargin), marginNotifications);
        assertEquals(
                View.VISIBLE,
                sheet.getView().findViewById(R.id.bottom_sheet_close_button).getVisibility());
        assertFalse(mSheetContainer.getClipChildren());
        assertFalse(mSheetContainer.getClipToPadding());
        assertFalse(mOuterRoot.getClipChildren());
        assertFalse(mOuterRoot.getClipToPadding());
        assertEquals(CONTAINER_HEIGHT - desktopMargin, sheet.getMaxSheetHeight());
        assertEquals(lffWidth, sheet.getMaxSheetWidth());
        assertFalse(sheet.isFullWidth());
        assertEquals(
                (CONTAINER_WIDTH - lffWidth) / 2f,
                sheet.getView().getTranslationX(),
                MathUtils.EPSILON);

        // Verify RTL horizontal centering and narrow-window 2 * edgeGap width clamping in POPUP.
        LocalizationUtils.setRtlForTesting(true);
        layoutOuterRoot(1200, CONTAINER_HEIGHT);
        assertEquals(-(1200 - lffWidth) / 2f, sheet.getView().getTranslationX(), MathUtils.EPSILON);

        LocalizationUtils.setRtlForTesting(false);
        layoutOuterRoot(400, CONTAINER_HEIGHT);
        assertEquals(400 - 2 * lffEdgeGap, sheet.getMaxSheetWidth());
        assertEquals(lffEdgeGap, sheet.getView().getTranslationX(), MathUtils.EPSILON);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // Hop 2: DESKTOP_POPUP -> DESKTOP_FALLBACK (preserves caller margin 40, removes 24dp).
        sheet.showContent(fallbackContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        assertEquals(SheetLayoutMode.DESKTOP_FALLBACK, sheet.getView().getSheetLayoutMode());
        assertFalse(sheet.isLargeFormFactorUiEnabled());
        assertEquals(40, sheet.getContainerBottomMargin());
        assertEquals(40, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(List.of(40, 40 + desktopMargin, 40), marginNotifications);
        assertEquals(
                View.GONE,
                sheet.getView().findViewById(R.id.bottom_sheet_close_button).getVisibility());
        assertFalse(mSheetContainer.getClipChildren());
        assertTrue(mSheetContainer.getClipToPadding());
        assertTrue(mOuterRoot.getClipChildren());
        assertTrue(mOuterRoot.getClipToPadding());
        assertEquals(CONTAINER_HEIGHT - 40, sheet.getMaxSheetHeight());
        assertTrue(CONTAINER_WIDTH > narrowThreshold);
        assertEquals(narrowWidth, sheet.getMaxSheetWidth());

        // Hop 3: Update caller margin in DESKTOP_FALLBACK (64), then switch back to DESKTOP_POPUP.
        sheet.setBottomMargin(64);
        assertEquals(64, sheet.getContainerBottomMargin());
        assertEquals(List.of(40, 40 + desktopMargin, 40, 64), marginNotifications);

        sheet.showContent(popupContent);
        assertEquals(SheetLayoutMode.DESKTOP_POPUP, sheet.getView().getSheetLayoutMode());
        assertEquals(64 + desktopMargin, sheet.getContainerBottomMargin());
        assertEquals(
                List.of(40, 40 + desktopMargin, 40, 64, 64 + desktopMargin), marginNotifications);

        // Re-setting identical caller margin (64) does not fire a duplicate observer notification.
        sheet.setBottomMargin(64);
        assertEquals(5, marginNotifications.size());

        // Hop 4: DESKTOP_POPUP -> STANDARD via showContent(null).
        sheet.showContent(null);
        assertEquals(SheetLayoutMode.STANDARD, sheet.getView().getSheetLayoutMode());
        assertFalse(sheet.isLargeFormFactorUiEnabled());
        assertEquals(64, sheet.getContainerBottomMargin());
        assertEquals(
                List.of(40, 40 + desktopMargin, 40, 64, 64 + desktopMargin, 64),
                marginNotifications);
        assertEquals(
                View.GONE,
                sheet.getView().findViewById(R.id.bottom_sheet_close_button).getVisibility());
        assertTrue(mSheetContainer.getClipToPadding());
        assertTrue(mOuterRoot.getClipChildren());
    }

    @Test
    public void testWrapContent_WidthReflowMidAnimationAndE2eClamping() {
        mE2eBottomInsetDp = 24;
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        /* width= */ 500,
                        /* height= */ 1000);

        int narrowWidth =
                mActivity.getResources().getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width);
        ReflowContentView reflowView =
                new ReflowContentView(mActivity, /* narrowWidthCutoff= */ 500);
        TestSheetContent wrapContent = new TestSheetContent(mActivity);
        wrapContent.setContentView(reflowView);
        wrapContent.mFullRatio = HeightMode.WRAP_CONTENT;
        wrapContent.mHalfRatio = HeightMode.DISABLED;
        wrapContent.mPeekHeight = 80;
        wrapContent.mShowHandlebar = true;

        // 1. Open in PEEK at width=500, mutate content height while in PEEK, then expand to FULL.
        sheet.showContent(wrapContent);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        assertEquals(SheetState.PEEK, sheet.getSheetState());

        reflowView.updateExtraHeightAndRelayout(
                40, /* layoutWidth= */ 500, /* layoutHeight= */ 360);
        // Layout change in PEEK invalidates cached desired height without leaving PEEK.
        assertEquals(SheetState.PEEK, sheet.getSheetState());

        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        int handlebarHeight = sheet.getView().getHandlebarForTesting().getMeasuredHeight();
        assertEquals(500, reflowView.mLastMeasuredWidth);
        assertEquals(1000 - handlebarHeight - 24, reflowView.mLastMaxHeightSpec);
        assertEquals(
                360f + handlebarHeight,
                sheet.getSheetHeightForState(SheetState.FULL),
                MathUtils.EPSILON);
        assertEquals(360f + handlebarHeight, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(
                1000f - (360f + handlebarHeight) - 24f,
                sheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // 2. Widen container from 500 to 1080 at constant height 1000 -> reflows to narrowWidth.
        layoutOuterRoot(CONTAINER_WIDTH, 1000);
        assertEquals(narrowWidth, sheet.getMaxSheetWidth());
        assertEquals(narrowWidth, reflowView.mLastMeasuredWidth);
        // At narrowWidth (> 500), baseHeight is 200 + extraHeight 40 = 240.
        assertEquals(
                240f + handlebarHeight,
                sheet.getSheetHeightForState(SheetState.FULL),
                MathUtils.EPSILON);

        // 3. Mid-animation content layout change restarts settle animation to updated height.
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        assertEquals(80f + handlebarHeight, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);

        sheet.setSheetState(SheetState.FULL, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(SheetState.FULL, sheet.getTargetSheetState());

        reflowView.updateExtraHeightAndRelayout(
                110, /* layoutWidth= */ narrowWidth, /* layoutHeight= */ 310);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(SheetState.FULL, sheet.getTargetSheetState());

        sheet.endAnimationsForTesting();
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(310f + handlebarHeight, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);

        // 4. Content exceeding viewport height is clamped to maxSheetHeight - bottomPadding.
        reflowView.updateExtraHeightAndRelayout(
                2000, /* layoutWidth= */ narrowWidth, /* layoutHeight= */ 2200);
        sheet.endAnimationsForTesting();
        assertEquals(1000f - 24f, sheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        assertEquals(1000f - 24f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testWrapContent_DetachedContentViewLayoutDoesNotInvalidateCurrentSheet() {
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        /* width= */ 500,
                        /* height= */ 1000);

        ReflowContentView viewA = new ReflowContentView(mActivity, /* narrowWidthCutoff= */ 500);
        viewA.setNarrowBaseHeight(220);
        TestSheetContent contentA = new TestSheetContent(mActivity);
        contentA.setContentView(viewA);
        contentA.mFullRatio = HeightMode.WRAP_CONTENT;
        contentA.mHalfRatio = HeightMode.DISABLED;

        ReflowContentView viewB = new ReflowContentView(mActivity, /* narrowWidthCutoff= */ 500);
        viewB.setNarrowBaseHeight(340);
        TestSheetContent contentB = new TestSheetContent(mActivity);
        contentB.setContentView(viewB);
        contentB.mFullRatio = HeightMode.WRAP_CONTENT;
        contentB.mHalfRatio = HeightMode.DISABLED;

        sheet.showContent(contentA);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        assertEquals(220f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);

        sheet.showContent(contentB);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        assertEquals(340f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        int measuresBeforeDetachedLayout = viewB.mMeasureCount;

        // Laying out detached viewA must not trigger onLayoutChange or re-measure viewB.
        viewA.setNarrowBaseHeight(600);
        viewA.layout(0, 0, 500, 600);
        assertEquals(340f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(measuresBeforeDetachedLayout, viewB.mMeasureCount);
    }

    /**
     * Opening a modal WRAP_CONTENT sheet while it is anchored above bottom controls shows the scrim
     * partway through the settle animation, which lifts the sheet over the controls and removes the
     * container's bottom margin. The edge-to-edge inset then applies, and the content must be laid
     * out above it rather than keep the height it had before the inset was padded.
     */
    @Test
    public void testWrapContent_ModalOpenOverBottomControls_LaysOutContentAboveInset() {
        mE2eBottomInsetDp = 24;
        int e2eBottomInsetPx = ViewUtils.dpToPx(mActivity, mE2eBottomInsetDp);
        mController.runSheetInitializerForTesting();
        // Bottom controls as tall as the inset, like the edge-to-edge bottom chin.
        mController.setBottomControlsOffset(e2eBottomInsetPx);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        ReflowContentView contentView =
                new ReflowContentView(mActivity, /* narrowWidthCutoff= */ Integer.MAX_VALUE);
        contentView.setNarrowBaseHeight(CONTAINER_HEIGHT * 2);
        TestSheetContent content = new TestSheetContent(mActivity);
        content.setContentView(contentView);
        content.mFullRatio = HeightMode.WRAP_CONTENT;
        content.mHalfRatio = HeightMode.DISABLED;
        content.mShowHandlebar = true;

        assertTrue(mController.requestShowContent(content, /* animate= */ true));
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(e2eBottomInsetPx, mController.getContainerBottomMargin());

        BottomSheetCoordinator sheet = mController.getBottomSheetForTesting();
        sheet.setSettleAnimationFractionForTesting(0.2f);
        assertEquals(SheetState.SCROLLING, mController.getSheetState());
        assertTrue(mController.isSheetOpen());
        assertEquals(0, mController.getContainerBottomMargin());
        assertEquals(e2eBottomInsetPx, mController.getEdgeToEdgeBottomInset());

        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertContentLaidOutAboveBottomPadding(sheet, contentView, e2eBottomInsetPx);

        sheet.endAnimationsForTesting();
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(SheetState.FULL, mController.getSheetState());
        assertContentLaidOutAboveBottomPadding(sheet, contentView, e2eBottomInsetPx);
    }

    private static void assertContentLaidOutAboveBottomPadding(
            BottomSheetCoordinator sheet, View contentView, int expectedBottomPadding) {
        View contentContainer = sheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(expectedBottomPadding, contentContainer.getPaddingBottom());
        assertEquals(
                "The content must be laid out within the content container's bottom padding.",
                contentContainer.getHeight() - expectedBottomPadding,
                contentView.getBottom());
    }

    @Test
    public void testBottomControlsScroll_UpdatesContentPaddingOnlyWhenMarginReachesOrLeavesZero() {
        mE2eBottomInsetDp = 24;
        int e2eBottomInsetPx = ViewUtils.dpToPx(mActivity, mE2eBottomInsetDp);
        mController.runSheetInitializerForTesting();
        mController.setBottomControlsOffset(80);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        TestSheetContent content = new TestSheetContent(mActivity);
        content.mPeekHeight = 100;
        content.mHasCustomScrimLifecycle = true;
        assertTrue(mController.requestShowContent(content, /* animate= */ false));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        View contentContainer =
                mController
                        .getBottomSheetForTesting()
                        .getView()
                        .findViewById(R.id.bottom_sheet_content);
        assertEquals(80, mController.getContainerBottomMargin());
        assertEquals(0, contentContainer.getPaddingBottom());

        mController.setBottomControlsOffset(40);
        assertEquals(40, mController.getContainerBottomMargin());
        assertTrue(mSheetContainer.isLayoutRequested());
        assertFalse(
                "Nothing should ask the content to lay out again while the margin stays non-zero.",
                contentContainer.isLayoutRequested());
        assertEquals(0, contentContainer.getPaddingBottom());
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        mController.setBottomControlsOffset(0);
        assertEquals(e2eBottomInsetPx, contentContainer.getPaddingBottom());
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(e2eBottomInsetPx, contentContainer.getPaddingBottom());
        assertFalse(mSheetContainer.isLayoutRequested());
        assertFalse(contentContainer.isLayoutRequested());

        mController.setBottomControlsOffset(40);
        assertEquals(0, contentContainer.getPaddingBottom());
    }

    @Test
    public void testCoversBottomControls_AnimatedCollapseAndHideE2eInsetTransitions() {
        mE2eBottomInsetDp = 24;
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        /* height= */ 1000);

        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 30, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 48))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        TestSheetContent coversContent = new TestSheetContent(mActivity);
        coversContent.mCoversBottomControls = true;
        coversContent.mPeekHeight = 90;
        coversContent.mHalfRatio = 0.5f;
        coversContent.mFullRatio = MAX_HEIGHT_RATIO;

        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);

        // 1. Settled in FULL: effective E2E bottom inset is 0; status bar (30) is preserved while
        // navigation bar (48) is excluded from visible viewport bottom.
        sheet.showContent(coversContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(SheetState.NONE, sheet.getTargetSheetState());
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());
        assertEquals(1000f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(30, sheet.getVisibleViewportRectForTesting().top);
        int expectedViewportBottom =
                1000
                        - insets.getInsets(
                                        WindowInsetsCompat.Type.ime()
                                                | WindowInsetsCompat.Type.statusBars())
                                .bottom;
        assertEquals(expectedViewportBottom, sheet.getVisibleViewportRectForTesting().bottom);

        // 2. Start animated collapse FULL -> PEEK (state=SCROLLING, target=PEEK): effective E2E
        // bottom inset (24) activates immediately during the collapse animation.
        sheet.setSheetState(SheetState.PEEK, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(SheetState.PEEK, sheet.getTargetSheetState());

        sheet.setSheetOffsetFromBottom(500f, StateChangeReason.NONE);
        assertEquals(24, sheet.getContentBottomPadding());
        assertEquals(24, contentContainer.getPaddingBottom());
        assertEquals(1000f - 500f - 24f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // 3. Settle in PEEK (state=PEEK, target=NONE): effective E2E bottom inset remains 24.
        sheet.endAnimationsForTesting();
        assertEquals(SheetState.PEEK, sheet.getSheetState());
        assertEquals(SheetState.NONE, sheet.getTargetSheetState());
        assertEquals(24, sheet.getContentBottomPadding());
        assertEquals(24, contentContainer.getPaddingBottom());
        assertEquals(90f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(1000f - 90f - 24f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // 4. Start animated hide PEEK -> HIDDEN (state=SCROLLING, target=HIDDEN): effective E2E
        // bottom inset drops back to 0 during the hide animation.
        sheet.setSheetState(SheetState.HIDDEN, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(SheetState.HIDDEN, sheet.getTargetSheetState());

        sheet.setSheetOffsetFromBottom(45f, StateChangeReason.NONE);
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());
        assertEquals(1000f - 45f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        sheet.endAnimationsForTesting();
        assertEquals(SheetState.HIDDEN, sheet.getSheetState());
        assertEquals(SheetState.NONE, sheet.getTargetSheetState());
        assertEquals(0f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(1000f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // 5. Non-covering content includes navigationBars (48) in visibleViewportRect.bottom.
        TestSheetContent nonCoveringContent = new TestSheetContent(mActivity);
        nonCoveringContent.mCoversBottomControls = false;
        sheet.showContent(nonCoveringContent);
        assertEquals(30, sheet.getVisibleViewportRectForTesting().top);
        assertEquals(1000 - 48, sheet.getVisibleViewportRectForTesting().bottom);
    }

    @Test
    public void testAlwaysFullWidth_AndBrowserControlsHiddenRatio() {
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ true,
                        CONTAINER_WIDTH,
                        CONTAINER_HEIGHT);

        TestSheetContent hideOnScrollContent = new TestSheetContent(mActivity);
        hideOnScrollContent.mHideOnScroll = true;
        hideOnScrollContent.mPeekHeight = 100;
        hideOnScrollContent.mHalfRatio = 0.5f;
        hideOnScrollContent.mFullRatio = MAX_HEIGHT_RATIO;

        sheet.showContent(hideOnScrollContent);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);

        // 1. alwaysFullWidth forces full container width even when width > narrowWidthThreshold.
        assertEquals(CONTAINER_WIDTH, sheet.getMaxSheetWidth());
        assertTrue(sheet.isFullWidth());
        assertEquals(0f, sheet.getView().getTranslationX(), MathUtils.EPSILON);

        // 2. Hiding browser controls by 50% in PEEK pushes the sheet down by 50% of peek height.
        sheet.setBrowserControlsHiddenRatio(0.5f);
        assertEquals(
                CONTAINER_HEIGHT - (100f - 50f),
                sheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // 3. During opening animation (SCROLLING -> PEEK) with alwaysFullWidth and hiddenRatio=1.0,
        // getOffsetFromBrowserControls() uses targetState (PEEK) so sheet stays offscreen.
        sheet.setSheetState(SheetState.HIDDEN, /* animate= */ false);
        sheet.setBrowserControlsHiddenRatio(1.0f);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(SheetState.PEEK, sheet.getTargetSheetState());

        sheet.setSheetOffsetFromBottom(60f, StateChangeReason.NONE);
        assertEquals(
                CONTAINER_HEIGHT - (60f - 100f),
                sheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        sheet.endAnimationsForTesting();
        sheet.setBrowserControlsHiddenRatio(0f);
        assertEquals(SheetState.PEEK, sheet.getSheetState());
        assertEquals(CONTAINER_HEIGHT - 100f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testResizeContent_DynamicSplitScreenTransitionAndSwipeTargetState() {
        int minHalfFullDistance =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_min_full_half_distance);
        int tallHeight = minHalfFullDistance * 4;
        int shortHeight = minHalfFullDistance;

        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        tallHeight);

        TestSheetContent resizeContent = new TestSheetContent(mActivity);
        resizeContent.mFullRatio = HeightMode.RESIZE_CONTENT;
        resizeContent.mMaxResizeContentHeightRatio = 0.8f;
        resizeContent.mHalfRatio = 0.5f;
        resizeContent.mPeekHeight = 60;
        resizeContent.mSwipeToDismissEnabled = false;

        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);

        // 1. Tall container: isSmallScreen() is false, HALF is enabled, RESIZE_CONTENT is active.
        sheet.showContent(resizeContent);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);

        assertFalse(sheet.isSmallScreen());
        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertEquals(0.5f, sheet.getHalfRatio(), MathUtils.EPSILON);
        assertEquals(0.8f, sheet.getFullRatio(), MathUtils.EPSILON);
        assertEquals((int) (0.5f * tallHeight), contentContainer.getLayoutParams().height);

        // Dragging between HALF (0.5) and FULL (0.8) dynamically resizes the content container.
        float midOffset = 0.65f * tallHeight;
        sheet.setSheetOffset(midOffset, /* shouldAnimate= */ false);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals((int) midOffset, contentContainer.getLayoutParams().height);

        // Releasing near HALF (0.55 * tallHeight) with zero velocity settles back to HALF.
        float nearHalfOffset = 0.55f * tallHeight;
        sheet.setSheetOffset(nearHalfOffset, /* shouldAnimate= */ false);
        sheet.setSheetOffset(nearHalfOffset, /* shouldAnimate= */ true);
        assertEquals(SheetState.HALF, sheet.getTargetSheetState());
        sheet.endAnimationsForTesting();
        assertEquals(SheetState.HALF, sheet.getSheetState());

        // 2. Shrink container to short split-screen height: isSmallScreen() becomes true, HALF
        // promotes to FULL, RESIZE_CONTENT deactivates (fullRatio=1.0, height=MATCH_PARENT), and
        // swipe release at 0.55 * shortHeight targets FULL instead of HALF.
        layoutOuterRoot(CONTAINER_WIDTH, shortHeight);

        assertTrue(sheet.isSmallScreen());
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(0f, sheet.getHalfRatio(), MathUtils.EPSILON);
        assertEquals(MAX_HEIGHT_RATIO, sheet.getFullRatio(), MathUtils.EPSILON);
        assertEquals(
                ViewGroup.LayoutParams.MATCH_PARENT, contentContainer.getLayoutParams().height);

        float shortMidOffset = 0.55f * shortHeight;
        sheet.setSheetOffset(shortMidOffset, /* shouldAnimate= */ false);
        sheet.setSheetOffset(shortMidOffset, /* shouldAnimate= */ true);
        assertEquals(SheetState.FULL, sheet.getTargetSheetState());
        sheet.endAnimationsForTesting();
        assertEquals(SheetState.FULL, sheet.getSheetState());
    }

    /**
     * Tests rapid collapse with an interleaved container layout pass and immediate content reopen
     * (simulating ReadAloud player dismissal and immediate re-activation).
     */
    @Test
    public void testRapidCollapseLayoutPassAndReopen() {
        mController.runSheetInitializerForTesting();
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        TestSheetContent content1 = new TestSheetContent(mActivity);
        content1.mPeekHeight = 200;
        content1.mHalfRatio = 0.5f;
        content1.mFullRatio = MAX_HEIGHT_RATIO;

        assertTrue(mController.requestShowContent(content1, /* animate= */ false));
        mController.expandSheet(/* animate= */ false);
        assertEquals(SheetState.HALF, mController.getSheetState());
        assertEquals(content1, mController.getCurrentSheetContent());

        // Start animated hide so state enters SCROLLING and starts settle animator.
        mController.hideContent(content1, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, mController.getSheetState());
        assertEquals(
                SheetState.HIDDEN, mController.getBottomSheetForTesting().getTargetSheetState());

        // Interleaved container layout pass mid-collapse (e.g. browser UI bar collapse).
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT - 100);

        // Immediately request to show content2 before animation completes.
        TestSheetContent content2 = new TestSheetContent(mActivity);
        content2.mPeekHeight = 200;
        content2.mHalfRatio = 0.5f;
        content2.mFullRatio = MAX_HEIGHT_RATIO;
        View childButton = new View(mActivity);
        boolean[] clicked = new boolean[1];
        childButton.setOnClickListener(v -> clicked[0] = true);
        content2.setContentView(childButton);

        // Requesting show while sheet is collapsing queues the content to be shown after collapse.
        assertFalse(mController.requestShowContent(content2, /* animate= */ false));

        // Complete the settle animation to let deferred content transitions resolve.
        mController.getBottomSheetForTesting().endAnimationsForTesting();
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT - 100);

        // Verify baseline state: content2 is shown, state is PEEK, and child view is responsive.
        assertEquals(SheetState.PEEK, mController.getSheetState());
        assertEquals(content2, mController.getCurrentSheetContent());
        assertEquals(
                200f,
                mController.getBottomSheetForTesting().getCurrentOffsetPx(),
                MathUtils.EPSILON);
        assertEquals(1, content1.mDestroyCount);

        TouchRestrictingFrameLayout contentContainer =
                mController
                        .getBottomSheetForTesting()
                        .getView()
                        .findViewById(R.id.bottom_sheet_content);
        MotionEvent downEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, CONTAINER_WIDTH / 2f, 50f, 0);
        assertFalse(contentContainer.onInterceptTouchEvent(downEvent));
        downEvent.recycle();

        assertTrue(childButton.performClick());
        assertTrue(clicked[0]);
    }

    /**
     * Tests landscape WRAP_CONTENT sheet behavior with gesture navigation bottom inset for moderate
     * (300px) and tall (740px near landscape 800px ceiling) content views.
     */
    @Test
    public void testLandscapeWrapContentWithGestureNavBottomInset() {
        mE2eBottomInsetDp = 48;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 48))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        int landscapeWidth = 2000;
        int landscapeHeight = 800;

        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        landscapeWidth,
                        landscapeHeight);

        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);

        // 1. Moderate WRAP_CONTENT view (300px desired height).
        TestSheetContent moderateContent = new TestSheetContent(mActivity);
        moderateContent.mPeekHeight = HeightMode.DISABLED;
        moderateContent.mHalfRatio = HeightMode.DISABLED;
        moderateContent.mFullRatio = HeightMode.WRAP_CONTENT;
        moderateContent.mCoversBottomControls = false;

        View moderateView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), 300);
                    }
                };
        moderateContent.setContentView(moderateView);

        sheet.showContent(moderateContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(48, sheet.getContentBottomPadding());
        assertEquals(48, contentContainer.getPaddingBottom());
        assertEquals(300, moderateView.getMeasuredHeight());
        assertEquals(300f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(300f, sheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        // translationY = (800 - 300) - 48 = 452.
        assertEquals(452f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // 2. Tall WRAP_CONTENT view (740px near the 800px landscape ceiling).
        // Max content height spec is 800 - 48 (bottom padding) = 752px.
        TestSheetContent tallContent = new TestSheetContent(mActivity);
        tallContent.mPeekHeight = HeightMode.DISABLED;
        tallContent.mHalfRatio = HeightMode.DISABLED;
        tallContent.mFullRatio = HeightMode.WRAP_CONTENT;
        tallContent.mCoversBottomControls = false;

        View tallView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), 740);
                    }
                };
        tallContent.setContentView(tallView);

        sheet.showContent(tallContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(48, sheet.getContentBottomPadding());
        assertEquals(48, contentContainer.getPaddingBottom());
        assertEquals(740, tallView.getMeasuredHeight());
        assertEquals(740f, sheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(740f, sheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        // translationY = (800 - 740) - 48 = 12.
        assertEquals(12f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    /**
     * Tests foldable wide-screen (1600x1200) back-to-back hide/suppress, interleaved layout passes,
     * state recovery, centered horizontal translation, and gesture x-bounds.
     */
    @Test
    public void testFoldableBackToBackHideAndTouchDispatchBounds() {
        int foldableWidth = 1600;
        int foldableHeight = 1200;

        mController.runSheetInitializerForTesting();
        layoutOuterRoot(foldableWidth, foldableHeight);

        TestSheetContent content = new TestSheetContent(mActivity);
        content.mPeekHeight = 150;
        content.mHalfRatio = 0.5f;
        content.mFullRatio = MAX_HEIGHT_RATIO;
        View button = new View(mActivity);
        boolean[] clicked = new boolean[1];
        button.setOnClickListener(v -> clicked[0] = true);
        content.setContentView(button);

        assertTrue(mController.requestShowContent(content, /* animate= */ false));
        mController.expandSheet(/* animate= */ false);
        assertEquals(SheetState.HALF, mController.getSheetState());

        // Back-to-back suppression and hide calls interleaved with container relayout.
        int token = mController.suppressSheet(StateChangeReason.NAVIGATION);
        assertEquals(SheetState.HIDDEN, mController.getSheetState());
        layoutOuterRoot(foldableWidth, foldableHeight);

        mController.unsuppressSheet(token);
        mController.getBottomSheetForTesting().endAnimationsForTesting();
        layoutOuterRoot(foldableWidth, foldableHeight);
        assertEquals(SheetState.HALF, mController.getSheetState());
        assertEquals(content, mController.getCurrentSheetContent());

        BottomSheetCoordinator sheet = mController.getBottomSheetForTesting();
        int maxSheetWidth = sheet.getMaxSheetWidth();
        assertTrue(maxSheetWidth < foldableWidth);
        assertFalse(sheet.isFullWidth());

        // Verify sheet is horizontally centered in wide container.
        float expectedTranslationX = (foldableWidth - maxSheetWidth) / 2f;
        assertEquals(expectedTranslationX, sheet.getView().getTranslationX(), MathUtils.EPSILON);

        // Child touch dispatch and click responsiveness after state recovery.
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        MotionEvent downEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, foldableWidth / 2f, 50f, 0);
        assertFalse(contentContainer.onInterceptTouchEvent(downEvent));
        downEvent.recycle();

        assertTrue(button.performClick());
        assertTrue(clicked[0]);

        // When in open state (HALF), gesture moves sheet across entire touch area.
        MotionEvent eventInside =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, foldableWidth / 2f, 500f, 0);
        assertTrue(sheet.shouldGestureMoveSheet(eventInside, eventInside));

        // When collapsed to PEEK, gestures within visible viewport move the sheet.
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        assertEquals(SheetState.PEEK, sheet.getSheetState());
        assertTrue(sheet.shouldGestureMoveSheet(eventInside, eventInside));

        MotionEvent eventLeft = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, -50f, 500f, 0);
        assertFalse(sheet.shouldGestureMoveSheet(eventLeft, eventLeft));

        MotionEvent eventRight =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, foldableWidth + 50f, 500f, 0);
        assertFalse(sheet.shouldGestureMoveSheet(eventRight, eventRight));

        eventInside.recycle();
        eventLeft.recycle();
        eventRight.recycle();
    }

    /**
     * Tests keyboard insets, bottom margins, and edge-to-edge insets interaction, verifying that
     * RESIZE_CONTENT height adjusts to visible viewport bounds when the keyboard appears.
     */
    @Test
    public void testBottomInsetsAndMargins_ViewportKeyboardAndResizeContentHeight() {
        mE2eBottomInsetDp = 48;
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        CONTAINER_HEIGHT);

        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);

        // 1. Initial state: margin=0, keyboard=0 -> getEdgeToEdgeBottomInset() = 48.
        assertEquals(48, sheet.getEdgeToEdgeBottomInset());
        assertEquals(48, sheet.getContentBottomPadding());

        // Setting a bottom margin suppresses the edge-to-edge bottom inset.
        sheet.setBottomMargin(60);
        assertEquals(0, sheet.getEdgeToEdgeBottomInset());
        assertEquals(0, sheet.getContentBottomPadding());

        // Restoring margin to 0 restores edge-to-edge inset.
        sheet.setBottomMargin(0);
        assertEquals(48, sheet.getEdgeToEdgeBottomInset());

        // When keyboard appears (300px), bottom inset drops: Math.max(0, 48 - 300) = 0.
        mKeyboardInsetSupplier.set(300);
        assertEquals(0, sheet.getEdgeToEdgeBottomInset());
        assertEquals(0, sheet.getContentBottomPadding());

        // Dismiss keyboard: edge-to-edge bottom inset returns to 48.
        mKeyboardInsetSupplier.set(0);
        assertEquals(48, sheet.getEdgeToEdgeBottomInset());
        assertEquals(48, sheet.getContentBottomPadding());

        // 2. RESIZE_CONTENT sheet in FULL state when keyboard appears and disappears.
        TestSheetContent resizeContent = new TestSheetContent(mActivity);
        resizeContent.mFullRatio = HeightMode.RESIZE_CONTENT;
        resizeContent.mMaxResizeContentHeightRatio = 1.0f;
        resizeContent.mHalfRatio = 0.5f;
        resizeContent.mPeekHeight = HeightMode.DISABLED;

        WindowInsetsCompat initialInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.NONE)
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(initialInsets);

        sheet.showContent(resizeContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        int initialContentHeight = contentContainer.getLayoutParams().height;
        assertEquals(CONTAINER_HEIGHT - 48, initialContentHeight);
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());

        // Keyboard appears (300px): WindowInsets IME and keyboard supplier shrink contentContainer.
        WindowInsetsCompat keyboardInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 300))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(keyboardInsets);
        mKeyboardInsetSupplier.set(300);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        int resizedContentHeight = contentContainer.getLayoutParams().height;
        assertEquals(CONTAINER_HEIGHT - 300, resizedContentHeight);
        assertEquals(0, sheet.getEdgeToEdgeBottomInset());
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());

        // Keyboard dismisses: WindowInsets and keyboard inset return to 0.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(initialInsets);
        mKeyboardInsetSupplier.set(0);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(initialContentHeight, contentContainer.getLayoutParams().height);
        assertEquals(48, sheet.getEdgeToEdgeBottomInset());
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(null);
    }

    /**
     * Guards container dimension specifications, isSmallScreen boundary thresholds, custom peek
     * clamping, alwaysFullWidth handling across LFF/standard modes, and gesture x-bounds.
     */
    @Test
    public void testContainerSizeSpecs_SmallScreenBoundaryPeekClampingAndGestureXBounds() {
        int minHalfFullDistance =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_min_full_half_distance);

        // 1. Exact isSmallScreen() boundary: threshold is 2 * minHalfFullDistance for
        // halfRatio=0.5.
        BottomSheetCoordinator boundarySheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        minHalfFullDistance * 2);

        TestSheetContent halfContent = new TestSheetContent(mActivity);
        halfContent.mHalfRatio = 0.5f;
        halfContent.mPeekHeight = 100;
        boundarySheet.showContent(halfContent);

        // Right at boundary: (1 - 0.5) * (2 * minHalfFullDistance) = minHalfFullDistance -> false.
        assertFalse(boundarySheet.isSmallScreen());

        // 1px below boundary -> isSmallScreen() becomes true.
        layoutOuterRoot(CONTAINER_WIDTH, minHalfFullDistance * 2 - 1);
        assertTrue(boundarySheet.isSmallScreen());

        // Restoring container height to boundary resets isSmallScreen() to false.
        layoutOuterRoot(CONTAINER_WIDTH, minHalfFullDistance * 2);
        assertFalse(boundarySheet.isSmallScreen());

        // 2. Zero / tiny container dimensions in DESKTOP_POPUP (height < desktopBottomMargin=24dp).
        int desktopBottomMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        BottomSheetCoordinator tinySheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ true,
                        /* alwaysFullWidth= */ false,
                        0,
                        desktopBottomMargin - 1);
        TestSheetContent popupContent = new TestSheetContent(mActivity);
        popupContent.mSupportsLargeFormFactor = true;
        tinySheet.showContent(popupContent);

        assertEquals(0, tinySheet.getMaxSheetHeight());
        assertEquals(0, tinySheet.getMaxSheetWidth());
        assertTrue(tinySheet.isSmallScreen());
        assertEquals(0f, tinySheet.getHalfRatio(), MathUtils.EPSILON);
        assertEquals(0f, tinySheet.getPeekRatio(), MathUtils.EPSILON);

        // 3. alwaysFullWidth behavior across STANDARD vs DESKTOP_POPUP.
        BottomSheetCoordinator standardFullWidthSheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ true, 1400, 1000);
        assertEquals(1400, standardFullWidthSheet.getMaxSheetWidth());
        assertTrue(standardFullWidthSheet.isFullWidth());

        BottomSheetCoordinator desktopSheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ true, /* alwaysFullWidth= */ false, 1400, 1000);
        desktopSheet.showContent(popupContent);
        int desktopSheetWidth = desktopSheet.getMaxSheetWidth();
        assertTrue(desktopSheetWidth < 1400);
        assertFalse(desktopSheet.isFullWidth());

        // 4. Custom peekHeight clamping when peek exceeds max sheet height.
        TestSheetContent tallPeekContent = new TestSheetContent(mActivity);
        tallPeekContent.mPeekHeight = 5000;
        boundarySheet.showContent(tallPeekContent);
        assertEquals(1.0f, boundarySheet.getPeekRatio(), MathUtils.EPSILON);
        assertEquals(boundarySheet.getMaxSheetHeight(), boundarySheet.getPeekHeightPx());

        // 5. Horizontal gesture bounds on 1400px container in LTR and RTL.
        BottomSheetCoordinator wideSheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ false, 1400, 1000);
        wideSheet.showContent(halfContent);
        wideSheet.setSheetState(SheetState.PEEK, /* animate= */ false);

        int maxSheetWidth = wideSheet.getMaxSheetWidth();
        float expectedTranslationX = (1400 - maxSheetWidth) / 2f;
        assertEquals(
                expectedTranslationX, wideSheet.getView().getTranslationX(), MathUtils.EPSILON);

        // Verify RTL horizontal centering.
        LocalizationUtils.setRtlForTesting(true);
        BottomSheetCoordinator rtlSheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ false, 1400, 1000);
        rtlSheet.showContent(halfContent);
        assertEquals(
                -expectedTranslationX, rtlSheet.getView().getTranslationX(), MathUtils.EPSILON);
        LocalizationUtils.setRtlForTesting(false);

        // Rebuild standard LTR wide sheet for gesture bounds.
        wideSheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ false, 1400, 1000);
        wideSheet.showContent(halfContent);
        wideSheet.setSheetState(SheetState.PEEK, /* animate= */ false);

        // Gesture bounds: shouldGestureMoveSheet() bounds rawX by
        // (visibleViewportRect.left, visibleViewportRect.left + containerWidth).
        MotionEvent insideCenterEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 700f, 500f, 0);
        assertTrue(wideSheet.shouldGestureMoveSheet(insideCenterEvent, insideCenterEvent));

        MotionEvent insideNearLeftEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 100f, 500f, 0);
        assertTrue(wideSheet.shouldGestureMoveSheet(insideNearLeftEvent, insideNearLeftEvent));

        MotionEvent outsideLeftEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, -10f, 500f, 0);
        assertFalse(wideSheet.shouldGestureMoveSheet(outsideLeftEvent, outsideLeftEvent));

        MotionEvent outsideRightEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 1450f, 500f, 0);
        assertFalse(wideSheet.shouldGestureMoveSheet(outsideRightEvent, outsideRightEvent));

        insideCenterEvent.recycle();
        insideNearLeftEvent.recycle();
        outsideLeftEvent.recycle();
        outsideRightEvent.recycle();
    }

    /**
     * Tests large form factor desktop popup layout mode with zero caller margin and dynamic
     * container height bounds.
     */
    @Test
    public void testLargeFormFactor_DesktopPopupZeroCallerMarginAndContainerHeight() {
        int desktopMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        int lffWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width);

        mE2eBottomInsetDp = 24;
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ true, /* alwaysFullWidth= */ false, 1400, 1000);
        assertEquals(0, sheet.getContainerBottomMargin());
        assertEquals(0, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(24, sheet.getEdgeToEdgeBottomInset());

        TestSheetContent popupContent = new TestSheetContent(mActivity);
        popupContent.mSupportsLargeFormFactor = true;
        popupContent.mHasCustomScrimLifecycle = true;

        sheet.showContent(popupContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutOuterRoot(1400, 1000);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(SheetLayoutMode.DESKTOP_POPUP, sheet.getView().getSheetLayoutMode());
        assertTrue(sheet.isLargeFormFactorUiEnabled());
        assertEquals(desktopMargin, sheet.getContainerBottomMargin());
        assertEquals(
                desktopMargin,
                ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(1000 - desktopMargin, mSheetContainer.getHeight());
        assertEquals(0, sheet.getEdgeToEdgeBottomInset());
        assertEquals(1000 - 2 * desktopMargin, sheet.getMaxSheetHeight());
        assertEquals(lffWidth, sheet.getMaxSheetWidth());

        // Dynamic container height change updates max sheet height.
        layoutOuterRoot(1400, 800);
        assertEquals(800 - desktopMargin, mSheetContainer.getHeight());
        assertEquals(800 - 2 * desktopMargin, sheet.getMaxSheetHeight());

        // Transition to non-LFF content restores caller margin of 0.
        TestSheetContent standardContent = new TestSheetContent(mActivity);
        standardContent.mSupportsLargeFormFactor = false;
        sheet.showContent(standardContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutOuterRoot(1400, 800);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(0, sheet.getContainerBottomMargin());
        assertEquals(0, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(800, mSheetContainer.getHeight());
        assertEquals(800, sheet.getMaxSheetHeight());
    }

    /**
     * Tests display density scaling, partial keyboard deductions, and dynamic edge-to-edge supplier
     * updates.
     */
    @Test
    @Config(qualifiers = "xxhdpi")
    public void testHighDensityDisplay_EdgeToEdgeScalingPartialKeyboardAndDynamicUpdate() {
        float density = mActivity.getResources().getDisplayMetrics().density;
        assertEquals(3.0f, density, MathUtils.EPSILON);

        mE2eBottomInsetDp = 24;
        int expectedE2ePx = Math.round(24 * density);

        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ false, 1080, 2000);
        View contentContainer = sheet.getView().findViewById(R.id.bottom_sheet_content);
        TestSheetContent content = new TestSheetContent(mActivity);
        sheet.showContent(content);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        layoutOuterRoot(1080, 2000);

        assertEquals(expectedE2ePx, sheet.getEdgeToEdgeBottomInset());
        assertEquals(expectedE2ePx, sheet.getContentBottomPadding());
        assertEquals(expectedE2ePx, contentContainer.getPaddingBottom());
        assertEquals(1000f - expectedE2ePx, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Partial keyboard deduction: when keyboard inset < e2e inset.
        mKeyboardInsetSupplier.set(20);
        layoutOuterRoot(1080, 2000);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(expectedE2ePx - 20, sheet.getEdgeToEdgeBottomInset());
        assertEquals(expectedE2ePx - 20, sheet.getContentBottomPadding());
        assertEquals(expectedE2ePx - 20, contentContainer.getPaddingBottom());
        assertEquals(
                1000f - (expectedE2ePx - 20), sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Full keyboard deduction: when keyboard inset >= e2e inset.
        mKeyboardInsetSupplier.set(100);
        layoutOuterRoot(1080, 2000);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(0, sheet.getEdgeToEdgeBottomInset());
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());
        assertEquals(1000f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Keyboard dismissed.
        mKeyboardInsetSupplier.set(0);
        layoutOuterRoot(1080, 2000);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(expectedE2ePx, sheet.getEdgeToEdgeBottomInset());
        assertEquals(expectedE2ePx, sheet.getContentBottomPadding());
        assertEquals(expectedE2ePx, contentContainer.getPaddingBottom());
        assertEquals(1000f - expectedE2ePx, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Dynamic edge-to-edge supplier update without recreating coordinator.
        mE2eBottomInsetDp = 32;
        int updatedExpectedE2ePx = Math.round(32 * density);
        layoutOuterRoot(1080, 2000);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(updatedExpectedE2ePx, sheet.getEdgeToEdgeBottomInset());
        assertEquals(updatedExpectedE2ePx, sheet.getContentBottomPadding());
        assertEquals(updatedExpectedE2ePx, contentContainer.getPaddingBottom());
        assertEquals(
                1000f - updatedExpectedE2ePx, sheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    /**
     * Tests WindowInsetsCompat and display frame fallback handling with edge-to-edge and keyboard
     * insets for sheets covering bottom controls.
     */
    @Test
    public void testViewportInsets_ResizeContentCoversBottomControlsAndDisplayFrameFallback() {
        mE2eBottomInsetDp = 24;

        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ false, 1080, 2000);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);

        // a) coversBottomControls == true on RESIZE_CONTENT with WindowInsetsCompat.
        TestSheetContent resizeCoverContent = new TestSheetContent(mActivity);
        resizeCoverContent.mFullRatio = HeightMode.RESIZE_CONTENT;
        resizeCoverContent.mMaxResizeContentHeightRatio = 1.0f;
        resizeCoverContent.mHalfRatio = 0.5f;
        resizeCoverContent.mPeekHeight = 200;
        resizeCoverContent.mCoversBottomControls = true;

        WindowInsetsCompat insetsWithBars =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 30, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 80))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.NONE)
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsWithBars);

        sheet.showContent(resizeCoverContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(24, sheet.getEdgeToEdgeBottomInset());
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(new Rect(0, 30, 1080, 2000), sheet.getVisibleViewportRectForTesting());
        assertEquals(1970, contentContainer.getLayoutParams().height);

        // IME appears with bottom = 360px.
        WindowInsetsCompat imeInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 30, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 80))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 360))
                        .build();
        mKeyboardInsetSupplier.set(360);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(imeInsets);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(new Rect(0, 30, 1080, 1640), sheet.getVisibleViewportRectForTesting());
        assertEquals(1610, contentContainer.getLayoutParams().height);
        mKeyboardInsetSupplier.set(0);

        // b) coversBottomControls == false on RESIZE_CONTENT with e2eBottomInset (90px) >
        // systemBars bottom (40px).
        mE2eBottomInsetDp = 90;
        WindowInsetsCompat insetsWithBarsOnly =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 40))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.NONE)
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsWithBarsOnly);

        TestSheetContent nonCoverResizeContent = new TestSheetContent(mActivity);
        nonCoverResizeContent.mFullRatio = HeightMode.RESIZE_CONTENT;
        nonCoverResizeContent.mMaxResizeContentHeightRatio = 1.0f;
        nonCoverResizeContent.mCoversBottomControls = false;

        sheet.showContent(nonCoverResizeContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(new Rect(0, 0, 1080, 1910), sheet.getVisibleViewportRectForTesting());
        assertEquals(1910, contentContainer.getLayoutParams().height);

        // c) Display frame fallback when WindowInsetsCompat is null.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(null);
        mE2eBottomInsetDp = 48;

        Rect displayFrame = new Rect();
        mActivity.getWindow().getDecorView().getWindowVisibleDisplayFrame(displayFrame);
        layoutOuterRoot(displayFrame.width(), displayFrame.height());

        // Test standard content: verifies padding on coordinator and view hierarchy.
        TestSheetContent standardCoverContent = new TestSheetContent(mActivity);
        standardCoverContent.mCoversBottomControls = true;
        standardCoverContent.mPeekHeight = 200;
        sheet.showContent(standardCoverContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(displayFrame, sheet.getVisibleViewportRectForTesting());
        assertEquals(0, sheet.getContentBottomPadding());
        assertEquals(0, contentContainer.getPaddingBottom());

        TestSheetContent standardNonCoverContent = new TestSheetContent(mActivity);
        standardNonCoverContent.mCoversBottomControls = false;
        sheet.showContent(standardNonCoverContent);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(
                new Rect(
                        displayFrame.left,
                        displayFrame.top,
                        displayFrame.right,
                        displayFrame.bottom - 48),
                sheet.getVisibleViewportRectForTesting());
        assertEquals(48, sheet.getContentBottomPadding());
        assertEquals(48, contentContainer.getPaddingBottom());

        // Test RESIZE_CONTENT: verifies container height clamping on bound view hierarchy.
        TestSheetContent fallbackResizeCover = new TestSheetContent(mActivity);
        fallbackResizeCover.mFullRatio = HeightMode.RESIZE_CONTENT;
        fallbackResizeCover.mMaxResizeContentHeightRatio = 1.0f;
        fallbackResizeCover.mCoversBottomControls = true;
        fallbackResizeCover.mPeekHeight = 200;
        sheet.showContent(fallbackResizeCover);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(displayFrame.height(), contentContainer.getLayoutParams().height);
        assertEquals(0, contentContainer.getPaddingBottom());

        TestSheetContent fallbackResizeNonCover = new TestSheetContent(mActivity);
        fallbackResizeNonCover.mFullRatio = HeightMode.RESIZE_CONTENT;
        fallbackResizeNonCover.mMaxResizeContentHeightRatio = 1.0f;
        fallbackResizeNonCover.mCoversBottomControls = false;
        sheet.showContent(fallbackResizeNonCover);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);

        assertEquals(displayFrame.height() - 48, contentContainer.getLayoutParams().height);
        assertEquals(0, contentContainer.getPaddingBottom());
    }

    /**
     * Tests horizontal gesture movement bounds with left viewport insets, hiding state, and browser
     * controls offsets.
     */
    @Test
    public void testShouldGestureMoveSheet_LeftViewportInsetHidingAndBrowserControlsOffset() {
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false, /* alwaysFullWidth= */ false, 1400, 1000);
        TestSheetContent content = new TestSheetContent(mActivity);
        content.mHideOnScroll = true;
        content.mPeekHeight = 200;
        sheet.showContent(content);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);

        // Apply left viewport inset (e.g. landscape cutout).
        WindowInsetsCompat leftInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(60, 0, 0, 0))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(leftInsets);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);

        MotionEvent outsideLeftEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 30f, 500f, 0);
        assertFalse(sheet.shouldGestureMoveSheet(outsideLeftEvent, outsideLeftEvent));

        MotionEvent insideEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 200f, 500f, 0);
        assertTrue(sheet.shouldGestureMoveSheet(insideEvent, insideEvent));

        // Shifted right boundary: endX = startX (60) + mContainerWidth (1400) = 1460.
        // Coordinate 1420f is inside (proving leftInsets shifted endX past 1400f), while 1470f is
        // outside.
        MotionEvent shiftedInsideRightEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 1420f, 500f, 0);
        assertTrue(sheet.shouldGestureMoveSheet(shiftedInsideRightEvent, shiftedInsideRightEvent));

        MotionEvent shiftedOutsideRightEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 1470f, 500f, 0);
        assertFalse(
                sheet.shouldGestureMoveSheet(shiftedOutsideRightEvent, shiftedOutsideRightEvent));

        // When animating to HIDDEN, isHiding() becomes true and rejects gestures before settle
        // completes.
        sheet.setSheetState(SheetState.HIDDEN, /* animate= */ true);
        assertTrue(sheet.isHiding());
        assertFalse(sheet.shouldGestureMoveSheet(insideEvent, insideEvent));
        sheet.endAnimationsForTesting();

        // Restore to PEEK to verify browser controls offset behavior.
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        sheet.setBrowserControlsHiddenRatio(0.5f);
        assertFalse(sheet.shouldGestureMoveSheet(insideEvent, insideEvent));

        sheet.setBrowserControlsHiddenRatio(0.0f);
        assertTrue(sheet.shouldGestureMoveSheet(insideEvent, insideEvent));

        // When sheet is open (FULL state), horizontal bounds restriction is bypassed.
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        assertTrue(sheet.shouldGestureMoveSheet(outsideLeftEvent, outsideLeftEvent));
        assertTrue(
                sheet.shouldGestureMoveSheet(shiftedOutsideRightEvent, shiftedOutsideRightEvent));

        outsideLeftEvent.recycle();
        insideEvent.recycle();
        shiftedInsideRightEvent.recycle();
        shiftedOutsideRightEvent.recycle();
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testImeTransition_OpenCloseLayout() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();

        ViewGroup contentRoot = mActivity.findViewById(android.R.id.content);
        contentRoot.setClipChildren(true);
        contentRoot.setClipToPadding(true);
        mOuterRoot.setClipChildren(true);
        mOuterRoot.setClipToPadding(true);
        mSheetContainer.setClipChildren(false);
        mSheetContainer.setClipToPadding(true);

        TestSheetContent content = buildResizeImeContent();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        sheet.showContent(content);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(600f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Open 0 -> 800 (2000 -> 1200): promotes HALF -> FULL; baseline keeps container at 0f.
        WindowInsetsAnimationCompat openAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        WindowInsetsAnimationCompat.BoundsCompat bounds =
                new WindowInsetsAnimationCompat.BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 800));
        listener.onPrepare(openAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 0));
        mKeyboardInsetSupplier.set(800);
        layoutContainerOnly(CONTAINER_WIDTH, 1200);
        listener.onStart(openAnim, bounds);

        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertFalse(mSheetContainer.getClipChildren());
        assertTrue(mSheetContainer.getClipToPadding());
        assertTrue(mOuterRoot.getClipChildren());
        assertTrue(mOuterRoot.getClipToPadding());
        assertTrue(contentRoot.getClipChildren());
        assertTrue(contentRoot.getClipToPadding());

        listener.onProgress(createImeInsets(400, 0), List.of(openAnim));
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);

        listener.onEnd(openAnim);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);

        // Close 800 -> 0 (1200 -> 2000): reverts FULL -> HALF.
        WindowInsetsAnimationCompat closeAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        listener.onPrepare(closeAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        mKeyboardInsetSupplier.set(0);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        listener.onStart(closeAnim, bounds);

        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertEquals(600f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);

        listener.onProgress(createImeInsets(400, 0), List.of(closeAnim));
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(closeAnim);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertTrue(mOuterRoot.getClipChildren());
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testImeTransition_ThreeButtonNavAndNonImeInsets() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();

        TestSheetContent content = buildResizeImeContent();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 100));
        layoutContainerOnly(CONTAINER_WIDTH, 1900);
        sheet.showContent(content);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(570f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(1900, sheet.getVisibleViewportRectForTesting().bottom);

        WindowInsetsAnimationCompat.BoundsCompat bounds =
                new WindowInsetsAnimationCompat.BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 800));
        WindowInsetsAnimationCompat openAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        listener.onPrepare(openAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 100));
        mKeyboardInsetSupplier.set(800);
        layoutContainerOnly(CONTAINER_WIDTH, 1200);
        listener.onStart(openAnim, bounds);
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);

        WindowInsetsAnimationCompat statusAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.statusBars(), null, 200);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 100, 100));
        listener.onProgress(createImeInsets(400, 100, 100), List.of(openAnim, statusAnim));
        assertEquals(100, sheet.getVisibleViewportRectForTesting().top);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 100, 150));
        listener.onEnd(statusAnim);
        assertEquals(150, sheet.getVisibleViewportRectForTesting().top);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(openAnim);

        WindowInsetsAnimationCompat closeAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        listener.onPrepare(closeAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 100));
        mKeyboardInsetSupplier.set(0);
        layoutContainerOnly(CONTAINER_WIDTH, 1900);
        listener.onStart(closeAnim, bounds);
        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertEquals(570f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);

        listener.onProgress(createImeInsets(400, 100), List.of(closeAnim));
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(closeAnim);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testImeTransition_FullSheetAndShortImeLayout() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();

        TestSheetContent content = buildResizeImeContent();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        sheet.showContent(content);
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // FULL sheet stays anchored at 0f on IME open and close.
        WindowInsetsAnimationCompat.BoundsCompat bounds =
                new WindowInsetsAnimationCompat.BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 800));
        WindowInsetsAnimationCompat openAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        listener.onPrepare(openAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 0));
        mKeyboardInsetSupplier.set(800);
        layoutContainerOnly(CONTAINER_WIDTH, 1200);
        listener.onStart(openAnim, bounds);
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onProgress(createImeInsets(400, 0), List.of(openAnim));
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(openAnim);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);

        WindowInsetsAnimationCompat closeAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        listener.onPrepare(closeAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        mKeyboardInsetSupplier.set(0);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        listener.onStart(closeAnim, bounds);
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(closeAnim);

        // Short edge-to-edge IME (50px <= 102px nav bar) leaves container unresized and at 0f.
        mE2eBottomInsetDp = 34;
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 102));
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(102, sheet.getEdgeToEdgeBottomInset());
        assertEquals(1898, sheet.getVisibleViewportRectForTesting().bottom);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(498f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        WindowInsetsAnimationCompat shortAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
        listener.onPrepare(shortAnim);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(50, 102));
        mKeyboardInsetSupplier.set(50);
        listener.onStart(
                shortAnim,
                new WindowInsetsAnimationCompat.BoundsCompat(Insets.NONE, Insets.of(0, 0, 0, 50)));
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertEquals(52, sheet.getEdgeToEdgeBottomInset());
        assertEquals(1898, sheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(548f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        listener.onProgress(createImeInsets(25, 102), List.of(shortAnim));
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(shortAnim);
        assertEquals(0f, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertEquals(52, sheet.getEdgeToEdgeBottomInset());
        mKeyboardInsetSupplier.set(0);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testHandlebarLayout_StandardAndPeekDimensions() {
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        CONTAINER_HEIGHT);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        TouchRestrictingFrameLayout toolbarContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_toolbar_container);
        ImageView handlebar = sheet.getView().getHandlebarForTesting();

        TestSheetContent content =
                buildHandlebarContent(MAX_HEIGHT_RATIO, /* supportsLargeFormFactor= */ false);
        content.mPeekHeight = 120;
        View toolbarView = new View(mActivity);
        toolbarView.setLayoutParams(
                new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 100));
        content.setToolbarView(toolbarView);

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        showContentAndLayout(sheet, content, SheetState.FULL, CONTAINER_WIDTH, CONTAINER_HEIGHT);

        int paddingTopDimen =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_handlebar_padding_top);
        assertEquals(ViewUtils.dpToPx(mActivity, 10), paddingTopDimen);
        int handlebarHeight = assertHandlebarMetrics(handlebar, paddingTopDimen, 0);
        MarginLayoutParams toolbarParams = (MarginLayoutParams) toolbarContainer.getLayoutParams();
        assertEquals(handlebarHeight, toolbarParams.topMargin);
        assertContentContainerBounds(
                contentContainer,
                handlebarHeight,
                ViewGroup.LayoutParams.MATCH_PARENT,
                CONTAINER_HEIGHT);

        assertEquals(120 + handlebarHeight, sheet.getPeekHeightPx());
        content.mPeekHeight = HeightMode.DEFAULT;
        assertEquals(100 + handlebarHeight, sheet.getPeekHeightPx());

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 0));
        int expectedProjectedContainerHeight = CONTAINER_HEIGHT - getContainerTopInDecor() - 800;
        assertEquals(
                expectedProjectedContainerHeight - handlebarHeight,
                sheet.getProjectedContentHeightForIme());
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testHandlebarLayout_ResizeContentMobile() {
        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ false,
                        /* alwaysFullWidth= */ false,
                        CONTAINER_WIDTH,
                        CONTAINER_HEIGHT);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        ImageView handlebar = sheet.getView().getHandlebarForTesting();

        TestSheetContent content =
                buildHandlebarContent(
                        HeightMode.RESIZE_CONTENT, /* supportsLargeFormFactor= */ false);

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        showContentAndLayout(sheet, content, SheetState.HALF, CONTAINER_WIDTH, CONTAINER_HEIGHT);

        int handlebarHeight = assertHandlebarMetrics(handlebar, ViewUtils.dpToPx(mActivity, 10), 0);

        // RESIZE_CONTENT subtracts handlebarHeight so contentContainer stays flush with the
        // visible sheet bottom.
        assertContentContainerBounds(
                contentContainer, handlebarHeight, 1000 - handlebarHeight, 1000);

        // Dragging between HALF and FULL resizes the content container.
        sheet.setSheetOffset(1400f, /* shouldAnimate= */ false);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertContentContainerBounds(
                contentContainer, handlebarHeight, 1400 - handlebarHeight, 1400);

        // FULL state.
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertContentContainerBounds(
                contentContainer,
                handlebarHeight,
                CONTAINER_HEIGHT - handlebarHeight,
                CONTAINER_HEIGHT);

        // IME open: projected and laid-out heights subtract handlebarHeight.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 0));
        int expectedProjectedContainerHeight = CONTAINER_HEIGHT - getContainerTopInDecor() - 800;
        assertEquals(
                expectedProjectedContainerHeight - handlebarHeight,
                sheet.getProjectedContentHeightForIme());
        mKeyboardInsetSupplier.set(800);
        layoutContainerOnly(CONTAINER_WIDTH, expectedProjectedContainerHeight);
        assertContentContainerBounds(
                contentContainer,
                handlebarHeight,
                expectedProjectedContainerHeight - handlebarHeight,
                expectedProjectedContainerHeight);

        // Small-screen fallback disables RESIZE_CONTENT and returns to MATCH_PARENT.
        mKeyboardInsetSupplier.set(0);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        int shortHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_min_full_half_distance);
        layoutOuterRoot(CONTAINER_WIDTH, shortHeight);
        assertTrue(sheet.isSmallScreen());
        assertContentContainerBounds(
                contentContainer,
                handlebarHeight,
                ViewGroup.LayoutParams.MATCH_PARENT,
                shortHeight);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testHandlebarLayout_DesktopPopup() {
        int desktopMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        int desktopHandlebarPadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.bottom_sheet_handlebar_padding_vertical_desktop);

        BottomSheetCoordinator sheet =
                buildCoordinator(
                        /* isLargeFormFactor= */ true, /* alwaysFullWidth= */ false, 1400, 1000);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        ImageView handlebar = sheet.getView().getHandlebarForTesting();

        // 1. Standard fixed-ratio popup content subtracts handlebarHeight.
        TestSheetContent standardPopup =
                buildHandlebarContent(MAX_HEIGHT_RATIO, /* supportsLargeFormFactor= */ true);
        showContentAndLayout(sheet, standardPopup, SheetState.HALF, 1400, 1000);

        int maxSheetHeight = 1000 - 2 * desktopMargin;
        int halfHeight = (int) (0.5f * maxSheetHeight);
        int handlebarHeight =
                assertHandlebarMetrics(handlebar, desktopHandlebarPadding, desktopHandlebarPadding);
        assertContentContainerBounds(
                contentContainer, handlebarHeight, halfHeight - handlebarHeight, halfHeight);

        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutOuterRoot(1400, 1000);
        assertContentContainerBounds(
                contentContainer,
                handlebarHeight,
                maxSheetHeight - handlebarHeight,
                maxSheetHeight);

        // 2. RESIZE_CONTENT popup content also subtracts handlebarHeight.
        TestSheetContent resizePopup =
                buildHandlebarContent(
                        HeightMode.RESIZE_CONTENT, /* supportsLargeFormFactor= */ true);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        showContentAndLayout(sheet, resizePopup, SheetState.FULL, 1400, 1000);

        assertContentContainerBounds(
                contentContainer,
                handlebarHeight,
                maxSheetHeight - handlebarHeight,
                maxSheetHeight);
    }

    private TestSheetContent buildHandlebarContent(
            float fullRatio, boolean supportsLargeFormFactor) {
        TestSheetContent content = new TestSheetContent(mActivity);
        content.mShowHandlebar = true;
        content.mHalfRatio = 0.5f;
        content.mFullRatio = fullRatio;
        content.mMaxResizeContentHeightRatio = MAX_HEIGHT_RATIO;
        content.mSupportsLargeFormFactor = supportsLargeFormFactor;
        return content;
    }

    private int assertHandlebarMetrics(
            ImageView handlebar, int expectedPaddingTop, int expectedPaddingBottom) {
        int expectedHeight =
                expectedPaddingTop + expectedPaddingBottom + ViewUtils.dpToPx(mActivity, 4);
        assertEquals(View.VISIBLE, handlebar.getVisibility());
        assertEquals(expectedPaddingTop, handlebar.getPaddingTop());
        assertEquals(expectedPaddingBottom, handlebar.getPaddingBottom());
        assertEquals(expectedHeight, handlebar.getMeasuredHeight());
        return expectedHeight;
    }

    private static void assertContentContainerBounds(
            View contentContainer,
            int expectedTopMargin,
            int expectedParamHeight,
            int expectedBottom) {
        MarginLayoutParams params = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(expectedTopMargin, params.topMargin);
        assertEquals(expectedParamHeight, params.height);
        assertEquals(expectedTopMargin, contentContainer.getTop());
        assertEquals(expectedBottom - expectedTopMargin, contentContainer.getHeight());
        assertEquals(expectedBottom, contentContainer.getBottom());
    }

    private void showContentAndLayout(
            BottomSheetCoordinator sheet,
            BottomSheetContent content,
            @SheetState int state,
            int width,
            int height) {
        sheet.showContent(content);
        sheet.setSheetState(state, /* animate= */ false);
        layoutOuterRoot(width, height);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_SmoothOpenCloseLayout() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        ViewGroup contentRoot = mActivity.findViewById(android.R.id.content);
        assertTrue(mOuterRoot.getClipChildren());
        assertTrue(mOuterRoot.getClipToPadding());
        assertTrue(contentRoot.getClipChildren());
        assertTrue(contentRoot.getClipToPadding());

        AtomicInteger measureCount = new AtomicInteger();
        AtomicInteger layoutCount = new AtomicInteger();
        TestSheetContent content = buildResizeImeContent();
        content.setContentView(
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        measureCount.incrementAndGet();
                        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
                    }

                    @Override
                    protected void onLayout(
                            boolean changed, int left, int top, int right, int bottom) {
                        layoutCount.incrementAndGet();
                        super.onLayout(changed, left, top, right, bottom);
                    }
                });
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        sheet.showContent(content);
        assertClipState(true, true, true);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(600f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Open 0 -> 800 (2000 -> 1200): promotes HALF -> FULL with zero per-frame relayouts.
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(800);
        WindowInsetsAnimationCompat openAnim = startImeTransition(listener, 800, 0, 1200, bounds);
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertEquals(0f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertContainerTranslationY(600f);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertClipState(true, false, false);
        assertFalse(contentRoot.getClipChildren());
        assertFalse(contentRoot.getClipToPadding());

        int baselineMeasures = measureCount.get();
        int baselineLayouts = layoutCount.get();
        assertImeProgress(listener, openAnim, 0, 0, 600f);
        assertImeProgress(listener, openAnim, 400, 0, 300f);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(baselineMeasures, measureCount.get());
        assertEquals(baselineLayouts, layoutCount.get());
        assertFalse(sheet.getView().isLayoutRequested());

        listener.onEnd(openAnim);
        assertResetContainerState();
        assertTrue(contentRoot.getClipChildren());
        assertTrue(contentRoot.getClipToPadding());

        // Close 800 -> 0 (1200 -> 2000): reverts FULL -> HALF and translates smoothly 0 -> 600f.
        WindowInsetsAnimationCompat closeAnim =
                startImeTransition(listener, 0, 0, CONTAINER_HEIGHT, bounds);
        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertEquals(600f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertContainerTranslationY(-600f);
        assertFalse(mOuterRoot.getClipChildren());
        assertImeProgress(listener, closeAnim, 800, 0, -600f);
        assertImeProgress(listener, closeAnim, 400, 0, -300f);
        listener.onEnd(closeAnim);
        assertResetContainerState();
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_SmoothThreeButtonNavAndNonImeInsets() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 100));
        layoutContainerOnly(CONTAINER_WIDTH, 1900);
        sheet.showContent(buildResizeImeContent());
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(570f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(800);
        WindowInsetsAnimationCompat openAnim = startImeTransition(listener, 800, 100, 1200, bounds);
        assertEquals(SheetState.FULL, sheet.getSheetState());
        assertContainerTranslationY(570f);
        assertImeProgress(listener, openAnim, 0, 100, 570f);
        assertImeProgress(listener, openAnim, 100, 100, 570f);
        assertImeProgress(listener, openAnim, 450, 100, 285f);
        listener.onEnd(openAnim);
        assertResetContainerState();

        // Close 1200 -> 1900, supersede with overlapping reopen, and verify non-IME inset updates.
        WindowInsetsAnimationCompat closeAnim = startImeTransition(listener, 0, 100, 1900, bounds);
        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertContainerTranslationY(-570f);
        assertImeProgress(listener, closeAnim, 800, 100, -570f);
        float expectedCloseMid = -570f * (300f / 700f);
        assertImeProgress(listener, closeAnim, 400, 100, expectedCloseMid);
        float expectedVisualTopAtReversal = 570f + expectedCloseMid;

        WindowInsetsAnimationCompat reopenAnim =
                startImeTransition(listener, 800, 100, 1200, bounds);
        assertContainerTranslationY(expectedVisualTopAtReversal);
        listener.onEnd(closeAnim);
        assertFalse(mOuterRoot.getClipChildren());

        WindowInsetsAnimationCompat statusAnim =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.statusBars(), null, 200);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 100, 100));
        listener.onProgress(createImeInsets(600, 100, 100), List.of(reopenAnim, statusAnim));
        assertEquals(100, sheet.getVisibleViewportRectForTesting().top);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertContainerTranslationY(expectedVisualTopAtReversal * 0.5f);

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(800, 100, 150));
        listener.onEnd(statusAnim);
        assertEquals(150, sheet.getVisibleViewportRectForTesting().top);
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertContainerTranslationY(expectedVisualTopAtReversal * 0.5f);
        assertFalse(mOuterRoot.getClipChildren());
        listener.onEnd(reopenAnim);
        assertResetContainerState();
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_SmoothFullSheetShortImeAndEdgeToEdge() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        sheet.showContent(buildResizeImeContent());
        sheet.setSheetState(SheetState.FULL, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // FULL -> FULL sheet has identical top (0f == 0f): skipped at onStart with zero teleport.
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(800);
        assertIgnoredIme(listener, 800, 400, 0, 1200, bounds);
        assertIgnoredIme(listener, 0, 400, 0, CONTAINER_HEIGHT, bounds);

        // Short edge-to-edge IME (50px <= 102px nav bar) is rejected at onStart.
        mE2eBottomInsetDp = 34;
        setRawImeInsets(0, 102);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(498f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        assertIgnoredIme(listener, 50, 25, 102, /* layoutHeightPx= */ 0, imeBounds(50));
        assertEquals(52, sheet.getEdgeToEdgeBottomInset());

        // Full edge-to-edge IME aligns to the 102px resting lift when !coversBottomControls().
        setRawImeInsets(0, 102);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        WindowInsetsAnimationCompat e2eOpenAnim =
                startImeTransition(listener, 800, 102, 1200, bounds);
        assertContainerTranslationY(498f);
        assertImeProgress(listener, e2eOpenAnim, 0, 102, 498f);
        assertVisualSheetTop(sheet, 498f);
        assertImeProgress(listener, e2eOpenAnim, 50, 102, 498f);
        assertImeProgress(listener, e2eOpenAnim, 451, 102, 249f);
        assertImeProgress(listener, e2eOpenAnim, 800, 102, 0f);
        listener.onEnd(e2eOpenAnim);
        assertResetContainerState();

        WindowInsetsAnimationCompat e2eCloseAnim =
                startImeTransition(listener, 0, 102, CONTAINER_HEIGHT, bounds);
        assertContainerTranslationY(-498f);
        assertImeProgress(listener, e2eCloseAnim, 800, 102, -498f);
        assertVisualSheetTop(sheet, 0f);
        assertImeProgress(listener, e2eCloseAnim, 451, 102, -249f);
        assertVisualSheetTop(sheet, 249f);
        assertImeProgress(listener, e2eCloseAnim, 50, 102, 0f);
        assertImeProgress(listener, e2eCloseAnim, 0, 102, 0f);
        listener.onEnd(e2eCloseAnim);
        assertResetContainerState();
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_EdgeToEdgePeekAndCoversBottomControls() {
        mE2eBottomInsetDp = 34;
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(800);

        // 1. PEEK with !coversBottomControls() uses resting E2E lift (102px), with no 102px jump.
        TestSheetContent peekContent = buildResizeImeContent();
        peekContent.mPeekHeight = 200;
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 102));
        sheet.showContent(peekContent);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertEquals(1698f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        WindowInsetsAnimationCompat openAnim = startImeTransition(listener, 800, 102, 1200, bounds);
        assertContainerTranslationY(698f);
        assertImeProgress(listener, openAnim, 0, 102, 698f);
        assertVisualSheetTop(sheet, 1698f);
        assertImeProgress(listener, openAnim, 400, 102, 400f);
        listener.onEnd(openAnim);
        assertEquals(1000f, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        WindowInsetsAnimationCompat closeAnim =
                startImeTransition(listener, 0, 102, CONTAINER_HEIGHT, bounds);
        assertContainerTranslationY(-698f);
        assertImeProgress(listener, closeAnim, 800, 102, -698f);
        assertVisualSheetTop(sheet, 1000f);
        assertImeProgress(listener, closeAnim, 400, 102, -298f);
        listener.onEnd(closeAnim);

        // 2. coversBottomControls() == true: HALF uses R=0 (600 * 750/800 / -600 * 50/800).
        TestSheetContent coversContent = buildResizeImeContent();
        coversContent.mPeekHeight = 200;
        coversContent.mCoversBottomControls = true;
        sheet.showContent(coversContent);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        WindowInsetsAnimationCompat coversOpenAnim =
                startImeTransition(listener, 800, 102, 1200, bounds);
        assertContainerTranslationY(600f);
        assertImeProgress(listener, coversOpenAnim, 50, 102, 562.5f);
        listener.onEnd(coversOpenAnim);

        WindowInsetsAnimationCompat coversCloseAnim =
                startImeTransition(listener, 0, 102, CONTAINER_HEIGHT, bounds);
        assertContainerTranslationY(-600f);
        assertImeProgress(listener, coversCloseAnim, 50, 102, -37.5f);
        listener.onEnd(coversCloseAnim);

        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        WindowInsetsAnimationCompat coversPeekOpen =
                startImeTransition(listener, 800, 102, 1200, bounds);
        assertImeProgress(listener, coversPeekOpen, 0, 102, 698f);
        assertVisualSheetTop(sheet, 1698f);
        listener.onEnd(coversPeekOpen);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_OverlayModeAndUnresizedDismiss_AreIgnored() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        sheet.showContent(buildResizeImeContent());
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(800);

        // 1. Overlay-mode open (container stays 2000), then overlay flag clears before close
        // onStart without a container resize (2000 -> 2000): must not translate container.
        when(mInsetObserver.isKeyboardInOverlayMode()).thenReturn(true);
        assertIgnoredIme(listener, 800, 400, 0, /* layoutHeightPx= */ 0, bounds);
        WindowInsetsAnimationCompat overlayCloseAnim = createImeAnimation();
        listener.onPrepare(overlayCloseAnim);
        when(mInsetObserver.isKeyboardInOverlayMode()).thenReturn(false);
        setRawImeInsets(0, 0);
        listener.onStart(overlayCloseAnim, bounds);
        listener.onProgress(createImeInsets(800, 0), List.of(overlayCloseAnim));
        assertResetContainerState();
        listener.onEnd(overlayCloseAnim);

        // 2. Omnibox detach + unsuppressSheet: container height stays 2000 -> 2000 across dismiss.
        setRawImeInsets(800, 0);
        assertIgnoredIme(listener, 0, 800, 0, /* layoutHeightPx= */ 0, bounds);

        // 3. 3-button-nav Omnibox exit: container shrinks (2000 -> 1900) as navBar inset restores
        // while targetIme == 0 (wrong direction for IME close): must not translate container.
        setRawImeInsets(800, 100);
        assertIgnoredIme(listener, 0, 400, 100, /* layoutHeightPx= */ 1900, bounds);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_ResizeAndDestroyResetContainer() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(800);
        sheet.showContent(buildResizeImeContent());

        // Width, top-position (no margin change), and screen-height changes reset active IME.
        assertResetsActiveIme(sheet, listener, () -> layoutContainerOnly(900, 1200));
        assertResetsActiveIme(
                sheet, listener, () -> mSheetContainer.layout(0, 50, CONTAINER_WIDTH, 1250));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertResetsActiveIme(sheet, listener, () -> layoutOuterRoot(CONTAINER_WIDTH, 1800));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        // Swapping content (non-null or null) resets transition and restores ancestor clipping.
        assertResetsActiveIme(sheet, listener, () -> sheet.showContent(buildResizeImeContent()));
        assertResetsActiveIme(sheet, listener, () -> sheet.showContent(null));
        assertNull(sheet.getView().getParent());

        // Non-animated state change (FULL -> PEEK) mid-IME resets active transition.
        sheet.showContent(buildResizeImeContent());
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertResetsActiveIme(
                sheet, listener, () -> sheet.setSheetState(SheetState.PEEK, /* animate= */ false));
        assertEquals(SheetState.PEEK, sheet.getSheetState());

        // SheetState.HIDDEN resets active IME transitions and rejects new starts while hidden.
        assertResetsActiveIme(
                sheet,
                listener,
                () -> sheet.setSheetState(SheetState.HIDDEN, /* animate= */ false));
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertIgnoredIme(listener, 800, 400, 0, 1200, bounds);

        // SheetState.SCROLLING (animated hide / drag) resets active IME and rejects new starts.
        assertResetsActiveIme(
                sheet, listener, () -> sheet.setSheetState(SheetState.HIDDEN, /* animate= */ true));
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        sheet.endAnimationsForTesting();

        setRawImeInsets(0, 0);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        sheet.setSheetState(SheetState.HIDDEN, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertIgnoredIme(listener, 800, 400, 0, 1200, bounds);
        sheet.endAnimationsForTesting();
        sheet.showContent(buildResizeImeContent());

        // Bottom-margin change mid-IME open, or margin shrink mid-IME close, resets active state.
        assertResetsActiveIme(sheet, listener, () -> sheet.setBottomMargin(40));
        layoutContainerOnly(CONTAINER_WIDTH, 1200);
        WindowInsetsAnimationCompat shrinkMarginCloseAnim =
                startImeTransition(listener, 0, 0, CONTAINER_HEIGHT, bounds);
        assertImeProgress(listener, shrinkMarginCloseAnim, 400, 0, -294f);
        sheet.setBottomMargin(0);
        assertResetContainerState();

        // Top-margin change resets active and staged transitions.
        assertResetsActiveIme(sheet, listener, () -> sheet.onTopInsetChanged(50));
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        WindowInsetsAnimationCompat topMarginAnim = createImeAnimation();
        listener.onPrepare(topMarginAnim);
        sheet.onAppHeaderHeightChanged(100);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT - 50);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        listener.onStart(topMarginAnim, bounds);
        listener.onProgress(createImeInsets(400, 0), List.of(topMarginAnim));
        assertResetContainerState();
        sheet.onTopInsetChanged(0);
        sheet.onAppHeaderHeightChanged(0);

        // Overlapping rejected IME onStart clears the previously active IME animation.
        assertResetsActiveIme(
                sheet,
                listener,
                () -> {
                    WindowInsetsAnimationCompat rejectedAnim = createImeAnimation();
                    listener.onPrepare(rejectedAnim);
                    listener.onStart(rejectedAnim, imeBounds(0));
                });

        // destroy() resets active translation and ancestor clipping.
        assertResetsActiveIme(sheet, listener, sheet::destroy);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_DesktopPopupPreservesUnclipping() {
        BottomSheetCoordinator sheet =
                buildCoordinator(true, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        ViewGroup contentRoot = mActivity.findViewById(android.R.id.content);
        contentRoot.setClipToPadding(false);

        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(0, 0));
        sheet.showContent(buildResizeImeContent());
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertClipState(false, false, false);

        WindowInsetsAnimationCompat openAnim =
                startImeTransition(listener, 800, 0, 1200, imeBounds(800));
        assertContainerTranslationY(556.8f);
        assertImeProgress(listener, openAnim, 400, 0, 278.4f);
        assertClipState(false, false, false);

        listener.onEnd(openAnim);
        assertContainerTranslationY(0f);
        assertClipState(false, false, false);

        sheet.showContent(null);
        assertClipState(true, true, true);
        assertFalse(contentRoot.getClipToPadding());
        assertResetContainerState();
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_EdgeToEdgeWithBottomChinMargin() {
        mE2eBottomInsetDp = 24;
        BottomSheetCoordinator sheet = buildCoordinator(false, false, CONTAINER_WIDTH, 1848);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        assertImeMarginTransitionCycle(
                sheet,
                listener,
                /* closedMarginPx= */ 72,
                /* closedLayoutHeightPx= */ 1848,
                /* restingBottomPx= */ 72,
                /* closedHalfTranslationY= */ 532.8f,
                /* delayedInitialTranslationY= */ 482.4f);

        // Constant-height PEEK tracks keyboard 1:1 (+918 -> +490 -> 0 / -918 -> -428 -> 0).
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(990);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        WindowInsetsAnimationCompat peekOpenAnim =
                startImeTransitionWithMargin(sheet, listener, 0, 990, 72, 858, bounds);
        assertContainerTranslationY(918f);
        assertImeProgress(listener, peekOpenAnim, 500, 72, 490f);
        assertImeProgress(listener, peekOpenAnim, 990, 72, 0f);
        listener.onEnd(peekOpenAnim);

        WindowInsetsAnimationCompat peekCloseAnim =
                startImeTransitionWithMargin(sheet, listener, 72, 0, 72, 1848, bounds);
        assertContainerTranslationY(-918f);
        assertImeProgress(listener, peekCloseAnim, 500, 72, -428f);
        assertImeProgress(listener, peekCloseAnim, 72, 72, 0f);
        listener.onEnd(peekCloseAnim);
        assertResetContainerState();
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_EdgeToEdgeWithBottomToolbarAndChin() {
        mE2eBottomInsetDp = 24;
        BottomSheetCoordinator sheet = buildCoordinator(false, false, CONTAINER_WIDTH, 1848);
        assertImeMarginTransitionCycle(
                sheet,
                captureInsetsAnimationListener(),
                /* closedMarginPx= */ 240,
                /* closedLayoutHeightPx= */ 1848,
                /* restingBottomPx= */ 240,
                /* closedHalfTranslationY= */ 482.4f,
                /* delayedInitialTranslationY= */ 482.4f);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_NonEdgeToEdgeWithBottomToolbar() {
        mE2eBottomInsetDp = 0;
        BottomSheetCoordinator sheet = buildCoordinator(false, false, CONTAINER_WIDTH, 1848);
        assertImeMarginTransitionCycle(
                sheet,
                captureInsetsAnimationListener(),
                /* closedMarginPx= */ 168,
                /* closedLayoutHeightPx= */ 1776,
                /* restingBottomPx= */ 240,
                /* closedHalfTranslationY= */ 482.4f,
                /* delayedInitialTranslationY= */ 532.8f);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_NonZeroResizeAndInterruptedReversal() {
        mE2eBottomInsetDp = 24;
        BottomSheetCoordinator sheet = buildCoordinator(false, false, CONTAINER_WIDTH, 1920);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();

        TestSheetContent content = buildResizeImeContent();
        content.mPeekHeight = 200;
        setRawImeInsets(600, 72);
        sheet.showContent(content);
        sheet.onTopInsetChanged(72);
        layoutContainerOnly(CONTAINER_WIDTH, 1320);
        assertEquals(72, mSheetContainer.getTop());
        assertEquals(1248, mSheetContainer.getHeight());
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);

        // 1. Non-zero IME resize (600 <-> 900) tracks 1:1 for constant-height PEEK sheet.
        WindowInsetsAnimationCompat.BoundsCompat resizeBounds = imeBounds(600, 900);
        WindowInsetsAnimationCompat growAnim =
                startImeTransition(listener, 900, 72, 1020, resizeBounds);
        assertEquals(948, mSheetContainer.getHeight());
        assertContainerTranslationY(300f);
        assertImeProgress(listener, growAnim, 750, 72, 150f);
        assertImeProgress(listener, growAnim, 900, 72, 0f);
        listener.onEnd(growAnim);
        assertResetContainerState();

        WindowInsetsAnimationCompat shrinkAnim =
                startImeTransition(listener, 600, 72, 1320, resizeBounds);
        assertEquals(1248, mSheetContainer.getHeight());
        assertContainerTranslationY(-300f);
        assertImeProgress(listener, shrinkAnim, 750, 72, -150f);
        assertImeProgress(listener, shrinkAnim, 600, 72, 0f);
        listener.onEnd(shrinkAnim);
        assertResetContainerState();

        // 2. Interrupted open -> close reversal mid-animation keeps exact top continuity (no snap).
        setRawImeInsets(0, 72);
        sheet.setBottomMargin(72);
        layoutContainerOnly(CONTAINER_WIDTH, 1920);
        assertEquals(72, mSheetContainer.getTop());
        assertEquals(1776, mSheetContainer.getHeight());
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);

        WindowInsetsAnimationCompat.BoundsCompat openCloseBounds = imeBounds(990);
        WindowInsetsAnimationCompat openAnim =
                startImeTransitionWithMargin(sheet, listener, 0, 990, 72, 930, openCloseBounds);
        assertEquals(858, mSheetContainer.getHeight());
        assertContainerTranslationY(532.8f);
        assertImeProgress(listener, openAnim, 531, 72, 266.4f);
        float topBeforeReversal = 338.4f;
        assertVisualSheetTop(sheet, topBeforeReversal);

        // Close interrupts open mid-flight at currentIme = 531 before openAnim.onEnd() fires.
        WindowInsetsAnimationCompat closeAnim =
                startImeTransitionWithMargin(sheet, listener, 72, 0, 72, 1920, openCloseBounds);
        assertEquals(1776, mSheetContainer.getHeight());
        assertContainerTranslationY(-266.4f);
        assertVisualSheetTop(sheet, topBeforeReversal);

        // Stale onEnd for the superseded openAnim must not clear closeAnim.
        listener.onEnd(openAnim);
        assertFalse(mOuterRoot.getClipChildren());
        assertImeProgress(listener, closeAnim, 531, 72, -266.4f);
        assertImeProgress(listener, closeAnim, 301, 72, -266.4f * ((301f - 72f) / (531f - 72f)));
        assertImeProgress(listener, closeAnim, 72, 72, 0f);
        listener.onEnd(closeAnim);
        assertResetContainerState();
    }

    @Test
    @Config(qualifiers = "mdpi")
    @DisableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_SMOOTH_KEYBOARD_TRANSITION)
    public void testImeTransition_FlagDisabled_PreservesBaseline() {
        BottomSheetCoordinator sheet =
                buildCoordinator(false, false, CONTAINER_WIDTH, CONTAINER_HEIGHT);
        InsetObserver.WindowInsetsAnimationListener listener = captureInsetsAnimationListener();
        sheet.showContent(buildResizeImeContent());
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        View contentContainer = sheet.getView().findViewById(R.id.bottom_sheet_content);

        mOuterRoot.setClipChildren(true);
        mSheetContainer.setTranslationY(12f);
        WindowInsetsAnimationCompat openAnim =
                startImeTransition(listener, 800, 0, 1200, imeBounds(800));
        assertEquals(1200, sheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(840, contentContainer.getLayoutParams().height);

        // Progress falls back directly to onInsetChanged() when the feature is disabled.
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(createImeInsets(1400, 0));
        listener.onProgress(createImeInsets(1400, 0), List.of(openAnim));
        assertEquals(600, sheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(600, contentContainer.getLayoutParams().height);
        assertEquals(360f, sheet.getView().getTranslationY(), MathUtils.EPSILON);
        listener.onEnd(openAnim);

        assertContainerTranslationY(12f);
        assertTrue(mOuterRoot.getClipChildren());
        verify(mInsetObserver, never()).isKeyboardInOverlayMode();
    }

    @Test
    public void testSetBottomMargin_DeduplicatesContainerLayoutRequests() {
        mController.runSheetInitializerForTesting();
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        TestSheetContent content = new TestSheetContent(mActivity);
        content.mPeekHeight = 100;
        content.mHasCustomScrimLifecycle = true;
        assertTrue(mController.requestShowContent(content, /* animate= */ false));
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);

        mController.setBottomControlsOffset(0);
        assertFalse(mSheetContainer.isLayoutRequested());
        assertFalse(mController.getBottomSheetForTesting().getView().isLayoutRequested());

        mController.setBottomControlsOffset(40);
        assertTrue(mSheetContainer.isLayoutRequested());
        layoutOuterRoot(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        assertFalse(mSheetContainer.isLayoutRequested());

        // Repeated identical margin updates do not dirty mSheetContainer.
        mController.getBottomSheetForTesting().setBottomMargin(40);
        assertFalse(mSheetContainer.isLayoutRequested());
        assertFalse(mController.getBottomSheetForTesting().getView().isLayoutRequested());
    }

    private static WindowInsetsAnimationCompat createImeAnimation() {
        return new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 200);
    }

    private static WindowInsetsAnimationCompat.BoundsCompat imeBounds(int upperBottomPx) {
        return imeBounds(0, upperBottomPx);
    }

    private static WindowInsetsAnimationCompat.BoundsCompat imeBounds(
            int lowerBottomPx, int upperBottomPx) {
        return new WindowInsetsAnimationCompat.BoundsCompat(
                Insets.of(0, 0, 0, lowerBottomPx), Insets.of(0, 0, 0, upperBottomPx));
    }

    private void setRawImeInsets(int imeBottomPx, int navBarBottomPx) {
        when(mInsetObserver.getLastRawWindowInsets())
                .thenReturn(createImeInsets(imeBottomPx, navBarBottomPx));
        mKeyboardInsetSupplier.set(imeBottomPx);
    }

    private WindowInsetsAnimationCompat startImeTransition(
            InsetObserver.WindowInsetsAnimationListener listener,
            int targetImePx,
            int navBarBottomPx,
            int layoutHeightPx,
            WindowInsetsAnimationCompat.BoundsCompat bounds) {
        WindowInsetsAnimationCompat anim = createImeAnimation();
        listener.onPrepare(anim);
        setRawImeInsets(targetImePx, navBarBottomPx);
        if (layoutHeightPx > 0) {
            layoutContainerOnly(CONTAINER_WIDTH, layoutHeightPx);
        }
        listener.onStart(anim, bounds);
        return anim;
    }

    private WindowInsetsAnimationCompat startImeTransitionWithMargin(
            BottomSheetCoordinator sheet,
            InsetObserver.WindowInsetsAnimationListener listener,
            int bottomMarginPx,
            int targetImePx,
            int navBarBottomPx,
            int layoutHeightPx,
            WindowInsetsAnimationCompat.BoundsCompat bounds) {
        WindowInsetsAnimationCompat anim = createImeAnimation();
        listener.onPrepare(anim);
        sheet.setBottomMargin(bottomMarginPx);
        setRawImeInsets(targetImePx, navBarBottomPx);
        layoutContainerOnly(CONTAINER_WIDTH, layoutHeightPx);
        listener.onStart(anim, bounds);
        return anim;
    }

    private void assertContainerTranslationY(float expectedPx) {
        assertEquals(expectedPx, mSheetContainer.getTranslationY(), MathUtils.EPSILON);
    }

    private void assertVisualSheetTop(BottomSheetCoordinator sheet, float expectedTopPx) {
        assertEquals(
                expectedTopPx,
                mSheetContainer.getTop()
                        + mSheetContainer.getTranslationY()
                        + sheet.getView().getTranslationY(),
                MathUtils.EPSILON);
    }

    private void assertImeProgress(
            InsetObserver.WindowInsetsAnimationListener listener,
            WindowInsetsAnimationCompat anim,
            int imeBottomPx,
            int navBarBottomPx,
            float expectedTranslationY) {
        listener.onProgress(createImeInsets(imeBottomPx, navBarBottomPx), List.of(anim));
        assertContainerTranslationY(expectedTranslationY);
    }

    private void assertIgnoredIme(
            InsetObserver.WindowInsetsAnimationListener listener,
            int targetImePx,
            int progressImePx,
            int navBarPx,
            int layoutHeightPx,
            WindowInsetsAnimationCompat.BoundsCompat bounds) {
        WindowInsetsAnimationCompat anim =
                startImeTransition(listener, targetImePx, navBarPx, layoutHeightPx, bounds);
        listener.onProgress(createImeInsets(progressImePx, navBarPx), List.of(anim));
        assertResetContainerState();
        listener.onEnd(anim);
    }

    private void assertClipState(
            boolean containerClipToPadding, boolean outerClipChildren, boolean outerClipToPadding) {
        assertFalse(mSheetContainer.getClipChildren());
        assertEquals(containerClipToPadding, mSheetContainer.getClipToPadding());
        assertEquals(outerClipChildren, mOuterRoot.getClipChildren());
        assertEquals(outerClipToPadding, mOuterRoot.getClipToPadding());
    }

    private void assertImeMarginTransitionCycle(
            BottomSheetCoordinator sheet,
            InsetObserver.WindowInsetsAnimationListener listener,
            int closedMarginPx,
            int closedLayoutHeightPx,
            int restingBottomPx,
            float closedHalfTranslationY,
            float delayedInitialTranslationY) {
        int nav = 72;
        int mid = (990 + restingBottomPx) / 2;
        float step900 =
                -closedHalfTranslationY * ((900f - restingBottomPx) / (990 - restingBottomPx));
        WindowInsetsAnimationCompat.BoundsCompat bounds = imeBounds(990);

        TestSheetContent content = buildResizeImeContent();
        content.mPeekHeight = 200;
        setRawImeInsets(0, nav);
        sheet.showContent(content);
        sheet.setBottomMargin(closedMarginPx);
        layoutContainerOnly(CONTAINER_WIDTH, closedLayoutHeightPx);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(closedLayoutHeightPx - closedMarginPx, mSheetContainer.getHeight());
        assertEquals(closedHalfTranslationY, sheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Open HALF -> FULL: bottom margin clears before onStart.
        WindowInsetsAnimationCompat open =
                startImeTransitionWithMargin(sheet, listener, 0, 990, nav, 858, bounds);
        assertEquals(858, mSheetContainer.getHeight());
        assertContainerTranslationY(closedHalfTranslationY);
        assertImeProgress(listener, open, 0, nav, closedHalfTranslationY);
        assertImeProgress(listener, open, restingBottomPx, nav, closedHalfTranslationY);
        assertImeProgress(listener, open, mid, nav, closedHalfTranslationY * 0.5f);
        assertImeProgress(listener, open, 990, nav, 0f);
        listener.onEnd(open);
        assertResetContainerState();

        // Sync close FULL -> HALF: margin restores before onStart.
        WindowInsetsAnimationCompat close =
                startImeTransitionWithMargin(
                        sheet, listener, closedMarginPx, 0, nav, closedLayoutHeightPx, bounds);
        assertEquals(closedLayoutHeightPx - closedMarginPx, mSheetContainer.getHeight());
        assertEquals(SheetState.HALF, sheet.getSheetState());
        assertContainerTranslationY(-closedHalfTranslationY);
        assertVisualSheetTop(sheet, 0f);
        assertImeProgress(listener, close, 900, nav, step900);
        assertCloseTailAndEnd(listener, close, restingBottomPx, mid, nav, closedHalfTranslationY);

        // Delayed close: margin restores after onStart (renderer offset lag).
        listener.onEnd(startImeTransitionWithMargin(sheet, listener, 0, 990, nav, 858, bounds));
        WindowInsetsAnimationCompat delayed =
                startImeTransition(listener, 0, nav, closedLayoutHeightPx, bounds);
        assertEquals(closedLayoutHeightPx, mSheetContainer.getHeight());
        assertContainerTranslationY(-delayedInitialTranslationY);
        assertImeProgress(
                listener, delayed, 900, nav, -delayedInitialTranslationY * ((900f - nav) / 918f));
        assertFalse(mOuterRoot.getClipChildren());

        sheet.setBottomMargin(closedMarginPx);
        layoutContainerOnly(CONTAINER_WIDTH, closedLayoutHeightPx);
        assertEquals(closedLayoutHeightPx - closedMarginPx, mSheetContainer.getHeight());
        assertFalse(mOuterRoot.getClipChildren());
        assertContainerTranslationY(step900);
        assertCloseTailAndEnd(listener, delayed, restingBottomPx, mid, nav, closedHalfTranslationY);
    }

    private void assertCloseTailAndEnd(
            InsetObserver.WindowInsetsAnimationListener listener,
            WindowInsetsAnimationCompat anim,
            int restingBottomPx,
            int midImePx,
            int navBarPx,
            float closedHalfY) {
        assertImeProgress(listener, anim, midImePx, navBarPx, -closedHalfY * 0.5f);
        assertImeProgress(listener, anim, restingBottomPx, navBarPx, 0f);
        assertImeProgress(listener, anim, restingBottomPx / 2, navBarPx, 0f);
        assertImeProgress(listener, anim, 0, navBarPx, 0f);
        listener.onEnd(anim);
        assertResetContainerState();
    }

    private void assertResetsActiveIme(
            BottomSheetCoordinator sheet,
            InsetObserver.WindowInsetsAnimationListener listener,
            Runnable trigger) {
        startActiveImeOpen(sheet, listener);
        trigger.run();
        assertResetContainerState();
    }

    private void startActiveImeOpen(
            BottomSheetCoordinator sheet, InsetObserver.WindowInsetsAnimationListener listener) {
        setRawImeInsets(0, 0);
        layoutContainerOnly(CONTAINER_WIDTH, CONTAINER_HEIGHT);
        mOuterRoot.setClipChildren(true);
        mOuterRoot.setClipToPadding(true);
        sheet.setSheetState(SheetState.HALF, /* animate= */ false);

        WindowInsetsAnimationCompat openAnim =
                startImeTransition(listener, 800, 0, 1200, imeBounds(800));
        assertContainerTranslationY(600f);
        assertImeProgress(listener, openAnim, 400, 0, 300f);
        assertFalse(mOuterRoot.getClipChildren());
    }

    private void assertResetContainerState() {
        assertContainerTranslationY(0f);
        assertTrue(mOuterRoot.getClipChildren());
        assertTrue(mOuterRoot.getClipToPadding());
    }

    private TestSheetContent buildResizeImeContent() {
        TestSheetContent content = new TestSheetContent(mActivity);
        content.mFullRatio = HeightMode.RESIZE_CONTENT;
        content.mHalfRatio = 0.7f;
        content.mPeekHeight = HeightMode.DEFAULT;
        return content;
    }

    private InsetObserver.WindowInsetsAnimationListener captureInsetsAnimationListener() {
        ArgumentCaptor<InsetObserver.WindowInsetsAnimationListener> captor =
                ArgumentCaptor.forClass(InsetObserver.WindowInsetsAnimationListener.class);
        verify(mInsetObserver).addWindowInsetsAnimationListener(captor.capture());
        return captor.getValue();
    }

    private static WindowInsetsCompat createImeInsets(int imeHeightPx, int navBarBottomPx) {
        return createImeInsets(imeHeightPx, navBarBottomPx, /* statusBarTopPx= */ 0);
    }

    private static WindowInsetsCompat createImeInsets(
            int imeHeightPx, int navBarBottomPx, int statusBarTopPx) {
        return new WindowInsetsCompat.Builder()
                .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, imeHeightPx))
                .setInsets(
                        WindowInsetsCompat.Type.navigationBars(),
                        Insets.of(0, 0, 0, navBarBottomPx))
                .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, statusBarTopPx, 0, 0))
                .build();
    }

    private int getContainerTopInDecor() {
        int[] containerLoc = new int[2];
        int[] decorLoc = new int[2];
        mSheetContainer.getLocationInWindow(containerLoc);
        mActivity.getWindow().getDecorView().getLocationInWindow(decorLoc);
        return containerLoc[1] - decorLoc[1];
    }

    private void layoutOuterRoot(int width, int height) {
        mActivity.getWindow().getDecorView().layout(0, 0, width, height);
        layoutContainerOnly(width, height);
    }

    private void layoutContainerOnly(int width, int height) {
        ViewUtils.requestLayout(mSheetContainer, "BottomSheetLayoutTest");
        mOuterRoot.measure(
                MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
        mOuterRoot.layout(0, 0, width, height);
    }

    private BottomSheetCoordinator buildCoordinator(
            boolean isLargeFormFactor, boolean alwaysFullWidth, int width, int height) {
        for (BottomSheetCoordinator coordinator : mCoordinatorsToDestroy) {
            coordinator.destroy();
        }
        mCoordinatorsToDestroy.clear();
        MarginLayoutParams params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        params.topMargin = 0;
        params.bottomMargin = 0;
        mSheetContainer.setLayoutParams(params);
        mSheetContainer.removeAllViews();

        int layoutId = isLargeFormFactor ? R.layout.bottom_sheet_desktop : R.layout.bottom_sheet;
        BottomSheetView view =
                (BottomSheetView)
                        LayoutInflater.from(mActivity).inflate(layoutId, /* root= */ null);
        mSheetContainer.addView(view);
        layoutOuterRoot(width, height);

        BottomSheetCoordinator sheet = new BottomSheetCoordinator(view);
        sheet.init(
                mActivity.getWindow(),
                mKeyboardDelegate,
                alwaysFullWidth,
                () -> mE2eBottomInsetDp,
                /* appHeaderHeight= */ 0,
                /* bottomMargin= */ 0,
                mInsetObserver,
                isLargeFormFactor);
        mCoordinatorsToDestroy.add(sheet);
        return sheet;
    }

    /** Configurable {@link BottomSheetContent} backed by a real {@link View}. */
    private static class TestSheetContent implements BottomSheetContent {
        private View mContentView;
        private @Nullable View mToolbarView;
        int mPriority = ContentPriority.HIGH;
        int mPeekHeight = HeightMode.DISABLED;
        float mHalfRatio = 0.5f;
        float mFullRatio = MAX_HEIGHT_RATIO;
        float mMaxResizeContentHeightRatio = MAX_HEIGHT_RATIO;
        boolean mCoversBottomControls;
        boolean mHasCustomScrimLifecycle;
        boolean mSupportsLargeFormFactor = true;
        boolean mSwipeToDismissEnabled = true;
        boolean mShowHandlebar;
        boolean mHideOnScroll;
        int mDestroyCount;
        final SettableNonNullObservableSupplier<Boolean> mBackPressStateChangedSupplier =
                ObservableSuppliers.createNonNull(false);

        TestSheetContent(Activity activity) {
            mContentView = new FrameLayout(activity);
        }

        void setContentView(View contentView) {
            mContentView = contentView;
        }

        void setToolbarView(@Nullable View toolbarView) {
            mToolbarView = toolbarView;
        }

        @Override
        public View getContentView() {
            return mContentView;
        }

        @Override
        public @Nullable View getToolbarView() {
            return mToolbarView;
        }

        @Override
        public int getVerticalScrollOffset() {
            return 0;
        }

        @Override
        public void destroy() {
            mDestroyCount++;
        }

        @Override
        public BottomSheetType getSheetType() {
            return new BottomSheetType.Builder()
                    .setModal(!mHasCustomScrimLifecycle)
                    .setUserInitiated(mPriority == ContentPriority.HIGH)
                    .setSuppressible(mPriority == ContentPriority.LOW)
                    .build();
        }

        @Override
        public int getPriority() {
            return mPriority;
        }

        @Override
        public boolean swipeToDismissEnabled() {
            return mSwipeToDismissEnabled;
        }

        @Override
        public int getPeekHeight() {
            return mPeekHeight;
        }

        @Override
        public float getHalfHeightRatio() {
            return mHalfRatio;
        }

        @Override
        public float getFullHeightRatio() {
            return mFullRatio;
        }

        @Override
        public float getMaxResizeContentHeightRatio() {
            return mMaxResizeContentHeightRatio;
        }

        @Override
        public boolean coversBottomControls() {
            return mCoversBottomControls;
        }

        @Override
        public boolean hasCustomScrimLifecycle() {
            return mHasCustomScrimLifecycle;
        }

        @Override
        public boolean supportsLargeFormFactor() {
            return mSupportsLargeFormFactor;
        }

        @Override
        public boolean showHandlebar() {
            return mShowHandlebar;
        }

        @Override
        public boolean hideOnScroll() {
            return mHideOnScroll;
        }

        @Override
        public NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
            return mBackPressStateChangedSupplier;
        }

        @Override
        public int getSheetHalfHeightAccessibilityStringId() {
            return android.R.string.ok;
        }

        @Override
        public int getSheetFullHeightAccessibilityStringId() {
            return android.R.string.ok;
        }

        @Override
        public int getSheetClosedAccessibilityStringId() {
            return android.R.string.copy;
        }

        @Override
        public int getSheetHiddenAccessibilityStringId() {
            return android.R.string.cancel;
        }
    }

    /**
     * Width-responsive content view that simulates multi-line text reflow when measured at narrower
     * widths vs wider widths.
     */
    private static class ReflowContentView extends View {
        private final int mNarrowWidthCutoff;
        int mNarrowBaseHeight = 320;
        private static final int WIDE_BASE_HEIGHT = 200;
        int mExtraHeight;
        int mLastMeasuredWidth;
        int mLastMaxHeightSpec;
        int mMeasureCount;

        ReflowContentView(Activity activity, int narrowWidthCutoff) {
            super(activity);
            mNarrowWidthCutoff = narrowWidthCutoff;
        }

        void updateExtraHeightAndRelayout(int extraHeight, int layoutWidth, int layoutHeight) {
            mExtraHeight = extraHeight;
            ViewUtils.requestLayout(this, "BottomSheetLayoutTest");
            layout(0, 0, layoutWidth, layoutHeight);
            ViewUtils.requestLayout(this, "BottomSheetLayoutTest");
        }

        void setNarrowBaseHeight(int narrowBaseHeight) {
            mNarrowBaseHeight = narrowBaseHeight;
            ViewUtils.requestLayout(this, "BottomSheetLayoutTest");
        }

        @Override
        protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
            mMeasureCount++;
            int width = MeasureSpec.getSize(widthMeasureSpec);
            mLastMeasuredWidth = width;
            mLastMaxHeightSpec = MeasureSpec.getSize(heightMeasureSpec);
            int baseHeight = width <= mNarrowWidthCutoff ? mNarrowBaseHeight : WIDE_BASE_HEIGHT;
            int desiredHeight = baseHeight + mExtraHeight;
            setMeasuredDimension(width, View.resolveSize(desiredHeight, heightMeasureSpec));
        }
    }
}
