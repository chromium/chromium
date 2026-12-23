// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Robolectric.buildActivity;

import static org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.MAX_HEIGHT_RATIO;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Rect;
import android.view.InputDevice;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.MathUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.HeightMode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.ShadowLayerView;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.SheetLayoutMode;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.util.ColorUtils;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link BottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BottomSheetCoordinatorUnitTest {
    private static final int APP_HEADER_HEIGHT = 42;
    private static final int SHEET_CONTAINER_HEIGHT = 200;
    private static final int SHEET_CONTAINER_WIDTH = 1080;
    private static final int SHEET_PEEK_HEIGHT = 60;
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private @Mock BottomSheetContent mSheetContent;
    private @Mock InsetObserver mInsetObserver;
    private @Mock KeyboardVisibilityDelegate mKeyboardDelegate;
    private @Mock BottomSheetObserver mBottomSheetObserver;
    private @Mock Callback<Throwable> mExceptionReporter;

    private @Captor ArgumentCaptor<InsetObserver.WindowInsetsAnimationListener>
            mInsetsAnimationListenerCaptor;

    private SettableNonNullObservableSupplier<Integer> mKeyboardInsetSupplier;
    private BottomSheetCoordinator mBottomSheet;
    private ViewGroup mSheetContainer;
    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        FrameLayout sheetContainerParent = new FrameLayout(mActivity);
        mSheetContainer = new FrameLayout(mActivity);
        mSheetContainer.setLayoutParams(
                new MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, SHEET_CONTAINER_HEIGHT));
        sheetContainerParent.addView(mSheetContainer);

        mBottomSheet = inflateAndAttachSheet(/* isLargeFormFactor= */ false);

        // Measure and layout the container so it has a size.
        RobolectricUtil.measureAndLayout(
                mSheetContainer, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        // Stub the mocks before they are installed, so that init() observes them fully configured.
        mKeyboardInsetSupplier = ObservableSuppliers.createNonNull(0);
        doReturn(mKeyboardInsetSupplier).when(mInsetObserver).getSupplierForKeyboardInset();

        initSheet(mBottomSheet, /* isLargeFormFactor= */ false);

        when(mSheetContent.getMaxResizeContentHeightRatio()).thenReturn(MAX_HEIGHT_RATIO);
        doReturn(new BottomSheetType.Builder().build()).when(mSheetContent).getSheetType();
    }

    /**
     * Inflates the sheet layout matching {@code isLargeFormFactor} and attaches it as the sole
     * child of {@link #mSheetContainer}.
     *
     * <p>Callers that need to resize or lay out the container before {@link
     * BottomSheetCoordinator#init} runs should use this together with {@link #initSheet}; all other
     * callers should prefer {@link #buildSheet}.
     *
     * @param isLargeFormFactor Whether to inflate the desktop (large form factor) layout.
     * @return The inflated, not-yet-initialized sheet.
     */
    private BottomSheetCoordinator inflateAndAttachSheet(boolean isLargeFormFactor) {
        int layoutId = isLargeFormFactor ? R.layout.bottom_sheet_desktop : R.layout.bottom_sheet;
        BottomSheetView view =
                (BottomSheetView)
                        LayoutInflater.from(mActivity).inflate(layoutId, /* root= */ null);
        mSheetContainer.removeAllViews();
        mSheetContainer.addView(view);
        return new BottomSheetCoordinator(view);
    }

    /**
     * Runs {@link BottomSheetCoordinator#init} with the parameters shared by every test in this
     * class.
     */
    private void initSheet(BottomSheetCoordinator sheet, boolean isLargeFormFactor) {
        sheet.init(
                mActivity.getWindow(),
                /* keyboardDelegate= */ mKeyboardDelegate,
                /* alwaysFullWidth= */ false,
                /* edgeToEdgeBottomInsetSupplier= */ () -> 0,
                /* appHeaderHeight= */ 0,
                /* bottomMargin= */ 0,
                mInsetObserver,
                isLargeFormFactor);
    }

    /**
     * Builds a fully initialized sheet attached to {@link #mSheetContainer}.
     *
     * @param isLargeFormFactor Whether to build the desktop (large form factor) sheet.
     */
    private BottomSheetCoordinator buildSheet(boolean isLargeFormFactor) {
        BottomSheetCoordinator sheet = inflateAndAttachSheet(isLargeFormFactor);
        initSheet(sheet, isLargeFormFactor);
        return sheet;
    }

    /** Builds a sheet whose container has been laid out to the given height before init(). */
    private BottomSheetCoordinator buildSheetWithContainerHeight(
            boolean isLargeFormFactor, int height) {
        BottomSheetCoordinator sheet = inflateAndAttachSheet(isLargeFormFactor);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, height);
        initSheet(sheet, isLargeFormFactor);
        return sheet;
    }

    /**
     * Builds a sheet backed by the real inflated views whose container has been measured and laid
     * out to the given dimensions before {@link BottomSheetCoordinator#init} runs.
     */
    private BottomSheetCoordinator buildSheetWithRealViews(int initialWidth, int initialHeight) {
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ false);
        measureAndLayoutContainer(initialWidth, initialHeight);
        initSheet(sheet, /* isLargeFormFactor= */ false);
        return sheet;
    }

    private void measureAndLayoutContainer(int width, int height) {
        RobolectricUtil.measureAndLayout(mSheetContainer, width, height);
    }

    /**
     * Builds a mock sheet content with the given large form factor opt-in and height ratios.
     *
     * @param supportsLargeFormFactor Whether the content opts in to the desktop popup treatment.
     * @param halfRatio The half height ratio, or a {@link HeightMode} constant.
     * @param fullRatio The full height ratio, or a {@link HeightMode} constant.
     */
    private BottomSheetContent buildContent(
            boolean supportsLargeFormFactor, float halfRatio, float fullRatio) {
        BottomSheetContent content = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(content).getSheetType();
        doReturn(supportsLargeFormFactor).when(content).supportsLargeFormFactor();
        doReturn(halfRatio).when(content).getHalfHeightRatio();
        doReturn(fullRatio).when(content).getFullHeightRatio();
        doReturn(MAX_HEIGHT_RATIO).when(content).getMaxResizeContentHeightRatio();
        doReturn(HeightMode.DISABLED).when(content).getPeekHeight();
        doReturn(new View(mActivity)).when(content).getContentView();
        doReturn(android.R.string.ok).when(content).getSheetFullHeightAccessibilityStringId();
        doReturn(android.R.string.ok).when(content).getSheetHalfHeightAccessibilityStringId();
        doReturn(android.R.string.copy).when(content).getSheetClosedAccessibilityStringId();
        doReturn(android.R.string.copy).when(content).getSheetHiddenAccessibilityStringId();
        return content;
    }

    private void setupBottomSheetForKeyboardTest() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getMaxResizeContentHeightRatio()).thenReturn(MAX_HEIGHT_RATIO);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);

        View decorView = mActivity.getWindow().getDecorView();
        decorView.layout(0, 0, 1080, 1920);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT - 1);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
    }

    private void setupBottomSheetStrings(int openStringId, int closeStringId) {
        if (openStringId != 0) {
            doReturn(openStringId).when(mSheetContent).getSheetFullHeightAccessibilityStringId();
            doReturn(openStringId).when(mSheetContent).getSheetHalfHeightAccessibilityStringId();
        }
        if (closeStringId != 0) {
            doReturn(closeStringId).when(mSheetContent).getSheetHiddenAccessibilityStringId();
            doReturn(closeStringId).when(mSheetContent).getSheetClosedAccessibilityStringId();
        }
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testAppHeaderHeightChanged_SwitchToDesktopWindow() {
        // Simulate switching to desktop windowing mode.
        mBottomSheet.onAppHeaderHeightChanged(APP_HEADER_HEIGHT);
        MarginLayoutParams params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        assertEquals(
                "Sheet container's top margin should be updated to account for app header height.",
                APP_HEADER_HEIGHT,
                params.topMargin);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testAppHeaderHeightChanged_SwitchOutOfDesktopWindow() {
        // Sheet container in desktop window will use top margin = APP_HEADER_HEIGHT.
        MarginLayoutParams params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        params.topMargin = APP_HEADER_HEIGHT;
        mSheetContainer.setLayoutParams(params);

        // Simulate switching out of desktop windowing mode.
        mBottomSheet.onAppHeaderHeightChanged(0);

        params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        assertEquals("Sheet container's top margin should be reset.", 0, params.topMargin);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testAppHeaderHeightChanged_SameAsContainerTopMargin() {
        MarginLayoutParams params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        params.topMargin = APP_HEADER_HEIGHT;
        mSheetContainer.setLayoutParams(params);

        mBottomSheet.onAppHeaderHeightChanged(APP_HEADER_HEIGHT);

        assertEquals(
                "Sheet container's top margin should be unchanged.",
                APP_HEADER_HEIGHT,
                ((MarginLayoutParams) mSheetContainer.getLayoutParams()).topMargin);
    }

    @Test
    public void testTopInsetChanged() {
        mBottomSheet.onTopInsetChanged(64);
        MarginLayoutParams params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        assertEquals(
                "Sheet container's top margin should be updated to account for top inset.",
                64,
                params.topMargin);

        mBottomSheet.onTopInsetChanged(0);
        params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
        assertEquals("Sheet container's top margin should be reset.", 0, params.topMargin);
    }

    @Test
    public void testTopInsetAndAppHeaderHeightChanged_UsesMax() {
        mBottomSheet.onAppHeaderHeightChanged(40);
        mBottomSheet.onTopInsetChanged(64);
        assertEquals(64, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).topMargin);

        mBottomSheet.onAppHeaderHeightChanged(80);
        assertEquals(80, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).topMargin);

        mBottomSheet.onAppHeaderHeightChanged(0);
        assertEquals(64, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).topMargin);
    }

    @Test
    @Config(qualifiers = "night")
    public void testBackgroundColorAtFullHeightScrimmed_Dark() {
        doTestBackgroundColorFullHeightScrimmed(
                SemanticColorUtils.getColorSurfaceContainerHigh(mActivity));
    }

    @Test
    public void testBackgroundColorAtFullHeightScrimmed_Light() {
        doTestBackgroundColorFullHeightScrimmed(SemanticColorUtils.getColorSurface(mActivity));
    }

    private void doTestBackgroundColorFullHeightScrimmed(int expectedColor) {
        doReturn(HeightMode.DISABLED).when(mSheetContent).getPeekHeight();
        doReturn((float) HeightMode.DISABLED).when(mSheetContent).getHalfHeightRatio();
        doReturn(false).when(mSheetContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(true).build())
                .when(mSheetContent)
                .getSheetType();

        mBottomSheet.showContent(mSheetContent);
        assertEquals(
                "Scrimmed sheet bg color is wrong.",
                expectedColor,
                mBottomSheet.getSheetBackgroundColor());
    }

    @Test
    @Config(qualifiers = "night")
    public void testBackgroundColorAtFullHeightUnscrimmed_Dark() {
        showFullHeightUnscrimmedSheetAndVerifyBackgroundColor();
    }

    @Test
    public void testBackgroundColorAtFullHeightUnscrimmed_Light() {
        showFullHeightUnscrimmedSheetAndVerifyBackgroundColor();
    }

    private void showFullHeightUnscrimmedSheetAndVerifyBackgroundColor() {
        doReturn(HeightMode.DISABLED).when(mSheetContent).getPeekHeight();
        doReturn((float) HeightMode.DISABLED).when(mSheetContent).getHalfHeightRatio();
        doReturn(true).when(mSheetContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(false).build())
                .when(mSheetContent)
                .getSheetType();

        mBottomSheet.showContent(mSheetContent);
        assertEquals(
                "Unscrimmed sheet bg color is wrong.",
                SemanticColorUtils.getColorSurface(mActivity),
                mBottomSheet.getSheetBackgroundColor());
    }

    @Test
    public void testBackgroundColorAtPeekHeight_Light() {
        showSheetAtPeekHeightAndVerifyBackgroundColor();
    }

    @Test
    @Config(qualifiers = "night")
    public void testBackgroundColorAtPeekHeight_Dark() {
        showSheetAtPeekHeightAndVerifyBackgroundColor();
    }

    private void showSheetAtPeekHeightAndVerifyBackgroundColor() {
        doReturn(SHEET_PEEK_HEIGHT).when(mSheetContent).getPeekHeight();
        doReturn((float) HeightMode.DISABLED).when(mSheetContent).getHalfHeightRatio();

        mBottomSheet.showContent(mSheetContent);
        assertEquals(
                "PEEK state sheet bg color is wrong.",
                SemanticColorUtils.getColorSurface(mActivity),
                mBottomSheet.getSheetBackgroundColor());
    }

    @Test
    @Config(qualifiers = "night")
    public void testBackgroundColorTransitionInDark() {
        int offset = 130;
        int expectedColor =
                ColorUtils.overlayColor(
                        SemanticColorUtils.getColorSurface(mActivity),
                        SemanticColorUtils.getColorSurfaceContainerHigh(mActivity),
                        0.5f // fraction = (130 - 60) / (200 - 60) = 0.5
                        );
        showSheetThenScrollToHalfOffsetAndVerifyColor(offset, expectedColor);
    }

    @Test
    public void testBackgroundColorNoTransitionInLight() {
        // Sheet color does not transition in light mode.
        showSheetThenScrollToHalfOffsetAndVerifyColor(
                130, SemanticColorUtils.getColorSurface(mActivity));
    }

    private void showSheetThenScrollToHalfOffsetAndVerifyColor(int offset, int expectedColor) {
        doReturn(SHEET_PEEK_HEIGHT).when(mSheetContent).getPeekHeight();
        doReturn((float) HeightMode.DISABLED).when(mSheetContent).getHalfHeightRatio();

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetOffset(offset, false);

        assertEquals(
                "Half-height state sheet bg is different.",
                expectedColor,
                mBottomSheet.getSheetBackgroundColor());
    }

    @Test
    public void testBackgroundColorOverride() {
        final int overrideColor = Color.CYAN;
        doReturn(true).when(mSheetContent).hasSolidBackgroundColor();
        doReturn(overrideColor).when(mSheetContent).getSheetBackgroundColorOverride();

        mBottomSheet.showContent(mSheetContent);
        assertEquals(
                "Sheet bg color should be the override color.",
                overrideColor,
                mBottomSheet.getSheetBackgroundColor());
    }

    @Test
    public void testGetFullRatio_ResizeContent() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        mBottomSheet.showContent(mSheetContent);

        assertEquals(
                "Full ratio for RESIZE_CONTENT should be MAX_HEIGHT_RATIO.",
                MAX_HEIGHT_RATIO,
                mBottomSheet.getFullRatio(),
                0.0f);
    }

    @Test
    public void testGetFullRatio_ResizeContent_CustomMaxRatioCap() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getMaxResizeContentHeightRatio()).thenReturn(0.80f);
        mBottomSheet.showContent(mSheetContent);

        assertEquals(
                "Full ratio for RESIZE_CONTENT with custom max ratio cap should be 0.80f.",
                0.80f,
                mBottomSheet.getFullRatio(),
                0.0f);
    }

    @Test
    public void testSetSheetOffsetFromBottom_ResizeContent_CustomMaxRatioCap() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getMaxResizeContentHeightRatio()).thenReturn(0.80f);
        // Return 0.5 for half height to make the min height 100 (container height is 200).
        // Max full height is 0.80 * 200 = 160.
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        mBottomSheet.showContent(mSheetContent);

        mBottomSheet.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);

        mBottomSheet.setSheetOffsetFromBottom(120.0f, BottomSheetController.StateChangeReason.NONE);
        // Container height should be clamp(120, 100, 160) = 120.
        assertEquals(120, contentContainer.getLayoutParams().height);

        mBottomSheet.setSheetOffsetFromBottom(50.0f, BottomSheetController.StateChangeReason.NONE);
        // Container height should be clamp(50, 100, 160) = 100.
        assertEquals(100, contentContainer.getLayoutParams().height);

        mBottomSheet.setSheetOffsetFromBottom(180.0f, BottomSheetController.StateChangeReason.NONE);
        // Container height should be clamp(180, 100, 160) = 160.
        assertEquals(160, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testSetSheetState_Full_ResizeContent_CustomMaxRatioCap() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getMaxResizeContentHeightRatio()).thenReturn(0.80f);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        mBottomSheet.showContent(mSheetContent);

        mBottomSheet.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);

        mBottomSheet.setSheetState(SheetState.FULL, false);

        // Max sheet height is 200, so 0.80 * 200 = 160.
        assertEquals(160.0f, mBottomSheet.getCurrentOffsetPx(), 0.0f);
        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(160, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testGetFullRatio_ResizeContent_HalfStateDisabled() {
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        mBottomSheet.showContent(mSheetContent);

        assertEquals(
                "Full ratio for RESIZE_CONTENT with half state disabled should be 1.0f.",
                MAX_HEIGHT_RATIO,
                mBottomSheet.getFullRatio(),
                0.0f);
    }

    @Test
    public void testSetSheetOffsetFromBottom_ResizeContent() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        doReturn((float) HeightMode.RESIZE_CONTENT).when(mSheetContent).getFullHeightRatio();

        // Return 0.5 for half height to make the min height 100 (container height is 200)
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DEFAULT).when(mSheetContent).getPeekHeight();
        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        mBottomSheet.showContent(mSheetContent);

        mBottomSheet.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);

        mBottomSheet.setSheetOffsetFromBottom(150.0f, BottomSheetController.StateChangeReason.NONE);
        // Container height should be max(100, 150) = 150.
        assertEquals(150, contentContainer.getLayoutParams().height);

        mBottomSheet.setSheetOffsetFromBottom(50.0f, BottomSheetController.StateChangeReason.NONE);
        // Container height should be max(100, 50) = 100.
        assertEquals(100, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testSetSheetOffsetFromBottom_ResizeContent_ClearsPaddingBottom() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);
        // Trigger layout while content is not yet RESIZE_CONTENT so the non-resizing branch sets
        // bottom padding from the viewport/edge-to-edge inset.
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT - 1);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(24, contentContainer.getPaddingBottom());

        doReturn((float) HeightMode.RESIZE_CONTENT).when(mSheetContent).getFullHeightRatio();
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DEFAULT).when(mSheetContent).getPeekHeight();
        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        mBottomSheet.showContent(mSheetContent);

        mBottomSheet.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);
        mBottomSheet.setSheetOffsetFromBottom(150.0f, BottomSheetController.StateChangeReason.NONE);

        assertEquals(150, contentContainer.getLayoutParams().height);
        assertEquals(
                "Padding bottom must be cleared in RESIZE_CONTENT mode so content is not clipped"
                        + " past the HALF state.",
                0,
                contentContainer.getPaddingBottom());
    }

    @Test
    public void testOnSheetContentChanged_ResizeContentRestore() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);

        doReturn((float) HeightMode.RESIZE_CONTENT).when(mSheetContent).getFullHeightRatio();
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DEFAULT).when(mSheetContent).getPeekHeight();
        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        mBottomSheet.showContent(mSheetContent);

        mBottomSheet.getVisibleViewportRectForTesting().set(0, 0, 1080, 1920);

        mBottomSheet.setSheetOffsetFromBottom(150.0f, BottomSheetController.StateChangeReason.NONE);
        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(150, contentContainer.getLayoutParams().height);

        // Hide content (which means content == null in onSheetContentChanged)
        mBottomSheet.showContent(null);
        // The container's layout params height should be restored to MATCH_PARENT
        assertEquals(
                ViewGroup.LayoutParams.MATCH_PARENT, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testBackgroundColorOverride_Transparent() {
        doReturn(true).when(mSheetContent).hasSolidBackgroundColor();
        doReturn(Color.TRANSPARENT).when(mSheetContent).getSheetBackgroundColorOverride();

        mBottomSheet.showContent(mSheetContent);

        assertEquals(
                "Sheet bg color should be the override color.",
                SemanticColorUtils.getColorSurface(mActivity),
                mBottomSheet.getSheetBackgroundColor());
    }

    @Test
    public void testKeyboardCurtainColor_BackgroundColorOverride() {
        final int overrideColor = Color.CYAN;
        doReturn(true).when(mSheetContent).hasSolidBackgroundColor();
        doReturn(overrideColor).when(mSheetContent).getSheetBackgroundColorOverride();

        mBottomSheet.showContent(mSheetContent);

        View curtain = mBottomSheet.getView().findViewById(R.id.keyboard_curtain);
        assertEquals(
                "Keyboard curtain bg color should be the override color.",
                ColorStateList.valueOf(overrideColor),
                curtain.getBackgroundTintList());
    }

    @Test
    public void testBackgroundGlowColor() {
        final int glowColor = Color.CYAN;
        BottomSheetContent.GlowSpec spec =
                new BottomSheetContent.GlowSpec(
                        glowColor, BottomSheetContent.GlowSpec.ShadowSize.LONG);
        doReturn(spec).when(mSheetContent).getSheetBackgroundGlowSpecOverride();

        mBottomSheet.showContent(mSheetContent);

        ShadowLayerView shadowLayer = mBottomSheet.getView().findViewById(R.id.shadow_layer);
        assertEquals(ColorStateList.valueOf(glowColor), shadowLayer.getBackgroundTintList());
        int expectedSize =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_shadow_length_large);
        assertEquals(-expectedSize, shadowLayer.getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testBackgroundGlowColor_Transparent() {
        ShadowLayerView shadowLayer = mBottomSheet.getView().findViewById(R.id.shadow_layer);
        shadowLayer.setBackgroundTintList(ColorStateList.valueOf(Color.RED));
        shadowLayer.setShadowLength(999);
        doReturn(null).when(mSheetContent).getSheetBackgroundGlowSpecOverride();

        mBottomSheet.showContent(mSheetContent);

        assertNull(shadowLayer.getBackgroundTintList());
        int defaultSize =
                mActivity.getResources().getDimensionPixelSize(R.dimen.bottom_sheet_shadow_length);
        assertEquals(-defaultSize, shadowLayer.getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testApplyLargeFormFactorBackgroundBounds() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();

        final int shadowPaddingTop = 10;
        final int shadowPaddingBottom = 20;
        final int shadowTop = 10;
        final int backgroundTop = 20;
        final float userDragTranslationY = 100f;

        sheet.showContent(mSheetContent);

        View sheetBackground = sheet.getView().findViewById(R.id.background);
        View shadowLayer = sheet.getView().findViewById(R.id.shadow_layer);
        shadowLayer.setPadding(0, shadowPaddingTop, 0, shadowPaddingBottom);
        shadowLayer.setTop(shadowTop);
        sheetBackground.setTop(backgroundTop);

        // At this point, the layout and visibility should be initialized.
        // We will call the private method indirectly by triggering a layout pass or updating
        // translation.
        sheet.setSheetOffsetFromBottom(
                userDragTranslationY, BottomSheetController.StateChangeReason.NONE);

        // Evaluate exactly what boundaries the method derived:
        // visibleHeight = 100.
        // backgroundBottom = backgroundTop + visibleHeight = 20 + 100 = 120.
        // shadowBottom = shadowTop + visibleHeight + shadowPaddingTop + shadowPaddingBottom
        //              = 10 + 100 + 10 + 20 = 140.
        assertEquals(120, sheetBackground.getBottom());
        assertEquals(140, shadowLayer.getBottom());
    }

    @Test
    public void testBackgroundGlowColor_LargeFormFactor() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();

        int expectedSize =
                mActivity.getResources().getDimensionPixelSize(R.dimen.bottom_sheet_shadow_length);
        View shadowLayer = sheet.getView().findViewById(R.id.shadow_layer);
        shadowLayer.setPadding(expectedSize, expectedSize, expectedSize, expectedSize);

        sheet.showContent(mSheetContent);

        assertEquals(
                R.drawable.popup_bg_shadow_16dp,
                Shadows.shadowOf(shadowLayer.getBackground()).getCreatedFromResId());
        ViewGroup.MarginLayoutParams params =
                (ViewGroup.MarginLayoutParams) shadowLayer.getLayoutParams();
        assertEquals(-shadowLayer.getPaddingLeft(), params.leftMargin);
        assertEquals(-shadowLayer.getPaddingTop(), params.topMargin);
        assertEquals(-shadowLayer.getPaddingRight(), params.rightMargin);
        assertEquals(-shadowLayer.getPaddingBottom(), params.bottomMargin);
    }

    @Test
    public void testWindowInsetsAnimationListener() {
        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        BottomSheetCoordinator.setSmallScreenForTesting(false);
        doReturn((float) HeightMode.RESIZE_CONTENT).when(mSheetContent).getFullHeightRatio();
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DEFAULT).when(mSheetContent).getPeekHeight();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        mBottomSheet.showContent(mSheetContent);

        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 200);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);

        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        doReturn(insets).when(mInsetObserver).getLastRawWindowInsets();

        // Full viewport.
        doReturn(Insets.of(0, 0, 0, 0)).when(insets).getInsets(anyInt());

        mBottomSheet.setSheetOffsetFromBottom(150.0f, BottomSheetController.StateChangeReason.NONE);
        assertEquals(150, contentContainer.getLayoutParams().height);

        // Simulate keyboard showing up, shrinking viewport to 100.
        doReturn(Insets.of(0, 0, 0, 100)).when(insets).getInsets(anyInt());

        listener.onStart(null, null);
        assertEquals(100, contentContainer.getLayoutParams().height);

        // Viewport shrinks to 50.
        doReturn(Insets.of(0, 0, 0, 150)).when(insets).getInsets(anyInt());

        listener.onProgress(null, null);
        assertEquals(50, contentContainer.getLayoutParams().height);

        // Viewport shrinks to 20.
        doReturn(Insets.of(0, 0, 0, 180)).when(insets).getInsets(anyInt());

        listener.onEnd(null);
        assertEquals(20, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testDestroy_CleansUpObservers() {
        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        mBottomSheet.destroy();

        verify(mInsetObserver).removeWindowInsetsAnimationListener(listener);

        // Verify that layout changes on the container are no longer observed after destroy.
        measureAndLayoutContainer(SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT + 100);
        assertEquals(
                SHEET_CONTAINER_HEIGHT, mBottomSheet.getSheetContainerHeight(), MathUtils.EPSILON);
    }

    @Test
    public void testDestroy_BeforeInit_DoesNotThrow() {
        BottomSheetCoordinator uninitializedSheet =
                inflateAndAttachSheet(/* isLargeFormFactor= */ false);
        // Calling destroy before init() must not throw NullPointerException.
        uninitializedSheet.destroy();
    }

    @Test
    public void testKeyboardPromoBanner_DynamicHeightChange_UpdatesContentContainerHeight() {
        setupBottomSheetForKeyboardTest();
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 200);
        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        // Initial keyboard open state with 100px bottom inset (viewport = 100).
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 100));
        mBottomSheet.setSheetOffsetFromBottom(100.0f, StateChangeReason.NONE);
        assertEquals(100, contentContainer.getLayoutParams().height);

        ArgumentCaptor<InsetObserver.WindowInsetObserver> captor =
                ArgumentCaptor.forClass(InsetObserver.WindowInsetObserver.class);
        verify(mInsetObserver).addObserver(captor.capture());
        InsetObserver.WindowInsetObserver insetObserver = captor.getValue();

        // Gboard shows a promo banner while already open (e.g. handwriting promo),
        // bottom inset increases to 140 (viewport shrinks to 60) without an animation.
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 140));
        insetObserver.onInsetChanged();

        // Content container height is reduced to 60 so the input field is not obscured.
        assertEquals(60, contentContainer.getLayoutParams().height);

        // On banner dismissal, bottom inset returns to 100.
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 100));
        insetObserver.onInsetChanged();

        // Content container height expands back to 100.
        assertEquals(100, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testOnInsetChanged_WithoutContent_SafelyEarlyReturns() {
        assertNull(mBottomSheet.getCurrentSheetContent());

        ArgumentCaptor<InsetObserver.WindowInsetObserver> captor =
                ArgumentCaptor.forClass(InsetObserver.WindowInsetObserver.class);
        verify(mInsetObserver).addObserver(captor.capture());
        InsetObserver.WindowInsetObserver insetObserver = captor.getValue();

        // Simulate an inset update when no content is showing.
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 300))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        // Trigger onInsetChanged without any content attached; should safely early-return
        // without throwing or modifying sheet state.
        insetObserver.onInsetChanged();
        assertNull(mBottomSheet.getCurrentSheetContent());
        assertFalse(mBottomSheet.isSheetOpen());
        assertEquals(0f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);
    }

    @Test
    public void testDestroy_RemovesWindowInsetObserver() {
        verify(mInsetObserver).addObserver(any());

        mBottomSheet.destroy();

        verify(mInsetObserver).removeObserver(any());
    }

    @Test
    public void testUpdateViewportAndBottomInset_DetectsPromoBannerChangeOnLayout() {
        setupBottomSheetForKeyboardTest();
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 200);
        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 0));

        ViewUtils.requestLayout(
                mSheetContainer,
                "BottomSheetCoordinatorUnitTest"
                        + ".testUpdateViewportAndBottomInset_DetectsPromoBannerChangeOnLayout");
        measureAndLayoutContainer(SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        int initialViewportHeight = mBottomSheet.getVisibleViewportRectForTesting().height();
        assertEquals(200, initialViewportHeight);

        // Move sheet offset slightly away from HALF resting state (100px).
        mBottomSheet.setSheetOffsetFromBottom(120.0f, StateChangeReason.NONE);
        assertEquals(120.0f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);

        // Layout pass without inset changes does not trigger resettleSheetOnContainerChange().
        ViewUtils.requestLayout(
                mSheetContainer,
                "BottomSheetCoordinatorUnitTest"
                        + ".testUpdateViewportAndBottomInset_DetectsPromoBannerChangeOnLayout");
        measureAndLayoutContainer(SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);
        assertEquals(120.0f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);

        // Gboard displays an auxiliary promo/feature banner while keyboard is open.
        // Bottom inset increases by 24px (bottom inset = 24px).
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 24));

        ViewUtils.requestLayout(
                mSheetContainer,
                "BottomSheetCoordinatorUnitTest"
                        + ".testUpdateViewportAndBottomInset_DetectsPromoBannerChangeOnLayout");
        measureAndLayoutContainer(SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        // Viewport height in coordinator shrinks by 24px to reflect the promo banner.
        assertEquals(
                initialViewportHeight - 24,
                mBottomSheet.getVisibleViewportRectForTesting().height());
        // resettleSheetOnContainerChange() is triggered by insetOrHeightChanged,
        // resettling the sheet back to HALF state resting offset (100px).
        assertEquals(100.0f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);
    }

    @Test
    public void testRevertStateOnKeyboardHiding() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        mKeyboardInsetSupplier.set(100);
        listener.onStart(imeAnimation, null);

        // Simulate layout change while keyboard is showing (Pass 1)
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT - 10);

        // Simulate keyboard hiding.
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        // Verify that state is restored to HALF.
        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
    }

    @Test
    public void testRevertStateOnKeyboardHiding_ContainerShrinksBeforeOnStart() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        // Simulate IME window insets animation preparing before layout pass.
        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        // Keyboard inset changes and container shrinks before onStart, causing
        // isHalfStateEnabled() to be false (forcing FULL).
        mKeyboardInsetSupplier.set(150);
        BottomSheetCoordinator.setSmallScreenForTesting(true);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 50);
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
        assertEquals(SheetState.HALF, mBottomSheet.getStateBeforeKeyboardShownForTesting());

        listener.onStart(imeAnimation, null);

        // Restore screen to not small.
        BottomSheetCoordinator.setSmallScreenForTesting(false);

        // Simulate keyboard hiding and container expanding back.
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        // Verify state is restored back to HALF.
        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
    }

    @Test
    public void testPreKeyboardStateCachedOnPrepare() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        // Simulate IME window insets animation preparing.
        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        assertEquals(SheetState.HALF, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertTrue(mBottomSheet.hasKeyboardTokenForTesting());

        // Keyboard inset appears and container shrinks before onStart, forcing sheet to FULL.
        mKeyboardInsetSupplier.set(150);
        BottomSheetCoordinator.setSmallScreenForTesting(true);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 50);
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());

        // Restore screen to not small.
        BottomSheetCoordinator.setSmallScreenForTesting(false);

        // Keyboard hides.
        listener.onStart(imeAnimation, null);
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);

        // Container expands back to normal height.
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
    }

    @Test
    public void testNonImeAnimationOnPrepare_DoesNotCacheState() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        // Simulate non-IME animation (e.g. status bars).
        WindowInsetsAnimationCompat statusBarAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.statusBars(), null, 50);
        listener.onPrepare(statusBarAnimation);

        // Pre-keyboard state should NOT be cached for non-IME animations.
        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertFalse(mBottomSheet.hasKeyboardTokenForTesting());
    }

    @Test
    public void testKeyboardOnPrepareDuringSettleAnimation_RestoresTargetState() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        mBottomSheet.setSheetState(SheetState.PEEK, false);
        mBottomSheet.setSheetState(SheetState.HALF, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(SheetState.HALF, mBottomSheet.getTargetSheetState());

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        assertEquals(SheetState.HALF, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertTrue(mBottomSheet.hasKeyboardTokenForTesting());

        mKeyboardInsetSupplier.set(150);
        BottomSheetCoordinator.setSmallScreenForTesting(true);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 50);
        mBottomSheet.endAnimations();
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());

        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertFalse(mBottomSheet.hasKeyboardTokenForTesting());
    }

    @Test
    public void testKeyboardOnPrepareDuringUserDrag_DoesNotCacheScrolling() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        mBottomSheet.setSheetOffset(100f, /* shouldAnimate= */ false);
        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getTargetSheetState());

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertFalse(mBottomSheet.hasKeyboardTokenForTesting());

        mKeyboardInsetSupplier.set(150);
        listener.onStart(imeAnimation, null);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertFalse(mBottomSheet.hasKeyboardTokenForTesting());
    }

    @Test
    public void testKeyboardOnPrepare_DragInterruptingSettleSkipsCaching() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        mBottomSheet.setSheetState(SheetState.PEEK, false);
        mBottomSheet.setSheetState(SheetState.HALF, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(SheetState.HALF, mBottomSheet.getTargetSheetState());

        BottomSheetSwipeDetector swipeDetector = mock(BottomSheetSwipeDetector.class);
        when(swipeDetector.isScrolling()).thenReturn(true);
        mBottomSheet.getMediatorForTesting().setSwipeDetectorForTesting(swipeDetector);

        // Interrupting the settle animation with a drag cancels the animator while leaving
        // mTargetState as HALF.
        mBottomSheet.setSheetOffset(100f, /* shouldAnimate= */ false);
        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(SheetState.HALF, mBottomSheet.getTargetSheetState());

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertFalse(mBottomSheet.hasKeyboardTokenForTesting());

        mKeyboardInsetSupplier.set(150);
        listener.onStart(imeAnimation, null);
        when(swipeDetector.isScrolling()).thenReturn(false);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getStateBeforeKeyboardShownForTesting());
        assertFalse(mBottomSheet.hasKeyboardTokenForTesting());
    }

    @Test
    public void testCancelRevertStateDueToHeightChange() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        // Simulate keyboard showing
        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        mKeyboardInsetSupplier.set(100);
        listener.onStart(imeAnimation, null);

        // Simulate layout change while keyboard is showing
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT - 10);

        // Change state while keyboard is showing
        mBottomSheet.setSheetState(SheetState.FULL, false);

        // Simulate screen height change
        View decorView = mActivity.getWindow().getDecorView();
        decorView.layout(0, 0, 1080, 1820);

        // Simulate keyboard hiding.
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);

        // Trigger layout change on container
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        // Verify that state is NOT restored to HALF, but stays FULL.
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
    }

    @Test
    public void testRecreateStateOnKeyboardShowingWithHeightChange() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        mKeyboardInsetSupplier.set(100);
        listener.onStart(imeAnimation, null);

        // Simulate layout change while keyboard is showing.
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT - 10);

        // Simulate screen height change.
        View decorView = mActivity.getWindow().getDecorView();
        decorView.layout(0, 0, 1080, 1820);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        listener.onPrepare(imeAnimation);
        mKeyboardInsetSupplier.set(150);
        listener.onStart(imeAnimation, null);
    }

    @Test
    public void triggerObserverOnInsetChange() {
        mBottomSheet.addObserver(mBottomSheetObserver);
        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        WindowInsetsAnimationCompat animation = new WindowInsetsAnimationCompat(0, null, 50);
        listener.onPrepare(animation);
        verify(mBottomSheetObserver).beforeInsetAnimationStart();

        listener.onEnd(animation);
        verify(mBottomSheetObserver).onInsetAnimationEnd();
    }

    @Test
    public void testUpdateA11yPaneTitle() {
        int openStringId = android.R.string.ok;
        int closedStringId = android.R.string.cancel;
        setupBottomSheetStrings(openStringId, closedStringId);

        mBottomSheet.showContent(mSheetContent);

        // Verify title when opened (Full Height)
        mBottomSheet.setSheetState(SheetState.FULL, false);
        CharSequence expectedOpenTitle = mActivity.getResources().getString(openStringId);
        assertEquals(
                "Accessibility pane title should be set on the bottom sheet when opened",
                expectedOpenTitle,
                ViewCompat.getAccessibilityPaneTitle(mBottomSheet.getView()));

        // Verify title when closed
        mBottomSheet.setSheetState(SheetState.HIDDEN, false);
        CharSequence expectedClosedTitle = mActivity.getResources().getString(closedStringId);
        assertEquals(
                "Accessibility pane title should be set to closed on the bottom sheet when"
                        + " closed",
                expectedClosedTitle,
                ViewCompat.getAccessibilityPaneTitle(mBottomSheet.getView()));
    }

    @Test
    public void testSheetContentDisplayedAndUnmaskedWhenOpened() {
        int openStringId = android.R.string.ok;
        int closedStringId = android.R.string.cancel;
        setupBottomSheetStrings(openStringId, closedStringId);
        // Explicitly mock legacy getSheetContentDescription as a negative test verification to
        // ensure
        // BottomSheet ignores it and maintains null contentDescription so inner child views are
        // unmasked.
        doReturn("Test Sheet Content Description")
                .when(mSheetContent)
                .getSheetContentDescription(any());
        doReturn(true).when(mSheetContent).swipeToDismissEnabled();

        TextView childView = new TextView(mActivity);
        childView.setText("Non-interactive title text");
        doReturn(childView).when(mSheetContent).getContentView();

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(
                "Child content view should be displayed inside the bottom sheet content container.",
                contentContainer,
                childView.getParent());
        assertEquals(
                "Child content view should be visible on screen when opened.",
                View.VISIBLE,
                childView.getVisibility());
        assertNull(
                "Root BottomSheet should have null contentDescription so child text is unmasked.",
                mBottomSheet.getView().getContentDescription());
        assertNull(
                "Inner content container should have null contentDescription.",
                contentContainer.getContentDescription());
        assertEquals(
                "Accessibility pane title should still be set when opened.",
                mActivity.getResources().getString(openStringId),
                ViewCompat.getAccessibilityPaneTitle(mBottomSheet.getView()));
    }

    @Test
    public void testKeyboardStateResetOnContentChange() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));

        // Configure content to be resizable.
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);

        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        // Simulate keyboard showing -> token acquired.
        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);
        mKeyboardInsetSupplier.set(100);
        listener.onStart(imeAnimation, null);

        assertTrue("Keyboard token should be acquired.", mBottomSheet.hasKeyboardTokenForTesting());
        assertEquals(
                "State before keyboard shown should be cached.",
                SheetState.HALF,
                mBottomSheet.getStateBeforeKeyboardShownForTesting());

        // Show different content (mock another content).
        BottomSheetContent newContent = mock();
        when(newContent.getSheetType()).thenReturn(new BottomSheetType.Builder().build());
        when(newContent.getContentView()).thenReturn(new View(mActivity));
        when(newContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(newContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(newContent);

        assertFalse(
                "Keyboard token should be reset when content changes.",
                mBottomSheet.hasKeyboardTokenForTesting());
        assertEquals(
                "State before keyboard shown should be reset.",
                SheetState.NONE,
                mBottomSheet.getStateBeforeKeyboardShownForTesting());
    }

    @Test
    public void testContentContainerHeightUpdated_ConstantTranslationY() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        doReturn((float) HeightMode.RESIZE_CONTENT).when(mSheetContent).getFullHeightRatio();
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DISABLED).when(mSheetContent).getPeekHeight();
        doReturn(android.R.string.ok).when(mSheetContent).getSheetHalfHeightAccessibilityStringId();
        doReturn(android.R.string.ok).when(mSheetContent).getSheetFullHeightAccessibilityStringId();

        mBottomSheet.showContent(mSheetContent);

        // Lay out decor view to have a large viewport.
        View decorView = mActivity.getWindow().getDecorView();
        decorView.layout(0, 0, 1080, 1000);

        // Set state to HALF. Offset should be HALF height (0.5 * 200 = 100).
        mBottomSheet.setSheetState(SheetState.HALF, false);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);

        // Now set offset to 200 (full height). translationY should be 0.
        mBottomSheet.setSheetOffsetFromBottom(200, StateChangeReason.NONE);
        assertEquals(200, contentContainer.getLayoutParams().height);
        assertEquals(0f, mBottomSheet.getView().getTranslationY(), 0.0f);

        // Now set offset to 250. translationY should still be 0 (capped).
        // Height should remain clamped to FULL height (200).
        mBottomSheet.setSheetOffsetFromBottom(250, StateChangeReason.NONE);

        // Height should remain clamped to FULL height (200).
        assertEquals(200, contentContainer.getLayoutParams().height);
        assertEquals(0f, mBottomSheet.getView().getTranslationY(), 0.0f);
    }

    @Test
    public void testDesktopUi_LargeFormFactorSupported() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        doReturn((float) HeightMode.DEFAULT).when(mSheetContent).getFullHeightRatio();
        doReturn((float) HeightMode.DISABLED).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DEFAULT).when(mSheetContent).getPeekHeight();

        sheet.showContent(mSheetContent);

        assertEquals(
                "Max width should be desktop width.",
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width),
                sheet.getMaxSheetWidth());

        assertEquals(
                "Bottom margin should be updated.",
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin),
                sheet.getContainerBottomMargin());
    }

    @Test
    public void testLargeFormFactorUi_DimensionsClamped() {
        // Use a container smaller than the LFF sheet width to force clamping
        int narrowContainerWidth = 300;
        int shortContainerHeight = 300;
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);

        // Remeasure the container to a small size
        RobolectricUtil.measureAndLayout(
                mSheetContainer, narrowContainerWidth, shortContainerHeight);

        initSheet(sheet, /* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        sheet.showContent(mSheetContent);

        int edgeGap =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_edge_gap);
        int topGap =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);

        assertEquals(
                "Max width should be clamped to ensure horizontal gaps for LFF.",
                Math.max(0, narrowContainerWidth - 2 * edgeGap),
                sheet.getMaxSheetWidth());

        sheet.setSheetState(SheetState.FULL, false);

        assertEquals(
                "Max height should be clamped to ensure a top gap for LFF.",
                Math.max(0, shortContainerHeight - topGap),
                (int) sheet.getCurrentOffsetPx());
    }

    @Test
    public void testLargeFormFactorUi_CloseButtonVisibility_NonModal() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(false).build())
                .when(mSheetContent)
                .getSheetType();
        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        sheet.showContent(mSheetContent);

        View closeButton = sheet.getView().findViewById(R.id.bottom_sheet_close_button);
        assertEquals(
                "Close button should be visible for non-modal sheets on large form factors.",
                View.VISIBLE,
                closeButton.getVisibility());
    }

    @Test
    public void testLargeFormFactorUi_CloseButtonVisibility_Modal() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        doReturn(false).when(mSheetContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(true).build())
                .when(mSheetContent)
                .getSheetType();
        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        sheet.showContent(mSheetContent);

        View closeButton = sheet.getView().findViewById(R.id.bottom_sheet_close_button);
        assertEquals(
                "Close button should be hidden for modal sheets on large form factors.",
                View.GONE,
                closeButton.getVisibility());
    }

    @Test
    public void testLargeFormFactorUi_CloseButtonVisibility_TransitionsFromNonModalToModal() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        BottomSheetContent nonModalContent = mock(BottomSheetContent.class);
        doReturn(true).when(nonModalContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(false).build())
                .when(nonModalContent)
                .getSheetType();
        doReturn(true).when(nonModalContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(nonModalContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        sheet.showContent(nonModalContent);
        View closeButton = sheet.getView().findViewById(R.id.bottom_sheet_close_button);
        assertEquals(
                "Close button should be visible for non-modal sheets on large form factors.",
                View.VISIBLE,
                closeButton.getVisibility());

        BottomSheetContent modalContent = mock(BottomSheetContent.class);
        doReturn(false).when(modalContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(true).build())
                .when(modalContent)
                .getSheetType();
        doReturn(true).when(modalContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(modalContent).getContentView();

        sheet.showContent(modalContent);
        assertEquals(
                "Close button should be hidden when transitioning to modal content on desktop.",
                View.GONE,
                closeButton.getVisibility());
    }

    @Test
    public void testCloseButtonClick_DismissesWithCloseButtonReason() {
        BottomSheetCoordinator sheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ true, 1000);
        BottomSheetContent content = buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f);
        // A close button is only offered for non-modal popup content.
        doReturn(true).when(content).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(false).build())
                .when(content)
                .getSheetType();
        sheet.showContent(content);
        sheet.setSheetState(SheetState.FULL, false);

        View closeButton = sheet.getView().findViewById(R.id.bottom_sheet_close_button);
        assertEquals(
                "Non-modal popup content must offer a close button.",
                View.VISIBLE,
                closeButton.getVisibility());

        sheet.addObserver(mBottomSheetObserver);
        closeButton.performClick();
        // The listener animates to HIDDEN, so the sheet parks in SCROLLING until the
        // animation ends; the terminal state and observer callback only land on end.
        sheet.endAnimations();

        assertEquals(
                "The close button must dismiss the sheet outright.",
                SheetState.HIDDEN,
                sheet.getSheetState());
        verify(mBottomSheetObserver)
                .onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.CLOSE_BUTTON);
    }

    @Test
    public void testSmallFormFactorUi_CloseButtonAlwaysHidden() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ false);

        doReturn(true).when(mSheetContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(false).build())
                .when(mSheetContent)
                .getSheetType();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        sheet.showContent(mSheetContent);

        View closeButton = sheet.getView().findViewById(R.id.bottom_sheet_close_button);
        assertNull("Close button should never show on phones.", closeButton);
    }

    @Test
    public void testDesktopUi_LargeFormFactorNotSupported_FallbackToMobileRendering() {
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        View sheetBackground = sheet.getView().findViewById(R.id.background);
        View shadowLayer = sheet.getView().findViewById(R.id.shadow_layer);
        View fallbackShadowLayer = sheet.getView().findViewById(R.id.desktop_fallback_shadow);

        initSheet(sheet, /* isLargeFormFactor= */ true);

        doReturn(false).when(mSheetContent).supportsLargeFormFactor();
        doReturn(true).when(mSheetContent).hasCustomScrimLifecycle();
        doReturn(new BottomSheetType.Builder().setModal(false).build())
                .when(mSheetContent)
                .getSheetType();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        doReturn((float) HeightMode.DEFAULT).when(mSheetContent).getFullHeightRatio();
        doReturn((float) HeightMode.DISABLED).when(mSheetContent).getHalfHeightRatio();
        doReturn(HeightMode.DEFAULT).when(mSheetContent).getPeekHeight();

        sheet.showContent(mSheetContent);

        assertEquals(
                "Fallback shadow layer should be visible.",
                View.VISIBLE,
                fallbackShadowLayer.getVisibility());

        assertEquals(
                "Close button should be hidden unconditionally during fallback.",
                View.GONE,
                sheet.getView().findViewById(R.id.bottom_sheet_close_button).getVisibility());

        assertFalse(
                "Background clipToOutline should be disabled to prevent clipping the layout.",
                sheetBackground.getClipToOutline());

        assertEquals(
                "Wrapper shadow layer padding should be 0 to prevent pinching.",
                0,
                shadowLayer.getPaddingLeft());

        // Max width should not be large form factor width
        assertFalse(
                "Max width should not be desktop width.",
                mActivity
                                .getResources()
                                .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width)
                        == sheet.getMaxSheetWidth());
    }

    @Test
    public void testSheetWidthUpdatedOnContentChange_Desktop() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        // Content A supports large form factor -> clamped popup width.
        BottomSheetContent contentLff = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(contentLff).getSheetType();
        doReturn(true).when(contentLff).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(contentLff).getContentView();
        doReturn((float) HeightMode.DEFAULT).when(contentLff).getFullHeightRatio();
        doReturn((float) HeightMode.DISABLED).when(contentLff).getHalfHeightRatio();
        doReturn(HeightMode.DISABLED).when(contentLff).getPeekHeight();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        sheet.showContent(contentLff);
        int expectedDesktopWidth = sheet.getMaxSheetWidth();
        assertEquals(
                "Sheet width should match clamped desktop width.",
                expectedDesktopWidth,
                sheet.getView().getLayoutParams().width);

        // Content B does not support large form factor -> falls back to mobile full width.
        BottomSheetContent contentFallback = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(contentFallback).getSheetType();
        doReturn(false).when(contentFallback).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(contentFallback).getContentView();
        doReturn((float) HeightMode.DEFAULT).when(contentFallback).getFullHeightRatio();
        doReturn((float) HeightMode.DISABLED).when(contentFallback).getHalfHeightRatio();
        doReturn(HeightMode.DISABLED).when(contentFallback).getPeekHeight();

        sheet.showContent(contentFallback);
        int expectedFallbackWidth = sheet.getMaxSheetWidth();
        assertNotEquals(
                "Fallback width should differ from clamped desktop popup width.",
                expectedDesktopWidth,
                expectedFallbackWidth);
        assertEquals(
                "Sheet width should be updated on content swap.",
                expectedFallbackWidth,
                sheet.getView().getLayoutParams().width);
    }

    @Test
    public void testTargetState_ExpandingFromPeek() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(SHEET_PEEK_HEIGHT).when(mSheetContent).getPeekHeight();
        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.PEEK, false);

        int targetState =
                mBottomSheet.forceScrollingStateForTesting(
                        SHEET_PEEK_HEIGHT + 20, /* yUpwardsVelocity= */ 1.0f);
        assertEquals(SheetState.HALF, targetState);
    }

    @Test
    public void testToggleSheetState() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        doReturn((float) HeightMode.DEFAULT).when(mSheetContent).getFullHeightRatio();
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(SHEET_PEEK_HEIGHT).when(mSheetContent).getPeekHeight();

        setupBottomSheetStrings(
                R.string.bottom_sheet_accessibility_description,
                R.string.bottom_sheet_accessibility_description);
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();

        mBottomSheet.showContent(mSheetContent);

        mBottomSheet.setSheetState(SheetState.PEEK, false);
        assertEquals(SheetState.PEEK, mBottomSheet.getSheetState());

        mBottomSheet.toggleSheetState();
        assertEquals(SheetState.HALF, mBottomSheet.getTargetSheetState());
        mBottomSheet.endAnimations();
        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());

        mBottomSheet.toggleSheetState();
        assertEquals(SheetState.FULL, mBottomSheet.getTargetSheetState());
        mBottomSheet.endAnimations();
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());

        mBottomSheet.toggleSheetState();
        assertEquals(SheetState.HALF, mBottomSheet.getTargetSheetState());
        mBottomSheet.endAnimations();
        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testEndAnimations_KeepsAnimationStartedWhileEnding() {
        doTestEndAnimationsKeepsAnimationStartedWhileEnding();
    }

    @Test
    @DisableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testEndAnimations_DeferContentSwapDisabled_KeepsAnimationStartedWhileEnding() {
        doTestEndAnimationsKeepsAnimationStartedWhileEnding();
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testSettleAnimationEnd_KeepsTargetStateOfAnimationStartedByObserver() {
        // The end of the hide animation must not reset the target state of the animation to FULL
        // that an observer started while being notified of HIDDEN.
        assertEquals(List.of(SheetState.FULL), getTargetStatesWhenReopenedToFull());
        assertEquals(SheetState.NONE, mBottomSheet.getTargetSheetState());
    }

    @Test
    @DisableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testSettleAnimationEnd_DeferContentSwapDisabled_ResetsTargetState() {
        assertEquals(List.of(SheetState.NONE), getTargetStatesWhenReopenedToFull());
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testNonAnimatedStateChange_KeepsTargetStateOfAnimationStartedByObserver() {
        hideWithoutAnimationWhileObserverReopensToFull();

        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(SheetState.FULL, mBottomSheet.getTargetSheetState());
        mBottomSheet.endAnimations();
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getTargetSheetState());
    }

    @Test
    @DisableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testNonAnimatedStateChange_DeferContentSwapDisabled_ResetsTargetState() {
        hideWithoutAnimationWhileObserverReopensToFull();

        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getTargetSheetState());
    }

    @Test
    public void testEndAnimationsForTesting_ThrowsIfObserversKeepStartingAnimations() {
        mBottomSheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));
        mBottomSheet.setSheetState(SheetState.FULL, false);
        int[] settleCount = new int[1];
        // Reopens the sheet when hidden and hides it when opened, forever.
        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onSheetStateChanged(
                            @SheetState int newState, @StateChangeReason int reason) {
                        if (newState != SheetState.HIDDEN && newState != SheetState.FULL) return;
                        settleCount[0]++;
                        mBottomSheet.setSheetState(
                                newState == SheetState.HIDDEN ? SheetState.FULL : SheetState.HIDDEN,
                                /* animate= */ true);
                    }
                });
        mBottomSheet.setSheetState(SheetState.HIDDEN, true);

        // endAnimations() only ends the current animation.
        mBottomSheet.endAnimations();
        assertEquals(1, settleCount[0]);
        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());

        assertThrows(IllegalStateException.class, mBottomSheet::endAnimationsForTesting);
        assertEquals(1 + BottomSheetCoordinator.MAX_ANIMATIONS_ENDED_FOR_TESTING, settleCount[0]);
    }

    @Test
    public void testSheetStateChangeCommitted_CalledOnceAfterOutermostChange() {
        mBottomSheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));
        mBottomSheet.setSheetState(SheetState.FULL, false);
        List<String> events = new ArrayList<>();
        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onSheetStateChanged(
                            @SheetState int newState, @StateChangeReason int reason) {
                        events.add("first:state:" + newState);
                        // Change the state again while observers are being notified.
                        if (newState == SheetState.HIDDEN) {
                            mBottomSheet.setSheetState(
                                    SheetState.FULL, false, StateChangeReason.BACK_PRESS);
                        }
                    }

                    @Override
                    public void onSheetStateChangeCommitted(
                            @SheetState int newState, @StateChangeReason int reason) {
                        events.add("first:committed:" + newState + ":" + reason);
                    }
                });
        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onSheetStateChanged(
                            @SheetState int newState, @StateChangeReason int reason) {
                        events.add("second:state:" + newState);
                    }

                    @Override
                    public void onSheetStateChangeCommitted(
                            @SheetState int newState, @StateChangeReason int reason) {
                        events.add("second:committed:" + newState + ":" + reason);
                    }
                });

        mBottomSheet.setSheetState(SheetState.HIDDEN, false, StateChangeReason.SWIPE);

        // Both changes are committed once, with the latest state and reason, after every observer
        // has been notified of both.
        assertEquals(
                List.of(
                        "first:state:" + SheetState.HIDDEN,
                        "first:state:" + SheetState.FULL,
                        "second:state:" + SheetState.FULL,
                        "second:state:" + SheetState.HIDDEN,
                        "first:committed:" + SheetState.FULL + ":" + StateChangeReason.BACK_PRESS,
                        "second:committed:" + SheetState.FULL + ":" + StateChangeReason.BACK_PRESS),
                events);
    }

    private void doTestEndAnimationsKeepsAnimationStartedWhileEnding() {
        mBottomSheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));
        mBottomSheet.setSheetState(SheetState.FULL, false);
        reopenSheetOnceWhenHidden(SheetState.FULL);

        mBottomSheet.setSheetState(SheetState.HIDDEN, true);
        // Ending the hide animation synchronously starts the animation back to FULL.
        mBottomSheet.endAnimations();

        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());

        // The animation back to FULL was kept, so ending it settles the sheet.
        mBottomSheet.endAnimations();

        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
        assertEquals(SheetState.NONE, mBottomSheet.getTargetSheetState());
        assertEquals(
                mBottomSheet.getSheetHeightForState(SheetState.FULL),
                mBottomSheet.getCurrentOffsetPx(),
                MathUtils.EPSILON);
    }

    /**
     * Hides the sheet with an animation that an observer follows with an animation back to FULL,
     * ends all animations and returns the target states seen when the sheet reached FULL.
     */
    private List<Integer> getTargetStatesWhenReopenedToFull() {
        mBottomSheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));
        mBottomSheet.setSheetState(SheetState.FULL, false);
        reopenSheetOnceWhenHidden(SheetState.FULL);
        List<Integer> targetStatesWhenFull = new ArrayList<>();
        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onSheetStateChanged(
                            @SheetState int newState, @StateChangeReason int reason) {
                        if (newState != SheetState.FULL) return;
                        targetStatesWhenFull.add(mBottomSheet.getTargetSheetState());
                    }
                });

        mBottomSheet.setSheetState(SheetState.HIDDEN, true);
        mBottomSheet.endAnimationsForTesting();
        return targetStatesWhenFull;
    }

    /** Hides the sheet without animation while an observer starts an animation back to FULL. */
    private void hideWithoutAnimationWhileObserverReopensToFull() {
        mBottomSheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));
        mBottomSheet.setSheetState(SheetState.FULL, false);
        reopenSheetOnceWhenHidden(SheetState.FULL);

        mBottomSheet.setSheetState(SheetState.HIDDEN, false);
    }

    /** Adds an observer that animates the sheet to {@code state} the first time it is hidden. */
    private void reopenSheetOnceWhenHidden(@SheetState int state) {
        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onSheetStateChanged(
                            @SheetState int newState, @StateChangeReason int reason) {
                        if (newState != SheetState.HIDDEN) return;
                        mBottomSheet.removeObserver(this);
                        mBottomSheet.setSheetState(state, /* animate= */ true);
                    }
                });
    }

    @Test
    public void testDesktopHandlebarConfigurationFromContent() {
        // Initialize a Large Form Factor BottomSheet via layout XML that contains the desktop
        // layout
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        ImageView handlebar = sheet.getView().getHandlebarForTesting();
        assertNotNull(handlebar);
        assertTrue(
                "Handlebar should have an OnClickListener configured on desktop",
                handlebar.hasOnClickListeners());
        int expectedPadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.bottom_sheet_handlebar_padding_vertical_desktop);
        assertEquals(
                "Handlebar top padding should be 8dp on desktop",
                expectedPadding,
                handlebar.getPaddingTop());
        assertEquals(
                "Handlebar bottom padding should be 8dp on desktop",
                expectedPadding,
                handlebar.getPaddingBottom());

        // Setup Sheet Content that requests a handlebar
        BottomSheetContent contentWithHandlebar = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(contentWithHandlebar).getSheetType();
        doReturn(true).when(contentWithHandlebar).supportsLargeFormFactor();
        doReturn(true).when(contentWithHandlebar).showHandlebar();
        doReturn(new View(mActivity)).when(contentWithHandlebar).getContentView();

        sheet.showContent(contentWithHandlebar);
        assertEquals(View.VISIBLE, handlebar.getVisibility());
        assertNotNull(
                "Handlebar should have TYPE_HAND hover pointer icon configured on desktop",
                handlebar.getPointerIcon());
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        MarginLayoutParams params = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(handlebar.getMeasuredHeight(), params.topMargin);

        // Setup Sheet Content that does not request a handlebar
        BottomSheetContent contentWithoutHandlebar = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build())
                .when(contentWithoutHandlebar)
                .getSheetType();
        doReturn(true).when(contentWithoutHandlebar).supportsLargeFormFactor();
        doReturn(false).when(contentWithoutHandlebar).showHandlebar();
        doReturn(new View(mActivity)).when(contentWithoutHandlebar).getContentView();

        sheet.showContent(contentWithoutHandlebar);
        assertEquals(View.GONE, handlebar.getVisibility());
        params = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(0, params.topMargin);
    }

    @Test
    public void testWrapContentHeightIncludesHandlebarHeight() {
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        mSheetContainer.layout(0, 0, 1000, 800);
        initSheet(sheet, /* isLargeFormFactor= */ true);

        View contentView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        setMeasuredDimension(
                                getDefaultSize(getSuggestedMinimumWidth(), widthMeasureSpec), 200);
                    }
                };

        BottomSheetContent contentWithHandlebar = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(contentWithHandlebar).getSheetType();
        doReturn(true).when(contentWithHandlebar).supportsLargeFormFactor();
        doReturn(true).when(contentWithHandlebar).showHandlebar();
        doReturn((float) HeightMode.WRAP_CONTENT).when(contentWithHandlebar).getFullHeightRatio();
        doReturn(contentView).when(contentWithHandlebar).getContentView();

        sheet.showContent(contentWithHandlebar);
        ImageView handlebar = sheet.getView().getHandlebarForTesting();
        int expectedHeight = 200 + handlebar.getMeasuredHeight();
        assertEquals(
                expectedHeight, sheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        MarginLayoutParams params = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(handlebar.getMeasuredHeight(), params.topMargin);
    }

    @Test
    public void testPeekHeightIncludesHandlebarHeight() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);

        BottomSheetContent contentWithHandlebar = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(contentWithHandlebar).getSheetType();
        doReturn(true).when(contentWithHandlebar).supportsLargeFormFactor();
        doReturn(true).when(contentWithHandlebar).showHandlebar();
        doReturn(50).when(contentWithHandlebar).getPeekHeight();
        doReturn(new View(mActivity)).when(contentWithHandlebar).getContentView();

        sheet.showContent(contentWithHandlebar);
        ImageView handlebar = sheet.getView().getHandlebarForTesting();
        int expectedPeekHeight = 50 + handlebar.getMeasuredHeight();
        assertEquals(expectedPeekHeight, sheet.getPeekHeightPx());
    }

    @Test
    public void testGetMaxSheetHeight_Standard() {
        assertEquals(mSheetContainer.getHeight(), mBottomSheet.getMaxSheetHeight());
    }

    @Test
    public void testGetMaxSheetHeight_LargeFormFactor() {
        int containerHeight = 800;
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        mSheetContainer.layout(0, 0, 1000, containerHeight);
        initSheet(sheet, /* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        sheet.showContent(mSheetContent);

        int bottomMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        int expectedMaxHeight = containerHeight - bottomMargin;
        assertEquals(expectedMaxHeight, sheet.getMaxSheetHeight());
    }

    @Test
    public void testAllowShadowOverflow_DisablesContainerClipping() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        int containerHeight = 1000;
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        mSheetContainer.layout(0, 0, 1000, containerHeight);
        initSheet(sheet, /* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        sheet.showContent(mSheetContent);

        // Trigger onLayout in LFF mode.
        sheet.getView().layout(0, 0, 1000, containerHeight);

        assertFalse(mSheetContainer.getClipChildren());
        assertFalse(mSheetContainer.getClipToPadding());
    }

    @Test
    public void testDestroy_DesktopPopupWhileShowing_RestoresClipping() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        mSheetContainer.layout(0, 0, 1000, 1000);
        initSheet(sheet, /* isLargeFormFactor= */ true);

        ViewGroup containerParent = (ViewGroup) mSheetContainer.getParent();
        containerParent.setClipChildren(true);
        containerParent.setClipToPadding(false);

        when(mSheetContent.supportsLargeFormFactor()).thenReturn(true);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        sheet.showContent(mSheetContent);
        assertFalse(mSheetContainer.getClipToPadding());
        assertFalse(containerParent.getClipChildren());
        assertFalse(containerParent.getClipToPadding());

        sheet.destroy();
        assertTrue(mSheetContainer.getClipToPadding());
        assertTrue(containerParent.getClipChildren());
        assertFalse(containerParent.getClipToPadding());
    }

    @Test
    public void testContentContainerHeight_LargeFormFactor() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        int containerHeight = 1000;
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        mSheetContainer.layout(0, 0, 1000, containerHeight);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        initSheet(sheet, /* isLargeFormFactor= */ true);

        doReturn(true).when(mSheetContent).supportsLargeFormFactor();
        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(1.0f).when(mSheetContent).getFullHeightRatio();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        sheet.showContent(mSheetContent);

        // When resting in half state, container height must be bounded to half height.
        sheet.setSheetState(SheetState.HALF, false);
        assertEquals(
                (int) (sheet.getMaxSheetHeight() * 0.5f),
                contentContainer.getLayoutParams().height);

        // When resting in full state, container height must expand to full height.
        sheet.setSheetState(SheetState.FULL, false);
        assertEquals(sheet.getMaxSheetHeight(), contentContainer.getLayoutParams().height);

        // For wrap-content sheets, container height is WRAP_CONTENT.
        BottomSheetContent wrapContent = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build()).when(wrapContent).getSheetType();
        doReturn(true).when(wrapContent).supportsLargeFormFactor();
        doReturn((float) HeightMode.WRAP_CONTENT).when(wrapContent).getFullHeightRatio();
        doReturn(new View(mActivity)).when(wrapContent).getContentView();
        doReturn(android.R.string.ok).when(wrapContent).getSheetFullHeightAccessibilityStringId();
        doReturn(android.R.string.ok).when(wrapContent).getSheetHalfHeightAccessibilityStringId();
        doReturn(android.R.string.ok).when(wrapContent).getSheetHiddenAccessibilityStringId();
        doReturn(android.R.string.ok).when(wrapContent).getSheetClosedAccessibilityStringId();
        sheet.showContent(wrapContent);
        assertEquals(
                ViewGroup.LayoutParams.WRAP_CONTENT, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testContentContainerHeight_StandardFormFactor() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        int containerHeight = 1000;
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ false);
        mSheetContainer.layout(0, 0, 1000, containerHeight);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        initSheet(sheet, /* isLargeFormFactor= */ false);

        doReturn(0.5f).when(mSheetContent).getHalfHeightRatio();
        doReturn(1.0f).when(mSheetContent).getFullHeightRatio();
        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        sheet.showContent(mSheetContent);

        // Standard form factor non-wrap sheets use MATCH_PARENT.
        sheet.setSheetState(SheetState.HALF, false);
        assertEquals(
                ViewGroup.LayoutParams.MATCH_PARENT, contentContainer.getLayoutParams().height);

        sheet.setSheetState(SheetState.FULL, false);
        assertEquals(
                ViewGroup.LayoutParams.MATCH_PARENT, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testToolbarHolderTopMarginWithHandlebar() {
        BottomSheetCoordinator sheet = inflateAndAttachSheet(/* isLargeFormFactor= */ false);
        TouchRestrictingFrameLayout toolbarHolder =
                sheet.getView().findViewById(R.id.bottom_sheet_toolbar_container);
        initSheet(sheet, /* isLargeFormFactor= */ false);

        View toolbarView = new View(mActivity);
        BottomSheetContent contentWithToolbarAndHandlebar = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build())
                .when(contentWithToolbarAndHandlebar)
                .getSheetType();
        doReturn(true).when(contentWithToolbarAndHandlebar).showHandlebar();
        doReturn(toolbarView).when(contentWithToolbarAndHandlebar).getToolbarView();
        doReturn(new View(mActivity)).when(contentWithToolbarAndHandlebar).getContentView();

        sheet.showContent(contentWithToolbarAndHandlebar);

        ImageView handlebar = sheet.getView().getHandlebarForTesting();
        assertEquals(View.VISIBLE, handlebar.getVisibility());
        int handlebarHeight = handlebar.getMeasuredHeight();
        assertTrue("Handlebar height should be greater than 0", handlebarHeight > 0);

        MarginLayoutParams toolbarParams = (MarginLayoutParams) toolbarHolder.getLayoutParams();
        assertEquals(
                "Toolbar holder top margin should match handlebar height",
                handlebarHeight,
                toolbarParams.topMargin);

        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        MarginLayoutParams contentParams = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(
                "Content container top margin should match handlebar height",
                handlebarHeight,
                contentParams.topMargin);

        // Switch to sheet content without handlebar.
        BottomSheetContent contentWithoutHandlebar = mock(BottomSheetContent.class);
        doReturn(new BottomSheetType.Builder().build())
                .when(contentWithoutHandlebar)
                .getSheetType();
        doReturn(false).when(contentWithoutHandlebar).showHandlebar();
        doReturn(toolbarView).when(contentWithoutHandlebar).getToolbarView();
        doReturn(new View(mActivity)).when(contentWithoutHandlebar).getContentView();

        sheet.showContent(contentWithoutHandlebar);

        assertEquals(View.GONE, handlebar.getVisibility());
        toolbarParams = (MarginLayoutParams) toolbarHolder.getLayoutParams();
        assertEquals(
                "Toolbar holder top margin should reset to 0 when handlebar is hidden",
                0,
                toolbarParams.topMargin);
        contentParams = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(
                "Content container top margin should reset to 0 when handlebar is hidden",
                0,
                contentParams.topMargin);
    }

    @Test
    public void testIsSmallScreen_NullContent() {
        int containerHeight = 800;
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, containerHeight);
        mBottomSheet.setSheetContainerForTesting(mSheetContainer);
        mBottomSheet.showContent(null);

        // When content is null, defaults to halfRatio=0.75.
        // Delta = (1 - 0.75) * 800 = 200 > 140.
        assertFalse(
                "isSmallScreen should return false for standard container when content is null.",
                mBottomSheet.isSmallScreen());
    }

    @Test
    public void testIsSmallScreen_CustomHalfRatio_ExpandsClearanceOnIntermediateScreen() {
        // Container height 512 simulates standard phone with bottom controls (e.g. 568 - 56 = 512).
        // Default ratios give (1.0 - 0.75) * 512 = 128 < 140 (would be small screen).
        // Custom half ratio 0.70 (TabBottomSheet) gives (1.0 - 0.70) * 512 = 153.6 > 140.
        int containerHeight = 512;
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, containerHeight);
        mBottomSheet.setSheetContainerForTesting(mSheetContainer);

        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.70f);
        when(mSheetContent.getFullHeightRatio()).thenReturn(1.0f);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        mBottomSheet.showContent(mSheetContent);

        assertFalse(
                "Custom half ratio of 0.70f should provide sufficient clearance on 512dp"
                        + " container.",
                mBottomSheet.isSmallScreen());
    }

    @Test
    public void testIsSmallScreen_LargeCustomHalfRatio_DoesNotRegress() {
        // Simulates Privacy Guide with half ratio 0.90f on standard 800dp screen.
        // Even though (1.0 - 0.90) * 800 = 80 < 140, isSmallScreen should NOT treat this as a
        // small screen because the screen itself is large (baseline (1.0 - 0.75) * 800 = 200 >=
        // 140).
        int containerHeight = 800;
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, containerHeight);
        mBottomSheet.setSheetContainerForTesting(mSheetContainer);

        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.90f);
        when(mSheetContent.getFullHeightRatio()).thenReturn(1.0f);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        mBottomSheet.showContent(mSheetContent);

        assertFalse(
                "Large custom half ratio (0.90f) must not trigger isSmallScreen on standard"
                        + " display.",
                mBottomSheet.isSmallScreen());
    }

    @Test
    public void testIsSmallScreen_GenuinelyTinyScreen_InsufficientClearance() {
        // On a genuinely small screen (300dp), even with 0.70 half ratio:
        // (1.0 - 0.70) * 300 = 90 < 140.
        int containerHeight = 300;
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, containerHeight);
        mBottomSheet.setSheetContainerForTesting(mSheetContainer);

        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.70f);
        when(mSheetContent.getFullHeightRatio()).thenReturn(1.0f);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        mBottomSheet.showContent(mSheetContent);

        assertTrue(
                "Genuinely tiny screen (300dp) must trigger isSmallScreen.",
                mBottomSheet.isSmallScreen());
    }

    // -----------------------------------------------------------------------------------------
    // Large form factor mode matrix.
    //
    // The sheet renders in one of three modes, selected by the sheet's isLargeFormFactor flag
    // (fixed at init) combined with the current content's supportsLargeFormFactor():
    //
    //   STANDARD          isLargeFormFactor == false
    //   DESKTOP_POPUP     isLargeFormFactor == true  &&  content.supportsLargeFormFactor()
    //   DESKTOP_FALLBACK  isLargeFormFactor == true  && !content.supportsLargeFormFactor()
    //
    // No production content overrides supportsLargeFormFactor() today, so DESKTOP_FALLBACK is
    // currently unreachable in the field. It is kept as a safety valve, and these tests are what
    // keep it honest.
    //
    // The tests below pin the geometry that differs across these modes. Each names the behavior
    // it protects so a future refactor that collapses the modes fails loudly rather than
    // silently changing layout.
    // -----------------------------------------------------------------------------------------

    @Test
    public void testSheetLayoutMode_Standard() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ false);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f));

        assertEquals(
                "A non-large-form-factor sheet must stay STANDARD even if content opts in.",
                SheetLayoutMode.STANDARD,
                sheet.getView().getSheetLayoutMode());
    }

    @Test
    public void testSheetLayoutMode_DesktopPopup() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f));

        assertEquals(
                "Large form factor sheet with opted-in content must use DESKTOP_POPUP.",
                SheetLayoutMode.DESKTOP_POPUP,
                sheet.getView().getSheetLayoutMode());
    }

    @Test
    public void testSheetLayoutMode_DesktopFallback() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));

        assertEquals(
                "Large form factor sheet with opted-out content must use DESKTOP_FALLBACK.",
                SheetLayoutMode.DESKTOP_FALLBACK,
                sheet.getView().getSheetLayoutMode());
    }

    @Test
    public void testGetMaxSheetHeight_DesktopFallback_NotClamped() {
        int containerHeight = 800;
        BottomSheetCoordinator sheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ true, containerHeight);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));

        assertEquals(
                "Fallback content must use the whole container height, with no desktop clamping.",
                containerHeight,
                sheet.getMaxSheetHeight());
    }

    @Test
    public void testContainerBottomMargin_DesktopPopup_AddsDesktopMargin() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f));

        assertEquals(
                "Popup mode must float the sheet off the bottom by the desktop margin.",
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin),
                sheet.getContainerBottomMargin());
    }

    @Test
    public void testContainerBottomMargin_DesktopFallback_NoDesktopMargin() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));

        assertEquals(
                "Fallback mode must sit flush against the bottom like a standard sheet.",
                0,
                sheet.getContainerBottomMargin());
    }

    @Test
    public void testContentContainerHeight_DesktopFallback_UsesMatchParent() {
        BottomSheetCoordinator sheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ true, 1000);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f));

        sheet.setSheetState(SheetState.FULL, false);

        assertEquals(
                "Fallback content is sized like a standard sheet, not to an explicit height.",
                ViewGroup.LayoutParams.MATCH_PARENT,
                contentContainer.getLayoutParams().height);
    }

    @Test
    public void testContentBottomPadding_Standard_AppliesViewportInset() {
        BottomSheetCoordinator sheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ false, 1000);
        sheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 40);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f));

        sheet.setSheetState(SheetState.FULL, false);

        assertNotEquals(
                "Standard sheets must reserve bottom padding for the edge-to-edge inset.",
                0,
                contentContainer.getPaddingBottom());
    }

    @Test
    public void testContentBottomPadding_DesktopPopup_ForcesZero() {
        BottomSheetCoordinator sheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ true, 1000);
        sheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 40);
        TouchRestrictingFrameLayout contentContainer =
                sheet.getView().findViewById(R.id.bottom_sheet_content);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f));

        sheet.setSheetState(SheetState.FULL, false);

        assertEquals(
                "Popup mode deliberately ignores the edge-to-edge inset; it floats above it.",
                0,
                contentContainer.getPaddingBottom());
    }

    @Test
    public void testSetBottomMargin_AppliesEdgeToEdgePaddingImmediately() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);
        int edgeToEdgeBottomInset = ViewUtils.dpToPx(mActivity, 24);
        TouchRestrictingFrameLayout contentContainer =
                mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);

        // The margin equals the inset here, as when the bottom controls are only the edge-to-edge
        // chin, but only whether it is 0 matters. A non-zero margin keeps the sheet above the
        // bottom controls, so getEdgeToEdgeBottomInset() returns 0 and no padding is needed. No
        // content is showing yet, so this call has nothing to update.
        mBottomSheet.setBottomMargin(edgeToEdgeBottomInset);
        mBottomSheet.showContent(
                buildContent(
                        /* supportsLargeFormFactor= */ false,
                        HeightMode.DISABLED,
                        HeightMode.WRAP_CONTENT));
        mBottomSheet.setSheetState(SheetState.FULL, false);
        assertEquals(
                "The edge-to-edge inset does not apply while the container has a bottom margin.",
                0,
                contentContainer.getPaddingBottom());

        // With no margin the sheet reaches the bottom of the screen, so the inset applies. The
        // padding must be updated by this call, before the next layout pass.
        mBottomSheet.setBottomMargin(0);
        assertEquals(
                "Removing the bottom margin must apply the edge-to-edge padding before the"
                        + " container is laid out again.",
                edgeToEdgeBottomInset,
                contentContainer.getPaddingBottom());

        // A non-zero margin again: the inset no longer applies, so the padding is removed.
        mBottomSheet.setBottomMargin(edgeToEdgeBottomInset);
        assertEquals(
                "Restoring the bottom margin must remove the edge-to-edge padding right away.",
                0,
                contentContainer.getPaddingBottom());
    }

    /**
     * Verifies that when the shared {@link BottomSheetCoordinator} instance on a large-form-factor
     * device switches from a sheet with desktop UI ({@code supportsLargeFormFactor() == true},
     * rendered as {@link SheetLayoutMode#DESKTOP_POPUP}) to a sheet without desktop UI ({@code
     * supportsLargeFormFactor() == false}, rendered as {@link SheetLayoutMode#DESKTOP_FALLBACK}),
     * the 24dp desktop floatation bottom margin added for the desktop-UI sheet is removed so the
     * non-desktop-UI sheet sits flush against the bottom.
     */
    @Test
    public void testContainerBottomMargin_PopupToFallbackTransition_RemovesDesktopMargin() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        int desktopMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        BottomSheetContent desktopUiContent =
                buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f);
        BottomSheetContent nonDesktopUiContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);

        AtomicInteger observedMargin = new AtomicInteger(-1);
        AtomicInteger containerMarginWhenObserved = new AtomicInteger(-1);
        AtomicInteger observerCallCount = new AtomicInteger(0);
        sheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onContainerBottomMarginChanged(int newMargin) {
                        observerCallCount.incrementAndGet();
                        observedMargin.set(newMargin);
                        containerMarginWhenObserved.set(
                                ((MarginLayoutParams) mSheetContainer.getLayoutParams())
                                        .bottomMargin);
                    }
                });

        sheet.setBottomMargin(40);
        assertEquals(1, observerCallCount.get());
        assertEquals(40, observedMargin.get());
        assertEquals(40, containerMarginWhenObserved.get());
        assertEquals(40, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);

        // 1. Show a sheet with desktop UI enabled (DESKTOP_POPUP).
        sheet.showContent(desktopUiContent);
        assertEquals(SheetLayoutMode.DESKTOP_POPUP, sheet.getView().getSheetLayoutMode());
        assertEquals(
                "A sheet with desktop UI must add the 24dp desktop bottom margin on top of the"
                        + " caller margin.",
                40 + desktopMargin,
                sheet.getContainerBottomMargin());
        assertEquals(
                40 + desktopMargin,
                ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(2, observerCallCount.get());
        assertEquals(40 + desktopMargin, observedMargin.get());
        assertEquals(40 + desktopMargin, containerMarginWhenObserved.get());

        // 2. Switch on the same BottomSheet instance to a sheet without desktop UI
        // (DESKTOP_FALLBACK).
        sheet.showContent(nonDesktopUiContent);
        assertEquals(SheetLayoutMode.DESKTOP_FALLBACK, sheet.getView().getSheetLayoutMode());
        assertEquals(
                "Switching from a sheet with desktop UI to a sheet without desktop UI must remove"
                        + " the desktop bottom margin offset.",
                40,
                sheet.getContainerBottomMargin());
        assertEquals(40, ((MarginLayoutParams) mSheetContainer.getLayoutParams()).bottomMargin);
        assertEquals(3, observerCallCount.get());
        assertEquals(40, observedMargin.get());
        assertEquals(40, containerMarginWhenObserved.get());
    }

    @Test
    public void testShowContent_NullOnLargeFormFactor_ResetsToStandardLayoutMode() {
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        sheet.showContent(buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f));
        assertEquals(SheetLayoutMode.DESKTOP_POPUP, sheet.getView().getSheetLayoutMode());

        sheet.showContent(null);

        assertEquals(
                "Clearing sheet content on desktop must not leave the view in DESKTOP_FALLBACK.",
                SheetLayoutMode.STANDARD,
                sheet.getView().getSheetLayoutMode());
        assertEquals(
                "Fallback shadow must remain hidden when no content is shown.",
                View.GONE,
                sheet.getView().findViewById(R.id.desktop_fallback_shadow).getVisibility());
        assertEquals(
                "Desktop bottom margin must be removed when content is cleared.",
                0,
                sheet.getContainerBottomMargin());
    }

    /**
     * Test that `shouldDragSheet` safely handles null events, delegates to
     * `BottomSheetContent.canDragSheet` when present, returns false if `mToolbarHolder` has height
     * 0 and content cannot drag sheet, and checks `mToolbarHolder` bounds when `mToolbarHolder` has
     * non-zero height.
     */
    @Test
    public void testShouldDragSheet() {
        // When motion event is null, should return false safely.
        assertFalse(mBottomSheet.shouldDragSheet(null));

        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 100, 50, 0);
        View toolbarHolder =
                mBottomSheet.getView().findViewById(R.id.bottom_sheet_toolbar_container);

        // When sheet content is null and toolbar height is 0, should return false.
        toolbarHolder.layout(0, 0, SHEET_CONTAINER_WIDTH, 0);
        assertFalse(mBottomSheet.shouldDragSheet(event));

        doReturn(new View(mActivity)).when(mSheetContent).getContentView();
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);
        mBottomSheet.showContent(mSheetContent);

        // When content allows dragging via canDragSheet, shouldDragSheet should be true.
        doReturn(true).when(mSheetContent).canDragSheet(event);
        assertTrue(mBottomSheet.shouldDragSheet(event));

        // When content canDragSheet returns false and toolbar height is 0, should return false.
        doReturn(false).when(mSheetContent).canDragSheet(event);
        toolbarHolder.layout(0, 0, SHEET_CONTAINER_WIDTH, 0);
        assertFalse(mBottomSheet.shouldDragSheet(event));

        // When content canDragSheet returns false and toolbar has height 100 with event rawY 50,
        // should return true based on toolbar.
        toolbarHolder.layout(0, 0, SHEET_CONTAINER_WIDTH, 100);
        assertTrue(mBottomSheet.shouldDragSheet(event));

        // When event rawY is 150 (below toolbar height 100), should return false.
        MotionEvent eventBelow = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 100, 150, 0);
        assertFalse(mBottomSheet.shouldDragSheet(eventBelow));
    }

    @Test
    public void testResizeContentPaddingBottomResetAfterKeyboardTransition() {
        SettableNonNullObservableSupplier<Integer> edgeToEdgeBottomInsetSupplier =
                ObservableSuppliers.createNonNull(24);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(edgeToEdgeBottomInsetSupplier);

        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.7f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        View decorView = mActivity.getWindow().getDecorView();
        decorView.layout(0, 0, SHEET_CONTAINER_WIDTH, 800);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 800);

        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        doReturn(insets).when(mInsetObserver).getLastRawWindowInsets();
        doReturn(Insets.of(0, 0, 0, 24)).when(insets).getInsets(anyInt());

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);

        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertFalse(mBottomSheet.isSmallScreen());
        assertEquals(0, contentContainer.getPaddingBottom());

        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();
        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        // Simulate keyboard opening: container shrinks to 300dp so isSmallScreen becomes true
        // (flipping isFullHeightResizeContent() from true to false), and mContainerHeight (300)
        // equals mVisibleViewportRect.height() (800 - 500 = 300).
        mKeyboardInsetSupplier.set(500);
        doReturn(Insets.of(0, 0, 0, 500)).when(insets).getInsets(anyInt());
        listener.onStart(imeAnimation, null);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 300);

        assertTrue(mBottomSheet.isSmallScreen());
        assertEquals(300, mBottomSheet.getVisibleViewportRectForTesting().height());
        assertEquals(
                "Padding bottom should be 0 while keyboard is showing when container height"
                        + " equals visible viewport height.",
                0,
                contentContainer.getPaddingBottom());

        // Simulate keyboard dismissing: before container relayouts, isSmallScreen is still true
        // while keyboard inset is 0, so edge-to-edge bottom inset (24) applies to paddingBottom.
        // Then container expands back to 800dp so isSmallScreen returns to false
        // (flipping isFullHeightResizeContent() back to true), resetting paddingBottom to 0.
        mKeyboardInsetSupplier.set(0);
        doReturn(Insets.of(0, 0, 0, 24)).when(insets).getInsets(anyInt());
        listener.onEnd(imeAnimation);
        assertEquals(24, contentContainer.getPaddingBottom());
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 800);

        assertFalse(mBottomSheet.isSmallScreen());
        assertEquals(
                "Padding bottom should be reset to 0 after keyboard hides when"
                        + " isFullHeightResizeContent() is true again.",
                0,
                contentContainer.getPaddingBottom());
    }

    @Test
    public void testPointerIcon_ShowsHandOnHandlebarInDesktopMode_ShowsArrowOnSheet() {
        BottomSheetCoordinator coordinator = buildSheet(/* isLargeFormFactor= */ true);
        BottomSheetView sheet = coordinator.getView();

        BottomSheetContent desktopContent = mock(BottomSheetContent.class);
        when(desktopContent.getSheetType()).thenReturn(new BottomSheetType.Builder().build());
        when(desktopContent.supportsLargeFormFactor()).thenReturn(true);
        when(desktopContent.showHandlebar()).thenReturn(true);
        when(desktopContent.getToolbarView()).thenReturn(new View(mActivity));
        when(desktopContent.getContentView()).thenReturn(new View(mActivity));

        coordinator.showContent(desktopContent);

        ImageView handlebar = sheet.getHandlebarForTesting();
        assertNotNull("Handlebar view should be present in large form factor mode", handlebar);
        assertEquals(
                "Handlebar should be visible when showHandlebar() is true",
                View.VISIBLE,
                handlebar.getVisibility());

        PointerIcon handIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_HAND);
        PointerIcon arrowIcon = PointerIcon.getSystemIcon(mActivity, PointerIcon.TYPE_DEFAULT);

        assertEquals(
                "On desktop the handlebar should show the hand pointer",
                handIcon,
                handlebar.getPointerIcon());

        // Hovering over the sheet shows the arrow, so a hand pointer from the page behind the
        // sheet does not stick.
        MotionEvent hoverInsideSheet =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_MOVE, 100, 50, 0);
        hoverInsideSheet.setSource(InputDevice.SOURCE_MOUSE);
        assertEquals(
                "Hovering over the sheet should show the arrow pointer",
                arrowIcon,
                sheet.onResolvePointerIcon(hoverInsideSheet, 0));

        // Above the top edge of the sheet, the sheet does not force the arrow.
        MotionEvent hoverAboveSheet =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_MOVE, 100, -50, 0);
        hoverAboveSheet.setSource(InputDevice.SOURCE_MOUSE);
        assertNull(
                "Hovering above the sheet should not force the arrow pointer",
                sheet.onResolvePointerIcon(hoverAboveSheet, 0));

        // A pointer already chosen inside the sheet wins over the arrow.
        sheet.setPointerIcon(handIcon);
        assertEquals(
                "A pointer already chosen inside the sheet should win over the arrow",
                handIcon,
                sheet.onResolvePointerIcon(hoverInsideSheet, 0));
        sheet.setPointerIcon(null);

        // Replacing the content with content that does not use the desktop layout removes the
        // hand pointer from the handlebar of the same sheet.
        BottomSheetContent phoneStyleContent = mock(BottomSheetContent.class);
        when(phoneStyleContent.getSheetType()).thenReturn(new BottomSheetType.Builder().build());
        when(phoneStyleContent.supportsLargeFormFactor()).thenReturn(false);
        when(phoneStyleContent.showHandlebar()).thenReturn(true);
        when(phoneStyleContent.getToolbarView()).thenReturn(new View(mActivity));
        when(phoneStyleContent.getContentView()).thenReturn(new View(mActivity));
        coordinator.showContent(phoneStyleContent);
        assertNull(
                "The handlebar should drop the hand pointer for content without the desktop layout",
                handlebar.getPointerIcon());
    }

    private static MotionEvent createMouseScrollEvent(float x, float y) {
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_SCROLL, x, y, 0);
        event.setSource(InputDevice.SOURCE_MOUSE);
        return event;
    }

    @Test
    public void testGenericMotionEvent_ConsumedInsideSheet_PassesThroughAtOrAboveTopEdge() {
        // A mouse wheel scroll arrives as a generic motion event.
        assertTrue(
                "A mouse scroll inside the sheet should be consumed so the page behind ignores it",
                mBottomSheet.getView().dispatchGenericMotionEvent(createMouseScrollEvent(100, 50)));
        assertFalse(
                "A mouse scroll exactly on the top edge of the sheet should pass through",
                mBottomSheet.getView().dispatchGenericMotionEvent(createMouseScrollEvent(100, 0)));
        assertFalse(
                "A mouse scroll above the sheet should pass through",
                mBottomSheet
                        .getView()
                        .dispatchGenericMotionEvent(createMouseScrollEvent(100, -10)));
    }

    @Test
    public void testNullContent_ReportsExceptionAndHidesSheet() {
        BottomSheetCoordinator.setExceptionReporter(mExceptionReporter);
        ResettersForTesting.register(() -> BottomSheetCoordinator.setExceptionReporter(null));

        // Open the sheet with content first, so that ending up hidden is a real change.
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getSheetHalfHeightAccessibilityStringId())
                .thenReturn(android.R.string.ok);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);
        assertEquals(
                "The sheet should start open at HALF",
                SheetState.HALF,
                mBottomSheet.getSheetState());
        assertNotEquals(
                "The open sheet should sit above its hidden position",
                mBottomSheet.getSheetHeightForState(SheetState.HIDDEN),
                mBottomSheet.getCurrentOffsetPx(),
                MathUtils.EPSILON);

        // The content goes away while the sheet is still open.
        mBottomSheet.showContent(null);
        assertNull("Sheet content should now be null", mBottomSheet.getCurrentSheetContent());
        assertEquals(
                "Removing the content alone should not close the sheet",
                SheetState.HALF,
                mBottomSheet.getSheetState());

        // Asking the sheet to move to an open state with no content reports the problem and
        // closes the sheet instead.
        mBottomSheet.setSheetState(SheetState.FULL, false);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<Throwable> captor = ArgumentCaptor.forClass(Throwable.class);
        verify(mExceptionReporter).onResult(captor.capture());
        assertTrue(
                "Reported exception message should reference bug 1126872",
                captor.getValue().getMessage().contains("1126872"));
        assertEquals(
                "Sheet should be hidden after being asked to open with no content",
                SheetState.HIDDEN,
                mBottomSheet.getSheetState());
        assertEquals(
                "Sheet should be at its hidden position after being asked to open with no content",
                mBottomSheet.getSheetHeightForState(SheetState.HIDDEN),
                mBottomSheet.getCurrentOffsetPx(),
                MathUtils.EPSILON);
    }

    @Test
    public void testSetSheetOffsetFromBottom_SkipsRedundantEventsWhenTranslationUnchanged() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);

        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);
        assertEquals(76f, mBottomSheet.getView().getTranslationY(), 0.0f);

        mBottomSheet.addObserver(mBottomSheetObserver);

        // Repeating the identical 100f offset while already open with unchanged translation and
        // container height must be a no-op and not dispatch a redundant notification.
        mBottomSheet.setSheetOffsetFromBottom(100f, StateChangeReason.SWIPE);
        verify(mBottomSheetObserver, never()).onSheetOffsetChanged(anyFloat(), anyFloat());

        // Moving to 150f changes translationY from 76f to 26f and dispatches the new offset.
        mBottomSheet.setSheetOffsetFromBottom(150f, StateChangeReason.SWIPE);
        assertEquals(26f, mBottomSheet.getView().getTranslationY(), 0.0f);
        verify(mBottomSheetObserver).onSheetOffsetChanged(150f / 200f, 150f);
    }

    @Test
    public void testOnLayoutChange_UpdatesTranslationAndNotifiesWhenBottomInsetChanges() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 200);
        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 0));

        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);
        assertEquals(100f, mBottomSheet.getView().getTranslationY(), 0.0f);

        mBottomSheet.addObserver(mBottomSheetObserver);

        // When edge-to-edge bottom inset changes and a layout pass occurs on mSheetContainer,
        // updateContentContainerHeight() must not prematurely mutate SHEET_TRANSLATION_Y before
        // setSheetState(getSheetState(), false) runs, so setSheetOffsetFromBottom detects the
        // translation change (100f -> 76f) and dispatches onSheetOffsetChanged.
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);
        mSheetContainer.requestLayout();
        RobolectricUtil.measureAndLayout(
                mSheetContainer, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(76f, mBottomSheet.getView().getTranslationY(), 0.0f);
        verify(mBottomSheetObserver).onSheetOffsetChanged(0.5f, 100f);
    }

    @Test
    public void testContainerLayoutChange_KeyboardRevertDoesNotSnapToFullBeforeRestoringHalf() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        mKeyboardInsetSupplier.set(150);
        BottomSheetCoordinator.setSmallScreenForTesting(true);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 50);
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());

        mBottomSheet.addObserver(mBottomSheetObserver);

        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
        verify(mBottomSheetObserver).onSheetOffsetChanged(0.5f, SHEET_CONTAINER_HEIGHT * 0.5f);
        verify(mBottomSheetObserver, never())
                .onSheetOffsetChanged(1.0f, (float) SHEET_CONTAINER_HEIGHT);
    }

    @Test
    public void testContainerLayoutChange_KeyboardRevertAtHalfOffset_DoesNotSnapToFull() {
        setupBottomSheetForKeyboardTest();
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        WindowInsetsAnimationCompat imeAnimation =
                new WindowInsetsAnimationCompat(WindowInsetsCompat.Type.ime(), null, 50);
        listener.onPrepare(imeAnimation);

        // Keyboard shows without shrinking container into small-screen mode, so sheet stays at
        // HALF (offset = 100f).
        mKeyboardInsetSupplier.set(80);
        listener.onStart(imeAnimation, null);
        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
        assertEquals(SHEET_CONTAINER_HEIGHT * 0.5f, mBottomSheet.getCurrentOffsetPx(), 0.0f);

        mBottomSheet.addObserver(mBottomSheetObserver);

        // Keyboard hides and layout change triggers maybeRevertStateOnLayoutChange() while offset
        // is already at halfHeight (100f). It must stay at HALF without snapping to FULL first.
        mKeyboardInsetSupplier.set(0);
        listener.onEnd(imeAnimation);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);

        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());
        verify(mBottomSheetObserver, never())
                .onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        verify(mBottomSheetObserver, never())
                .onSheetOffsetChanged(1.0f, (float) SHEET_CONTAINER_HEIGHT);
    }

    @Test
    public void testOnSheetContentChanged_UpdatesLayoutModeAndWidthBeforeWrappingContent() {
        int containerHeight = 800;
        BottomSheetCoordinator sheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ true, containerHeight);

        // Start in DESKTOP_FALLBACK mode at FULL height.
        BottomSheetContent fallbackContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        sheet.showContent(fallbackContent);
        sheet.setSheetState(SheetState.FULL, false);
        assertEquals(SheetLayoutMode.DESKTOP_FALLBACK, sheet.getView().getSheetLayoutMode());

        int[] recordedMeasureDims = new int[2];
        int[] recordedSheetState = new int[2];
        View wrapView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        if (recordedMeasureDims[0] == 0) {
                            recordedMeasureDims[0] = MeasureSpec.getSize(widthMeasureSpec);
                            recordedMeasureDims[1] = MeasureSpec.getSize(heightMeasureSpec);
                            recordedSheetState[0] = sheet.getView().getSheetLayoutMode();
                            recordedSheetState[1] = sheet.getView().getLayoutParams().width;
                        }
                        setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), 250);
                    }
                };

        BottomSheetContent popupWrapContent =
                buildContent(
                        /* supportsLargeFormFactor= */ true,
                        HeightMode.DISABLED,
                        HeightMode.WRAP_CONTENT);
        when(popupWrapContent.getContentView()).thenReturn(wrapView);

        sheet.showContent(popupWrapContent);

        int expectedPopupWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_large_form_factor_width);
        int expectedPopupMaxHeight =
                containerHeight
                        - mActivity
                                .getResources()
                                .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        assertEquals(
                "SheetLayoutMode must be DESKTOP_POPUP when WRAP_CONTENT view is measured.",
                SheetLayoutMode.DESKTOP_POPUP,
                recordedSheetState[0]);
        assertEquals(
                "Sheet layout width must be updated before WRAP_CONTENT view is measured.",
                expectedPopupWidth,
                recordedSheetState[1]);
        assertEquals(
                "WRAP_CONTENT view must be measured with DESKTOP_POPUP width on first pass.",
                expectedPopupWidth,
                recordedMeasureDims[0]);
        assertEquals(
                "WRAP_CONTENT view must be measured with DESKTOP_POPUP max height on first pass.",
                expectedPopupMaxHeight,
                recordedMeasureDims[1]);
    }

    @Test
    public void testContainerLayoutChange_PromotesHalfToFullBeforeNotifyingContainerSizeChanged() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.DEFAULT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.HALF, false);
        assertEquals(SheetState.HALF, mBottomSheet.getSheetState());

        mBottomSheet.addObserver(mBottomSheetObserver);

        BottomSheetCoordinator.setSmallScreenForTesting(true);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 50);

        InOrder inOrder = inOrder(mBottomSheetObserver);
        inOrder.verify(mBottomSheetObserver)
                .onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
        inOrder.verify(mBottomSheetObserver).onContainerSizeChanged(SHEET_CONTAINER_WIDTH, 50);
        assertEquals(SheetState.FULL, mBottomSheet.getSheetState());
    }

    @Test
    public void
            testContainerLayoutChange_FullStateResizeUpdatesVerticalLayoutWhenTranslationUnchanged() {
        // 1. On standard mobile in SheetState.FULL, when WindowInsets change bottomInset
        // for a wrap-content sheet without changing translationY, CONTENT_BOTTOM_PADDING must
        // still be updated.
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, SHEET_CONTAINER_HEIGHT);
        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, 0));

        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.WRAP_CONTENT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        View contentView = new View(mActivity);
        contentView.setMinimumHeight(SHEET_CONTAINER_HEIGHT);
        when(mSheetContent.getContentView()).thenReturn(contentView);
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.FULL, false);
        View mobileContentContainer =
                mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(0, mobileContentContainer.getPaddingBottom());

        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 48);
        mSheetContainer.requestLayout();
        RobolectricUtil.measureAndLayout(
                mSheetContainer, SHEET_CONTAINER_WIDTH, SHEET_CONTAINER_HEIGHT);
        assertEquals(48, mobileContentContainer.getPaddingBottom());

        // 2. On LFF DESKTOP_POPUP in SheetState.FULL, translationY equals mDesktopBottomMargin
        // regardless of containerHeight. Resizing the container must still update the LFF
        // container and background heights via updateContentContainerHeight().
        BottomSheetCoordinator lffSheet =
                buildSheetWithContainerHeight(/* isLargeFormFactor= */ true, 800);
        View bgView = lffSheet.getView().findViewById(R.id.background);
        View lffContentContainer = lffSheet.getView().findViewById(R.id.bottom_sheet_content);
        BottomSheetContent popupContent =
                buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f);
        lffSheet.showContent(popupContent);
        lffSheet.setSheetState(SheetState.FULL, false);

        int desktopBottomMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_desktop_bottom_margin);
        assertEquals(800 - desktopBottomMargin, bgView.getLayoutParams().height);
        assertEquals(800 - desktopBottomMargin, lffContentContainer.getLayoutParams().height);

        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 1000);
        assertEquals(1000 - desktopBottomMargin, bgView.getLayoutParams().height);
        assertEquals(1000 - desktopBottomMargin, lffContentContainer.getLayoutParams().height);
    }

    /**
     * Verifies that when `mSheetContainer` resizes across
     * `R.dimen.bottom_sheet_narrow_width_threshold` in either direction (wide to narrow or narrow
     * to wide), `onContainerLayoutChange` synchronously remeasures and lays out `mSheetContainer`
     * within the same layout pass so `BottomSheetView`, its content view, and its horizontal
     * centering update immediately.
     */
    @Test
    public void testContainerLayoutChange_UpdatesSheetWidthAndTranslation() {
        int narrowSheetWidth =
                mActivity.getResources().getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width);
        int wideContainerWidth =
                mActivity
                                .getResources()
                                .getDimensionPixelSize(R.dimen.bottom_sheet_narrow_width_threshold)
                        + 400;
        int narrowContainerWidth = narrowSheetWidth - 100;
        int containerHeight = 800;

        BottomSheetCoordinator sheet = buildSheetWithRealViews(wideContainerWidth, containerHeight);
        FrameLayout contentView = new FrameLayout(mActivity);
        contentView.setLayoutParams(
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        View childButton = new View(mActivity);
        childButton.setLayoutParams(
                new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 48));
        contentView.addView(childButton);

        BottomSheetContent content = buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(content.getContentView()).thenReturn(contentView);
        sheet.showContent(content);
        sheet.setSheetState(SheetState.HALF, false);

        measureAndLayoutContainer(wideContainerWidth, containerHeight);

        assertEquals(narrowSheetWidth, sheet.getView().getWidth());
        assertEquals(narrowSheetWidth, contentView.getWidth());
        assertEquals(narrowSheetWidth, childButton.getWidth());
        assertEquals(
                (wideContainerWidth - narrowSheetWidth) / 2f,
                sheet.getView().getTranslationX(),
                MathUtils.EPSILON);

        // 1. Shrink from wide container to narrow container. `onContainerLayoutChange()`
        // synchronously remeasures and lays out `mSheetContainer`, updating `mView` and its
        // children to `narrowContainerWidth` within the same layout pass.
        measureAndLayoutContainer(narrowContainerWidth, containerHeight);

        assertFalse(mSheetContainer.isLayoutRequested());
        assertFalse(sheet.getView().isLayoutRequested());
        assertEquals(narrowContainerWidth, sheet.getView().getWidth());
        assertEquals(narrowContainerWidth, contentView.getWidth());
        assertEquals(narrowContainerWidth, childButton.getWidth());
        assertEquals(0f, sheet.getView().getTranslationX(), MathUtils.EPSILON);

        // 2. Expand back from narrow container to wide container. `BottomSheetView` and its
        // children clamp back to `narrowSheetWidth` and center horizontally.
        measureAndLayoutContainer(wideContainerWidth, containerHeight);

        assertFalse(mSheetContainer.isLayoutRequested());
        assertFalse(sheet.getView().isLayoutRequested());
        assertEquals(narrowSheetWidth, sheet.getView().getWidth());
        assertEquals(narrowSheetWidth, contentView.getWidth());
        assertEquals(narrowSheetWidth, childButton.getWidth());
        assertEquals(
                (wideContainerWidth - narrowSheetWidth) / 2f,
                sheet.getView().getTranslationX(),
                MathUtils.EPSILON);
    }

    /**
     * Verifies that `onContainerLayoutChange` does not trigger a nested relayout on
     * `mSheetContainer` when `mView` is detached or has no pending layout request.
     */
    @Test
    public void testContainerLayoutChange_NoRedundantRelayout() {
        int containerWidth = 500;
        int containerHeight = 800;
        BottomSheetCoordinator sheet = buildSheetWithRealViews(containerWidth, containerHeight);

        int[] containerLayoutCount = new int[1];
        mSheetContainer.addOnLayoutChangeListener(
                (v, l, t, r, b, ol, ot, or, ob) -> containerLayoutCount[0]++);

        // 1. When no content is shown, `mView` is detached from `mSheetContainer` while still
        // having a pending layout request. Resizing `mSheetContainer` must not trigger a nested
        // relayout (listener dispatches once).
        assertNull(sheet.getView().getParent());
        assertTrue(sheet.getView().isLayoutRequested());
        containerLayoutCount[0] = 0;
        measureAndLayoutContainer(containerWidth + 100, containerHeight);
        assertEquals(1, containerLayoutCount[0]);

        // 2. When content is shown and already laid out at the current container size, a forced
        // layout pass with unchanged dimensions must not trigger a nested relayout.
        BottomSheetContent content = buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        sheet.showContent(content);
        sheet.setSheetState(SheetState.HALF, false);
        measureAndLayoutContainer(containerWidth + 100, containerHeight);
        assertFalse(sheet.getView().isLayoutRequested());

        containerLayoutCount[0] = 0;
        ViewUtils.requestLayout(
                mSheetContainer,
                "BottomSheetCoordinatorUnitTest.testContainerLayoutChange_NoRedundantRelayout");
        measureAndLayoutContainer(containerWidth + 100, containerHeight);
        assertEquals(1, containerLayoutCount[0]);
    }

    @Test
    public void testSetSheetOffsetFromBottom_FixedRatioMobile_WithAndWithoutEdgeToEdge() {
        int navBarInset = 48;
        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, navBarInset));

        mActivity.getWindow().getDecorView().layout(0, 0, 1080, SHEET_CONTAINER_HEIGHT);
        BottomSheetContent content = buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        mBottomSheet.showContent(content);

        // Case A: Without Edge-to-Edge insets (non-E2E container bounds).
        // In non-E2E mode, the container is laid out above the navigation bar.
        int nonE2EContainerHeight = SHEET_CONTAINER_HEIGHT - navBarInset;
        measureAndLayoutContainer(1080, nonE2EContainerHeight);

        // PEEK state (e.g. offset = 60).
        mBottomSheet.setSheetState(SheetState.PEEK, false);
        mBottomSheet.setSheetOffsetFromBottom(60.0f, StateChangeReason.NONE);
        assertEquals(
                nonE2EContainerHeight - 60.0f,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // HALF state (e.g. offset = 100).
        mBottomSheet.setSheetState(SheetState.HALF, false);
        mBottomSheet.setSheetOffsetFromBottom(100.0f, StateChangeReason.NONE);
        assertEquals(
                nonE2EContainerHeight - 100.0f,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // FULL state (e.g. offset = 150).
        mBottomSheet.setSheetState(SheetState.FULL, false);
        mBottomSheet.setSheetOffsetFromBottom(150.0f, StateChangeReason.NONE);
        assertEquals(
                nonE2EContainerHeight - 150.0f,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // Case B: With Edge-to-Edge insets (e.g. 24px).
        // In E2E mode, container spans the full decor view.
        measureAndLayoutContainer(1080, SHEET_CONTAINER_HEIGHT);
        SettableNonNullObservableSupplier<Integer> e2eSupplier =
                ObservableSuppliers.createNonNull(24);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(e2eSupplier);

        // PEEK state with E2E.
        mBottomSheet.setSheetState(SheetState.PEEK, false);
        mBottomSheet.setSheetOffsetFromBottom(60.0f, StateChangeReason.NONE);
        assertEquals(
                SHEET_CONTAINER_HEIGHT - 60.0f - 24,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // HALF state with E2E.
        mBottomSheet.setSheetState(SheetState.HALF, false);
        mBottomSheet.setSheetOffsetFromBottom(100.0f, StateChangeReason.NONE);
        assertEquals(
                SHEET_CONTAINER_HEIGHT - 100.0f - 24,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // FULL state with E2E.
        mBottomSheet.setSheetState(SheetState.FULL, false);
        mBottomSheet.setSheetOffsetFromBottom(150.0f, StateChangeReason.NONE);
        assertEquals(
                SHEET_CONTAINER_HEIGHT - 150.0f - 24,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);
    }

    @Test
    public void testSetSheetOffsetFromBottom_TabletOrDesktopDoesNotLiftAboveSystemBars() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, SHEET_CONTAINER_HEIGHT);
        BottomSheetCoordinator sheet = buildSheet(/* isLargeFormFactor= */ true);
        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ true, 0.5f, HeightMode.WRAP_CONTENT);
        sheet.showContent(content);

        int navBarInset = 48;
        WindowInsetsCompat insets = mock(WindowInsetsCompat.class);
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        when(insets.getInsets(anyInt())).thenReturn(Insets.of(0, 0, 0, navBarInset));

        float currentOffset = 150.0f;
        sheet.setSheetOffsetFromBottom(currentOffset, StateChangeReason.NONE);
        // Tablet/desktop UI does not subtract the navigation bar inset from translationY.
        float expectedTranslationY = SHEET_CONTAINER_HEIGHT - currentOffset;
        assertEquals(expectedTranslationY, sheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    private static int calculateEffectiveSystemBarBottom(
            int decorHeight,
            int containerTopInWindow,
            int containerHeight,
            int rawSystemBarBottom) {
        int windowBottomGap = Math.max(0, decorHeight - (containerTopInWindow + containerHeight));
        return Math.max(0, rawSystemBarBottom - windowBottomGap);
    }

    @Test
    public void testWindowDecorVsSheetContainerLayoutGeometry() {
        int rawSystemBarBottom = 48;

        // 1. Non-E2E mode: The window manager sizes the container above the navigation bar,
        // leaving a bottom gap equal to the navigation bar height.
        int decorHeightNonE2E = 1000;
        int containerTopNonE2E = 0;
        int containerHeightNonE2E = 1000 - rawSystemBarBottom; // 952
        assertEquals(
                0,
                calculateEffectiveSystemBarBottom(
                        decorHeightNonE2E,
                        containerTopNonE2E,
                        containerHeightNonE2E,
                        rawSystemBarBottom));

        // 2. Edge-to-Edge mode: The container spans the entire window decor view, so the bottom gap
        // is 0 and the full system bar inset applies.
        int decorHeightE2E = 1000;
        int containerTopE2E = 0;
        int containerHeightE2E = 1000;
        assertEquals(
                rawSystemBarBottom,
                calculateEffectiveSystemBarBottom(
                        decorHeightE2E, containerTopE2E, containerHeightE2E, rawSystemBarBottom));

        // 3. Partial occlusion: The container extends partially into the system bar region.
        int containerHeightPartial = 980; // 20px gap remaining to decor bottom
        assertEquals(
                28, // 48 - 20 = 28px effective inset
                calculateEffectiveSystemBarBottom(
                        1000, 0, containerHeightPartial, rawSystemBarBottom));

        // 4. Container bottom matches or extends beyond decor bottom.
        assertEquals(
                rawSystemBarBottom,
                calculateEffectiveSystemBarBottom(1000, 0, 1050, rawSystemBarBottom));
    }

    @Test
    public void testSetSheetOffsetFromBottom_WrapContentLiftsAboveSystemBarsWhenEdgeToEdgeZero() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, SHEET_CONTAINER_HEIGHT);
        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.WRAP_CONTENT);
        mBottomSheet.showContent(content);

        int navBarInset = 48;
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(
                                WindowInsetsCompat.Type.systemBars(),
                                Insets.of(0, 0, 0, navBarInset))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        // In non-E2E mode (edge-to-edge supplier returns 0), content bottom padding is 0.
        assertEquals(0, mBottomSheet.getContentBottomPadding());

        float currentOffset = 150.0f;
        mBottomSheet.setSheetOffsetFromBottom(currentOffset, StateChangeReason.NONE);
        // In non-E2E mode, edge-to-edge inset is 0 so translationY does not double-subtract
        // navBarInset.
        float expectedTranslationY = SHEET_CONTAINER_HEIGHT - currentOffset;
        assertEquals(
                expectedTranslationY, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testWrapContent_CoversBottomControls_EdgeToEdgeBottomInset() {
        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);

        View contentView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), 124);
                    }
                };
        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.WRAP_CONTENT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn((float) HeightMode.DISABLED);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        when(mSheetContent.coversBottomControls()).thenReturn(true);
        when(mSheetContent.getContentView()).thenReturn(contentView);
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        mBottomSheet.showContent(mSheetContent);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        // Content view measured 124px (which includes 24px e2eBottomInset). Because the layout
        // bottom inset is 0 in FULL state when contentCoversBottomControls() is true, desired
        // height is 124px and translationY = 200 - 124 - 0 = 76f (leaving 124px visible on screen
        // with 0 bottom padding, while getEdgeToEdgeBottomInset() still returns 24px for safe-area
        // callers).
        assertEquals(24, mBottomSheet.getEdgeToEdgeBottomInset());
        assertEquals(124f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(76f, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);
        View mobileContentContainer =
                mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        assertEquals(0, mobileContentContainer.getPaddingBottom());
    }

    @Test
    public void
            testUpdateViewport_CoversBottomControls_ExcludesSystemBarAndEdgeToEdgeBottomInset() {
        verify(mInsetObserver)
                .addWindowInsetsAnimationListener(mInsetsAnimationListenerCaptor.capture());
        InsetObserver.WindowInsetsAnimationListener listener =
                mInsetsAnimationListenerCaptor.getValue();

        BottomSheetCoordinator.setSmallScreenForTesting(false);
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);

        View decorView = mActivity.getWindow().getDecorView();
        Rect defaultDisplayFrame = new Rect();
        decorView.getWindowVisibleDisplayFrame(defaultDisplayFrame);
        decorView.layout(0, 0, SHEET_CONTAINER_WIDTH, defaultDisplayFrame.bottom);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, defaultDisplayFrame.bottom);
        mBottomSheet.setSheetContainerForTesting(mSheetContainer);

        when(mSheetContent.getFullHeightRatio()).thenReturn((float) HeightMode.RESIZE_CONTENT);
        when(mSheetContent.getHalfHeightRatio()).thenReturn(0.5f);
        when(mSheetContent.getPeekHeight()).thenReturn(HeightMode.DEFAULT);
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        // Display-frame fallback (insets == null): e2eBottomInset is subtracted when
        // coversBottomControls() is false, and preserved when coversBottomControls() is true.
        doReturn(null).when(mInsetObserver).getLastRawWindowInsets();
        when(mSheetContent.coversBottomControls()).thenReturn(false);
        mBottomSheet.showContent(mSheetContent);
        listener.onStart(null, null);
        assertEquals(
                defaultDisplayFrame.bottom - 24,
                mBottomSheet.getVisibleViewportRectForTesting().bottom);

        when(mSheetContent.coversBottomControls()).thenReturn(true);
        listener.onStart(null, null);
        assertEquals(
                defaultDisplayFrame.bottom, mBottomSheet.getVisibleViewportRectForTesting().bottom);

        // WindowInsets path: navigationBars bottom inset (48) and e2eBottomInset (24) are
        // excluded from bottomInset when coversBottomControls() is true, while statusBars top
        // inset (30) is preserved.
        decorView.layout(0, 0, SHEET_CONTAINER_WIDTH, 800);
        mSheetContainer.layout(0, 0, SHEET_CONTAINER_WIDTH, 800);
        mBottomSheet.setSheetContainerForTesting(mSheetContainer);

        // In PEEK state, getEffectiveEdgeToEdgeBottomInset() still returns e2eBottomInset (24) so
        // the peek view remains lifted above the navigation bar.
        mBottomSheet.setSheetState(SheetState.PEEK, false);
        int peekHeight = mBottomSheet.getPeekHeightPx();
        assertEquals(
                800f - peekHeight - 24f,
                mBottomSheet.getView().getTranslationY(),
                MathUtils.EPSILON);

        // During a manual drag (shouldAnimate = false, SheetState.SCROLLING) from PEEK toward HALF,
        // getTargetOrCurrentState() resolves to FULL so getEffectiveEdgeToEdgeBottomInset() is 0.
        mBottomSheet.setSheetOffset(300f, /* shouldAnimate= */ false);
        assertEquals(SheetState.SCROLLING, mBottomSheet.getSheetState());
        assertEquals(800f - 300f, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);

        // When animating from PEEK to HALF (animate = true), target state is HALF before settle
        // animation frames run, so getEffectiveEdgeToEdgeBottomInset() is 0.
        mBottomSheet.setSheetState(SheetState.PEEK, false);
        mBottomSheet.setSheetState(SheetState.HALF, true);
        assertEquals(SheetState.HALF, mBottomSheet.getTargetSheetState());
        mBottomSheet.setSheetOffsetFromBottom(350f, BottomSheetController.StateChangeReason.NONE);
        assertEquals(800f - 350f, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);
        mBottomSheet.endAnimations();

        mBottomSheet.setSheetState(SheetState.FULL, false);

        WindowInsetsCompat windowInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 30, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 48))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 0))
                        .build();
        doReturn(windowInsets).when(mInsetObserver).getLastRawWindowInsets();
        listener.onStart(null, null);

        assertEquals(30, mBottomSheet.getVisibleViewportRectForTesting().top);
        assertEquals(800, mBottomSheet.getVisibleViewportRectForTesting().bottom);
        View contentContainer = mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        // At FULL (offset 800px), container height is clamped by visibleViewportRect.height()
        // (800 - 30 status bar = 770).
        assertEquals(770, contentContainer.getLayoutParams().height);

        // At an intermediate offset (500px), layout bottom inset is 0 when coversBottomControls()
        // is true, so translationY (300) + height (500) == 800 (bottom of the screen).
        mBottomSheet.setSheetOffsetFromBottom(500f, BottomSheetController.StateChangeReason.NONE);
        assertEquals(500, contentContainer.getLayoutParams().height);
        assertEquals(
                800f,
                mBottomSheet.getView().getTranslationY()
                        + contentContainer.getLayoutParams().height,
                MathUtils.EPSILON);

        // At HALF (400px), layout bottom inset is 0 so translationY (400) + height (400) == 800
        // (bottom of the screen).
        mBottomSheet.setSheetState(SheetState.HALF, false);
        assertEquals(400, contentContainer.getLayoutParams().height);
        assertEquals(
                800f,
                mBottomSheet.getView().getTranslationY()
                        + contentContainer.getLayoutParams().height,
                MathUtils.EPSILON);

        // When IME is visible, IME bottom inset (300) still reduces the viewport bottom.
        mBottomSheet.setSheetState(SheetState.FULL, false);
        WindowInsetsCompat imeInsets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 30, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.navigationBars(), Insets.of(0, 0, 0, 48))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 300))
                        .build();
        doReturn(imeInsets).when(mInsetObserver).getLastRawWindowInsets();
        listener.onStart(null, null);

        assertEquals(500, mBottomSheet.getVisibleViewportRectForTesting().bottom);
        assertEquals(470, contentContainer.getLayoutParams().height);
    }

    @Test
    public void testWrapContentMeasure_DoesNotSubtractStatusBarFromContentHeight() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 800);
        measureAndLayoutContainer(1080, 800);

        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 60, 0, 48))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        // Supply edge-to-edge bottom inset of 48px to test E2E bottom padding clearance.
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 48);

        int[] measuredMaxContentHeight = new int[1];
        View contentView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        measuredMaxContentHeight[0] = MeasureSpec.getSize(heightMeasureSpec);
                        setMeasuredDimension(
                                MeasureSpec.getSize(widthMeasureSpec),
                                View.resolveSize(2000, heightMeasureSpec));
                    }
                };

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.WRAP_CONTENT);
        when(content.showHandlebar()).thenReturn(true);
        when(content.getContentView()).thenReturn(contentView);

        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        ImageView handlebar = mBottomSheet.getView().getHandlebarForTesting();
        int handlebarHeight = handlebar.getMeasuredHeight();
        int bottomPadding = mBottomSheet.getContentBottomPadding();
        assertEquals(48, bottomPadding);

        int expectedMaxContentHeight = 800 - handlebarHeight - bottomPadding;
        assertEquals(expectedMaxContentHeight, measuredMaxContentHeight[0]);

        assertEquals(
                800 - bottomPadding,
                mBottomSheet.getSheetHeightForState(SheetState.FULL),
                MathUtils.EPSILON);
        assertEquals(0.0f, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);

        // Now verify with edge-to-edge bottom inset 0 (non-E2E mode), status bar 60px is isolated.
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 0);
        ViewUtils.requestLayout(
                mSheetContainer,
                "BottomSheetCoordinatorUnitTest."
                        + "testWrapContentMeasure_DoesNotSubtractStatusBarFromContentHeight");
        measureAndLayoutContainer(1080, 800);

        assertEquals(0, mBottomSheet.getContentBottomPadding());
        int expectedNonE2EMaxContentHeight = 800 - handlebarHeight;
        assertEquals(expectedNonE2EMaxContentHeight, measuredMaxContentHeight[0]);
    }

    @Test
    public void testWrapContentMeasure_NaturalHeightAccommodatedWithoutClipping() {
        final int containerHeight = 800;
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, containerHeight);
        measureAndLayoutContainer(1080, containerHeight);

        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 60, 0, 48))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 48);

        final int naturalContentHeight = 150;
        View contentView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        setMeasuredDimension(
                                MeasureSpec.getSize(widthMeasureSpec), naturalContentHeight);
                    }
                };

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.WRAP_CONTENT);
        when(content.showHandlebar()).thenReturn(true);
        when(content.getContentView()).thenReturn(contentView);

        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        ImageView handlebar = mBottomSheet.getView().getHandlebarForTesting();
        int handlebarHeight = handlebar.getMeasuredHeight();
        int bottomPadding = mBottomSheet.getContentBottomPadding();
        assertEquals(48, bottomPadding);

        int expectedDesiredHeight = naturalContentHeight + handlebarHeight;
        assertEquals(
                expectedDesiredHeight,
                mBottomSheet.getSheetHeightForState(SheetState.FULL),
                MathUtils.EPSILON);

        float expectedTranslationY =
                containerHeight - (naturalContentHeight + handlebarHeight) - bottomPadding;
        assertEquals(
                expectedTranslationY, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testWrapContentMeasure_LandscapeCompactViewportDoesNotCollapseToZero() {
        mActivity.getWindow().getDecorView().layout(0, 0, 800, 300);
        measureAndLayoutContainer(800, 300);

        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 60, 0, 48))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 48);

        int[] measuredMaxContentHeight = new int[1];
        View contentView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        measuredMaxContentHeight[0] = MeasureSpec.getSize(heightMeasureSpec);
                        setMeasuredDimension(
                                MeasureSpec.getSize(widthMeasureSpec),
                                View.resolveSize(100, heightMeasureSpec));
                    }
                };

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.WRAP_CONTENT);
        when(content.showHandlebar()).thenReturn(true);
        when(content.getContentView()).thenReturn(contentView);

        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        int bottomPadding = mBottomSheet.getContentBottomPadding();
        assertEquals(48, bottomPadding);

        assertTrue("maxContentHeight should be greater than 0", measuredMaxContentHeight[0] > 0);
        assertTrue(
                "Sheet full height should be greater than 0",
                mBottomSheet.getSheetHeightForState(SheetState.FULL) > 0);
        assertTrue("Content height should be greater than 0", contentView.getMeasuredHeight() > 0);
    }

    @Test
    public void testSetSheetOffsetFromBottom_EdgeToEdgeMode_BothSheetTypesLiftAboveSystemBars() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, SHEET_CONTAINER_HEIGHT);
        int e2eBottomInset = 24;
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> e2eBottomInset);

        float currentOffset = 150.0f;
        float expectedTranslationY = SHEET_CONTAINER_HEIGHT - currentOffset - e2eBottomInset;

        // 1. Wrap-content sheet in E2E mode lifts by edgeToEdgeBottomInset.
        BottomSheetContent wrapContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.WRAP_CONTENT);
        mBottomSheet.showContent(wrapContent);
        mBottomSheet.setSheetOffsetFromBottom(currentOffset, StateChangeReason.NONE);
        assertEquals(
                expectedTranslationY, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);

        // 2. Fixed-ratio sheet in E2E mode also lifts by edgeToEdgeBottomInset.
        BottomSheetContent fixedRatioContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        mBottomSheet.showContent(fixedRatioContent);
        mBottomSheet.setSheetOffsetFromBottom(currentOffset, StateChangeReason.NONE);
        assertEquals(
                expectedTranslationY, mBottomSheet.getView().getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void testUpdateVerticalLayout_DoesNotConflateStatusBarOrKeyboardIntoBottomInset() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 800);
        measureAndLayoutContainer(1080, 800);

        // Simulate a window with a 60px status bar at the top, a 48px nav bar at the bottom,
        // and a 100px keyboard.
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 60, 0, 48))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 100))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        mKeyboardInsetSupplier.set(100);

        // For fixed-ratio sheets in non-E2E mode:
        BottomSheetContent fixedContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        mBottomSheet.showContent(fixedContent);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        TouchRestrictingFrameLayout contentContainer =
                mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        // In non-E2E mode, edge-to-edge inset is 0, so content bottom padding is 0.
        assertEquals(0, contentContainer.getPaddingBottom());
        assertEquals(0, mBottomSheet.getContentBottomPadding());

        // Now enable Edge-to-Edge with a 148px bottom inset (48px nav bar + 100px keyboard):
        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 148);
        ViewUtils.requestLayout(
                mSheetContainer,
                "BottomSheetCoordinatorUnitTest."
                        + "testContentPaddingBottomExcludesVirtualKeyboardAndStatusBar");
        measureAndLayoutContainer(1080, 800);

        // Effective bottom inset is exactly the 48px system bar inset (148 - 100), not inflated
        // by status bar (60px) or keyboard (100px).
        assertEquals(48, contentContainer.getPaddingBottom());
        assertEquals(48, mBottomSheet.getContentBottomPadding());
        mKeyboardInsetSupplier.set(0);
    }

    @Test
    public void testWrapContent_RecomputesHeightAndOffsetOnLayoutChange() {
        final int[] desiredHeight = new int[] {100};
        final int[] measureCount = new int[] {0};
        View contentView =
                new View(mActivity) {
                    @Override
                    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                        measureCount[0]++;
                        setMeasuredDimension(
                                MeasureSpec.getSize(widthMeasureSpec),
                                View.resolveSize(desiredHeight[0], heightMeasureSpec));
                    }
                };

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.WRAP_CONTENT);
        when(content.showHandlebar()).thenReturn(false);
        when(content.getContentView()).thenReturn(contentView);

        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        assertEquals(100f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(100f, mBottomSheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        int initialMeasureCount = measureCount[0];

        desiredHeight[0] = 180;
        assertEquals(100f, mBottomSheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        assertEquals(initialMeasureCount, measureCount[0]);

        contentView.layout(0, 0, SHEET_CONTAINER_WIDTH, 180);
        mBottomSheet.endAnimations();

        assertEquals(180f, mBottomSheet.getCurrentOffsetPx(), MathUtils.EPSILON);
        assertEquals(180f, mBottomSheet.getSheetHeightForState(SheetState.FULL), MathUtils.EPSILON);
        assertEquals(initialMeasureCount + 1, measureCount[0]);
    }

    @Test
    public void testGetProjectedContentHeightForIme() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);

        // When sheet is hidden or no content, returns 0.
        assertEquals(0, mBottomSheet.getProjectedContentHeightForIme());

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.RESIZE_CONTENT);
        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        // 1. Non-Edge-to-Edge 3-button navigation (keyboard open: IME 800, navBar 100)
        WindowInsetsCompat insets3Btn =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 0, 0, 100))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets3Btn);
        // In FULL state with 800px IME on 2000px decor, handlebar height 0:
        // projected container height = 2000 - 800 = 1200.
        assertEquals(1200, mBottomSheet.getProjectedContentHeightForIme());

        // 2. In HALF state: 0.5 * 1200 = 600.
        mBottomSheet.setSheetState(SheetState.HALF, false);
        assertEquals(600, mBottomSheet.getProjectedContentHeightForIme());

        // 3. Small-screen: when screen is small, HALF state is disabled and promoted to FULL state!
        BottomSheetCoordinator.setSmallScreenForTesting(true);
        WindowInsetsCompat insetsLargeIme =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 1600))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsLargeIme);
        // Container height = 2000 - 1600 = 400. HALF is promoted to FULL -> 400.
        assertEquals(400, mBottomSheet.getProjectedContentHeightForIme());
        BottomSheetCoordinator.setSmallScreenForTesting(false);

        // 4. Keyboard dismissal: IME 0 returns unshrunk FULL height 2000.
        WindowInsetsCompat insetsDismiss =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 0))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsDismiss);
        mBottomSheet.setSheetState(SheetState.FULL, false);
        assertEquals(2000, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testGetProjectedContentHeightForIme_EdgeToEdgeShortIme_ConsumesImeInset() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);

        mBottomSheet.setEdgeToEdgeBottomInsetSupplierForTesting(() -> 24);

        BottomSheetContent content = buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(content.coversBottomControls()).thenReturn(true);
        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        // When drawing to the bottom edge and 0 < targetImeInsetPx <= systemBarBottomInset (50 <=
        // 100),
        // EdgeToEdgeControllerImpl consumes Type.ime() (Insets.NONE) alongside navigationBars(),
        // so root bottom padding is 0 and projected container height is full decor height (2000).
        WindowInsetsCompat insetsShortIme =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 50))
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 0, 0, 100))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsShortIme);
        assertEquals(2000, mBottomSheet.getProjectedContentHeightForIme());

        // When targetImeInsetPx > systemBarBottomInset (150 > 100), the IME height exceeds the
        // system bar,
        // so root bottom padding becomes 150 and projected content height is 2000 - 150 = 1850.
        WindowInsetsCompat insetsTallIme =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 150))
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 0, 0, 100))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsTallIme);
        assertEquals(1850, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testGetProjectedContentHeightForIme_TopInsetsAndCustomRatios() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.RESIZE_CONTENT);
        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        // 1. Non-zero systemBars.top: 100px status bar, 800px IME
        WindowInsetsCompat insetsWithTop =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.systemBars(), Insets.of(0, 100, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsWithTop);
        // Container height = 2000 - 100 (top) - 800 (IME) = 1100.
        assertEquals(1100, mBottomSheet.getProjectedContentHeightForIme());

        // 2. Custom getMaxResizeContentHeightRatio() = 0.85f
        when(content.getMaxResizeContentHeightRatio()).thenReturn(0.85f);
        // Container height = 1100. Max ratio cap: 0.85 * 1100 = 935.
        assertEquals(935, mBottomSheet.getProjectedContentHeightForIme());
        when(content.getMaxResizeContentHeightRatio()).thenReturn(MAX_HEIGHT_RATIO);

        // 3. No handlebar vs handlebar > 0 in non-RESIZE_CONTENT.
        assertEquals(1100, mBottomSheet.getProjectedContentHeightForIme());

        // For non-RESIZE_CONTENT, handlebar height IS subtracted.
        BottomSheetContent nonResizeContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(nonResizeContent.showHandlebar()).thenReturn(true);
        mBottomSheet.showContent(nonResizeContent);
        mBottomSheet.setSheetState(SheetState.FULL, false);
        ImageView handlebar = mBottomSheet.getView().getHandlebarForTesting();
        int handlebarHeight = handlebar.getMeasuredHeight();
        int expectedNonResize = 1100 - handlebarHeight;
        assertEquals(expectedNonResize, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testGetProjectedContentHeightForIme_EdgeToEdgeBottomMargin() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.RESIZE_CONTENT);
        when(content.coversBottomControls()).thenReturn(true);
        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);
        mBottomSheet.setBottomMargin(80);

        WindowInsetsCompat insetsIme =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insetsIme);
        // Bottom margin 80 is added to root padding: container height = 2000 - 800 - 80 = 1120.
        assertEquals(1120, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void
            testGetProjectedContentHeightForIme_ResizeContentWithHandlebar_SubtractsHandlebar() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);
        when(mInsetObserver.getLastRawWindowInsets())
                .thenReturn(new WindowInsetsCompat.Builder().build());

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, HeightMode.RESIZE_CONTENT);
        when(content.showHandlebar()).thenReturn(true);
        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.FULL, false);

        ImageView handlebar = mBottomSheet.getView().getHandlebarForTesting();
        int expectedPaddingTop =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_handlebar_padding_top);
        assertEquals(expectedPaddingTop, handlebar.getPaddingTop());
        assertEquals(0, handlebar.getPaddingBottom());
        int handlebarHeight = handlebar.getMeasuredHeight();
        assertTrue(handlebarHeight > 0);

        TouchRestrictingFrameLayout contentContainer =
                mBottomSheet.getView().findViewById(R.id.bottom_sheet_content);
        MarginLayoutParams contentParams = (MarginLayoutParams) contentContainer.getLayoutParams();
        assertEquals(handlebarHeight, contentParams.topMargin);
        assertEquals(2000 - handlebarHeight, contentParams.height);
        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        // In RESIZE_CONTENT mode, handlebar height is subtracted to match CONTENT_TOP_MARGIN.
        assertEquals(1200 - handlebarHeight, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testGetProjectedContentHeightForIme_LargeFormFactor_HalfState() {
        mActivity.getWindow().getDecorView().layout(0, 0, 1080, 2000);
        measureAndLayoutContainer(1080, 2000);

        BottomSheetCoordinator lffSheet = inflateAndAttachSheet(/* isLargeFormFactor= */ true);
        initSheet(lffSheet, /* isLargeFormFactor= */ true);
        BottomSheetContent lffContent =
                buildContent(/* supportsLargeFormFactor= */ true, 0.5f, 1.0f);
        lffSheet.showContent(lffContent);
        lffSheet.setSheetState(SheetState.HALF, false);

        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 0))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);

        // projectedContainerHeight = 2000 - desktopBottomMargin (24px) = 1976px.
        // projectedMaxSheetHeight = projectedContainerHeight - desktopBottomMargin (24px) = 1952px.
        // In HALF state, target height = 1952 * 0.5f = 976px.
        int expectedHeight = Math.round((2000 - 2 * lffSheet.getContainerBottomMargin()) * 0.5f);
        assertEquals(expectedHeight, lffSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testGetProjectedContentHeightForIme_AttachedContainer_NonConsumedTopInset() {
        int contentTop = setUpAttachedContainerHalfSheet(/* rootPaddingTop= */ 100);

        // Container height = 2000 - contentTop - 100 (root padding) - 800 (IME).
        int expected = Math.round(0.7f * (2000 - contentTop - 100 - 800));
        assertEquals(expected, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void
            testGetProjectedContentHeightForIme_AttachedContainer_PendingTopInsetBeforeLayout() {
        int contentTop = setUpAttachedContainerHalfSheet(/* rootPaddingTop= */ 0);

        // Omit a follow-up layout pass so containerLoc[1] - decorLoc[1] stays at contentTop and
        // BottomSheetMediator.getProjectedContainerHeight() applies the pending mTopMargin floor.
        mBottomSheet.onTopInsetChanged(contentTop + 100);

        int expected = Math.round(0.7f * (2000 - contentTop - 100 - 800));
        assertEquals(expected, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testGetProjectedContentHeightForIme_AttachedContainer_ConsumedTopInsetZeroMargin() {
        int contentTop = setUpAttachedContainerHalfSheet(/* rootPaddingTop= */ 0);

        // When root padding and topMargin are both 0, statusBars().top is not subtracted.
        int expected = Math.round(0.7f * (2000 - contentTop - 800));
        assertEquals(expected, mBottomSheet.getProjectedContentHeightForIme());
    }

    @Test
    public void testTopCornersRounded_ShowAtPeekFullWidthAndOptIn() {
        BottomSheetCoordinator sheet =
                buildSheetWithRealViews(/* initialWidth= */ 500, /* initialHeight= */ 1000);
        View background = sheet.getView().findViewById(R.id.background);
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        BottomSheetContent optOutContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(optOutContent.getPeekHeight()).thenReturn(SHEET_PEEK_HEIGHT);
        when(optOutContent.shouldRoundTopCornersAtPeek()).thenReturn(false);
        sheet.showContent(optOutContent);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ true);
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.setSheetState(SheetState.HALF, /* animate= */ false);
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.setSheetState(SheetState.PEEK, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());
        sheet.endAnimations();
        assertEquals(SheetState.PEEK, sheet.getSheetState());
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        BottomSheetContent optInContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(optInContent.getPeekHeight()).thenReturn(SHEET_PEEK_HEIGHT);
        when(optInContent.shouldRoundTopCornersAtPeek()).thenReturn(true);
        sheet.showContent(optInContent);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ false);
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        BottomSheetContent disabledPeekContent =
                buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(disabledPeekContent.getPeekHeight()).thenReturn(HeightMode.DISABLED);
        when(disabledPeekContent.shouldRoundTopCornersAtPeek()).thenReturn(false);
        sheet.showContent(disabledPeekContent);
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());
    }

    @Test
    public void testTopCornersRounded_DragAroundPeek_TracksOpenState() {
        BottomSheetCoordinator sheet =
                buildSheetWithRealViews(/* initialWidth= */ 500, /* initialHeight= */ 1000);
        BottomSheetContent content = buildContent(/* supportsLargeFormFactor= */ false, 0.5f, 1.0f);
        when(content.getPeekHeight()).thenReturn(SHEET_PEEK_HEIGHT);
        when(content.shouldRoundTopCornersAtPeek()).thenReturn(false);
        sheet.showContent(content);
        sheet.setSheetState(SheetState.PEEK, /* animate= */ true);

        View background = sheet.getView().findViewById(R.id.background);
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.setSheetOffset(40f, /* shouldAnimate= */ false);
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.setSheetOffset(120f, /* shouldAnimate= */ false);
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.setSheetOffset(100f, /* shouldAnimate= */ true);
        assertEquals(SheetState.PEEK, sheet.getTargetSheetState());
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(
                R.drawable.bottom_sheet_background,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.endAnimations();
        assertEquals(SheetState.PEEK, sheet.getSheetState());
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());

        sheet.setSheetState(SheetState.HIDDEN, /* animate= */ true);
        assertEquals(SheetState.SCROLLING, sheet.getSheetState());
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());
        sheet.endAnimations();
        assertEquals(SheetState.HIDDEN, sheet.getSheetState());
        assertEquals(
                R.drawable.bottom_sheet_background_square,
                Shadows.shadowOf(background.getBackground()).getCreatedFromResId());
    }

    @Test
    public void testShowContent_AppliesDelegateMarginBeforeOnSheetContentChangedAndNotifiesAfter() {
        when(mSheetContent.getContentView()).thenReturn(new View(mActivity));
        setupBottomSheetStrings(android.R.string.ok, android.R.string.ok);

        List<String> events = new ArrayList<>();
        BottomSheetMediator.SheetContainerDelegate delegate =
                new BottomSheetMediator.SheetContainerDelegate() {
                    @Override
                    public void setContainerMargins(@Px int topMargin, @Px int bottomMargin) {
                        var params = (MarginLayoutParams) mSheetContainer.getLayoutParams();
                        params.topMargin = topMargin;
                        params.bottomMargin = bottomMargin;
                        mSheetContainer.setLayoutParams(params);
                        events.add("delegate:" + topMargin + "," + bottomMargin);
                    }

                    @Override
                    public void setContainerClipToPadding(boolean clipToPadding) {}

                    @Override
                    public void setAncestorsUnclipped(boolean unclipped) {}

                    @Override
                    public void setContainerTranslationY(float translationY) {}
                };
        mBottomSheet.getMediatorForTesting().setSheetContainerDelegate(delegate);
        mBottomSheet.addObserver(
                new BottomSheetObserver() {
                    @Override
                    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
                        assertEquals(
                                40,
                                ((MarginLayoutParams) mSheetContainer.getLayoutParams())
                                        .bottomMargin);
                        assertEquals(40, mBottomSheet.getContainerBottomMargin());
                        events.add("onSheetContentChanged");
                    }

                    @Override
                    public void onContainerBottomMarginChanged(@Px int bottomMargin) {
                        events.add("onContainerBottomMarginChanged:" + bottomMargin);
                    }
                });

        mBottomSheet.setBottomMargin(40);
        mBottomSheet.showContent(mSheetContent);

        assertEquals(
                List.of(
                        "delegate:0,40",
                        "onContainerBottomMarginChanged:40",
                        "delegate:0,40",
                        "onSheetContentChanged"),
                events);
    }

    private int setUpAttachedContainerHalfSheet(int rootPaddingTop) {
        ((ViewGroup) mSheetContainer.getParent()).removeView(mSheetContainer);
        FrameLayout root = new FrameLayout(mActivity);
        root.setPadding(0, rootPaddingTop, 0, 0);
        mSheetContainer.setLayoutParams(
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        root.addView(mSheetContainer);
        mActivity.setContentView(root);

        View decorView = mActivity.getWindow().getDecorView();
        RobolectricUtil.measureAndLayout(decorView, 1080, 2000);

        BottomSheetContent content =
                buildContent(/* supportsLargeFormFactor= */ false, 0.7f, HeightMode.RESIZE_CONTENT);
        mBottomSheet.showContent(content);
        mBottomSheet.setSheetState(SheetState.HALF, false);

        WindowInsetsCompat insets =
                new WindowInsetsCompat.Builder()
                        .setInsets(WindowInsetsCompat.Type.statusBars(), Insets.of(0, 100, 0, 0))
                        .setInsets(WindowInsetsCompat.Type.ime(), Insets.of(0, 0, 0, 800))
                        .build();
        when(mInsetObserver.getLastRawWindowInsets()).thenReturn(insets);
        return ((View) root.getParent()).getTop();
    }
}
