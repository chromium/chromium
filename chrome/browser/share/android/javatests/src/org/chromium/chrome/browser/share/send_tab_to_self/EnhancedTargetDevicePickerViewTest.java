// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.share.send_tab_to_self;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.RelativeLayout;

import androidx.annotation.DimenRes;
import androidx.recyclerview.widget.RecyclerView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetListViewBase;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.sync_device_info.OsType;
import org.chromium.components.sync_device_info.RemoteDeviceInfo;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link EnhancedTargetDevicePickerView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class EnhancedTargetDevicePickerViewTest {
    private static final int CONTAINER_HEIGHT_PX = 2000;
    private static final int MAX_SHEET_HEIGHT_PX = 1600;
    private static final int MAX_SHEET_WIDTH_PX = 450;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Profile mProfile;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        when(mBottomSheetController.getMaxSheetWidth()).thenReturn(MAX_SHEET_WIDTH_PX);
        when(mBottomSheetController.requestShowContent(any(), any(Boolean.class))).thenReturn(true);
    }

    private EnhancedTargetDevicePickerView createViewWithDevices(
            int deviceCount, boolean isLargeFormFactorUiEnabled) {
        when(mBottomSheetController.isLargeFormFactorUiEnabled(any()))
                .thenReturn(isLargeFormFactorUiEnabled);
        when(mBottomSheetController.getMaxSheetHeight()).thenReturn(MAX_SHEET_HEIGHT_PX);
        when(mBottomSheetController.getContainerHeight()).thenReturn(CONTAINER_HEIGHT_PX);

        EnhancedTargetDevicePickerView view =
                new EnhancedTargetDevicePickerView(mActivity, mBottomSheetController);

        PropertyModel model = EnhancedTargetDevicePickerProperties.createDefaultModel();
        model.set(EnhancedTargetDevicePickerProperties.DISMISS_CALLBACK, reason -> {});
        new EnhancedTargetDevicePickerMediator(
                "https://example.com",
                "Example Title",
                createTargetDevices(deviceCount),
                mProfile,
                SupplierUtils.ofNull(),
                model,
                ShareEntryPoint.SHARE_SHEET);
        PropertyModelChangeProcessor.create(
                model, view, EnhancedTargetDevicePickerViewBinder::bind);
        model.set(EnhancedTargetDevicePickerProperties.VISIBLE, true);
        return view;
    }

    private static List<RemoteDeviceInfo> createTargetDevices(int deviceCount) {
        List<RemoteDeviceInfo> devices = new ArrayList<>();
        for (int i = 1; i <= deviceCount; i++) {
            devices.add(
                    new RemoteDeviceInfo(
                            "Device " + i,
                            "guid_" + i,
                            FormFactor.PHONE,
                            OsType.ANDROID,
                            "Active today"));
        }
        return devices;
    }

    /**
     * Tests that when the sheet enters `SheetState.SCROLLING` while settling toward
     * `SheetState.HALF` on phones, `mManageDevicesBlock` remains hidden and `sheet_item_list` is
     * immediately clamped to the half-state overflow height rather than snapping after the
     * animation finishes.
     */
    @Test
    public void testOnSheetStateChanged_scrollingToHalfOnPhone_clampsListAndHidesManageDevices() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 5, /* isLargeFormFactorUiEnabled= */ false);
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.HALF);

        view.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        assertEquals(View.GONE, view.mManageDevicesBlock.getVisibility());
        RecyclerView listView = view.getSheetItemListView();
        assertTrue(listView.isVerticalFadingEdgeEnabled());
        int scrollingClampedHeight = listView.getLayoutParams().height;
        assertTrue(scrollingClampedHeight > 0);

        // Once the animation settles at SheetState.HALF, the clamped list height must not snap.
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);

        assertEquals(View.GONE, view.mManageDevicesBlock.getVisibility());
        assertEquals(scrollingClampedHeight, listView.getLayoutParams().height);
    }

    /**
     * Tests that when the sheet enters `SheetState.SCROLLING` while settling toward
     * `SheetState.HALF` on desktop (`isLargeFormFactorUiEnabled` is `true`), `mManageDevicesBlock`
     * stays visible and `sheet_item_list` is immediately clamped so `mManageDevicesBlock` is not
     * crushed during the opening animation.
     */
    @Test
    public void testOnSheetStateChanged_scrollingToHalfOnDesktop_clampsListAndShowsManageDevices() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(/* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ true);
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.HALF);

        view.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.NONE);

        assertEquals(View.VISIBLE, view.mManageDevicesBlock.getVisibility());
        RecyclerView listView = view.getSheetItemListView();
        assertTrue(listView.isVerticalFadingEdgeEnabled());
        assertTrue(listView.getLayoutParams().height > 0);
    }

    /**
     * Tests that when the sheet enters `SheetState.SCROLLING` while settling toward
     * `SheetState.FULL`, `mManageDevicesBlock` becomes visible and the 4-device list expands to
     * `WRAP_CONTENT` without fading edges.
     */
    @Test
    public void testOnSheetStateChanged_scrollingToFull_expandsListAndShowsManageDevices() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ false);
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        assertEquals(View.GONE, view.mManageDevicesBlock.getVisibility());

        // Start settling animation from HALF to FULL.
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.FULL);
        view.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.SWIPE);

        assertEquals(View.VISIBLE, view.mManageDevicesBlock.getVisibility());
        RecyclerView listView = view.getSheetItemListView();
        assertFalse(listView.isVerticalFadingEdgeEnabled());
        assertEquals(ViewGroup.LayoutParams.WRAP_CONTENT, listView.getLayoutParams().height);
    }

    /**
     * Tests that an active user drag (`SheetState.SCROLLING` with `targetState == SheetState.NONE`)
     * resolves to `SheetState.FULL` so the sheet reveals `mManageDevicesBlock` and unclamps the
     * list while dragging upward.
     */
    @Test
    public void testOnSheetStateChanged_scrollingDuringUserDrag_treatsStateAsFull() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ false);
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);

        // Active user drag sets current state to SCROLLING and target state to NONE.
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.NONE);
        view.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.SWIPE);

        assertEquals(View.VISIBLE, view.mManageDevicesBlock.getVisibility());
        assertEquals(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                view.getSheetItemListView().getLayoutParams().height);
    }

    /**
     * Tests that closing the sheet from `SheetState.HALF` (`SheetState.SCROLLING` with `targetState
     * == SheetState.HIDDEN`) does not flash `mManageDevicesBlock` visible or unclamp the list
     * during the closing animation.
     */
    @Test
    public void testOnSheetStateChanged_scrollingToHiddenFromHalf_preservesHalfStateLayout() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 5, /* isLargeFormFactorUiEnabled= */ false);
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);

        int halfStateListHeight = view.getSheetItemListView().getLayoutParams().height;
        assertEquals(View.GONE, view.mManageDevicesBlock.getVisibility());
        assertTrue(halfStateListHeight > 0);

        // Animate closed from HALF to HIDDEN.
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.HIDDEN);
        view.onSheetStateChanged(SheetState.SCROLLING, StateChangeReason.SWIPE);

        assertEquals(View.GONE, view.mManageDevicesBlock.getVisibility());
        assertEquals(halfStateListHeight, view.getSheetItemListView().getLayoutParams().height);
    }

    /**
     * Tests that `getDesiredSheetHeightPx` and `getMaximumSheetHeightPx` re-measure
     * `mManageDevicesBlock` with `MeasureSpec.UNSPECIFIED` even when a prior constrained layout
     * pass crushed `mManageDevicesBlock` to a non-zero `AT_MOST` height on desktop.
     */
    @Test
    public void testGetDesiredSheetHeightPx_recoversFromClippedManageDevicesMeasurement() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(/* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ true);

        int expectedDesiredHeight = view.getDesiredSheetHeightPx();
        int expectedMaxHeight = view.getMaximumSheetHeightPx();
        int fullManageDevicesHeight = view.mManageDevicesBlock.getMeasuredHeight();
        assertTrue(fullManageDevicesHeight > 20);

        // Simulate a constrained parent layout pass that crushes mManageDevicesBlock to a non-zero
        // height of 15px (MeasureSpec.AT_MOST).
        int constrainedWidthSpec =
                View.MeasureSpec.makeMeasureSpec(MAX_SHEET_WIDTH_PX, View.MeasureSpec.AT_MOST);
        int constrainedHeightSpec = View.MeasureSpec.makeMeasureSpec(15, View.MeasureSpec.AT_MOST);
        view.mManageDevicesBlock.measure(constrainedWidthSpec, constrainedHeightSpec);
        assertEquals(15, view.mManageDevicesBlock.getMeasuredHeight());

        // Subsequent height calculations must re-measure with UNSPECIFIED and recover the full
        // unconstrained height rather than using the clipped 15px measurement.
        assertEquals(expectedDesiredHeight, view.getDesiredSheetHeightPx());
        assertEquals(expectedMaxHeight, view.getMaximumSheetHeightPx());
        assertEquals(fullManageDevicesHeight, view.mManageDevicesBlock.getMeasuredHeight());
    }

    /**
     * Tests that `onContainerSizeChanged` resolves `SheetState.SCROLLING` via `getTargetSheetState`
     * so resizing during an opening animation to `SheetState.HALF` preserves half-state visibility
     * and clamping.
     */
    @Test
    public void testOnContainerSizeChanged_scrollingToHalf_usesTargetHalfState() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 5, /* isLargeFormFactorUiEnabled= */ false);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.HALF);

        view.onContainerSizeChanged(/* width= */ 1080, /* height= */ 1800);

        assertEquals(View.GONE, view.mManageDevicesBlock.getVisibility());
        assertTrue(view.getSheetItemListView().isVerticalFadingEdgeEnabled());
        assertTrue(view.getSheetItemListView().getLayoutParams().height > 0);
    }

    /**
     * Tests that the content view layout change listener on desktop resolves `SheetState.SCROLLING`
     * via `getTargetSheetState` and clamps `sheet_item_list` when settling toward
     * `SheetState.HALF`.
     */
    @Test
    public void testOnLayoutChange_scrollingToHalfOnDesktop_clampsListForTargetHalfState() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(/* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ true);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.SCROLLING);
        when(mBottomSheetController.getTargetSheetState()).thenReturn(SheetState.HALF);

        // Trigger a layout pass with a height change on the content view.
        view.getContentView().layout(0, 0, MAX_SHEET_WIDTH_PX, 658);

        RecyclerView listView = view.getSheetItemListView();
        assertTrue(listView.isVerticalFadingEdgeEnabled());
        assertTrue(listView.getLayoutParams().height > 0);
    }

    /**
     * Tests that when `mSendButton` and `mManageDevicesBlock` have already been laid out
     * (`getWidth() > 0`), re-measuring their heights via `getDesiredSheetHeightPx` and
     * `getMaximumSheetHeightPx` uses `MeasureSpec.EXACTLY` with `getWidth()` so their
     * `getMeasuredWidth()` is not mutated to `AT_MOST` display or narrow text width.
     */
    @Test
    public void testGetDesiredSheetHeightPx_laidOutView_preservesExactWidth() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(/* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ true);

        int laidOutWidthPx = 418;
        view.mSendButton.layout(0, 0, laidOutWidthPx, 48);
        view.mManageDevicesBlock.layout(0, 48, laidOutWidthPx, 120);

        view.getDesiredSheetHeightPx();
        view.getMaximumSheetHeightPx();

        assertEquals(laidOutWidthPx, view.mSendButton.getMeasuredWidth());
        assertEquals(laidOutWidthPx, view.mManageDevicesBlock.getMeasuredWidth());
    }

    private void assertManageDevicesSpacing(
            EnhancedTargetDevicePickerView view,
            @DimenRes int dividerMarginResId,
            @DimenRes int linkMarginResId,
            @DimenRes int bottomPaddingResId) {
        Resources resources = mActivity.getResources();
        int dividerMarginPx =
                ((ViewGroup.MarginLayoutParams) view.mManageDevicesDivider.getLayoutParams())
                        .topMargin;
        int linkMarginPx =
                ((ViewGroup.MarginLayoutParams) view.mManageDevicesLink.getLayoutParams())
                        .topMargin;
        assertEquals(resources.getDimensionPixelSize(dividerMarginResId), dividerMarginPx);
        assertEquals(resources.getDimensionPixelSize(linkMarginResId), linkMarginPx);
        assertEquals(
                resources.getDimensionPixelSize(bottomPaddingResId),
                view.mBottomActionsBlock.getPaddingBottom());
    }

    /**
     * Tests that on phones, rotating between portrait and landscape dynamically switches between
     * standard and compact manage devices footer spacing.
     */
    @Test
    public void testManageDevicesSpacing_phonePortraitAndLandscape() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ false);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.FULL);
        view.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        assertManageDevicesSpacing(
                view,
                R.dimen.stts_sheet_margin,
                R.dimen.stts_manage_devices_top_margin,
                R.dimen.stts_sheet_margin);

        // Rotate phone to landscape: footer uses compact spacing in `SheetState.FULL`.
        mActivity.getResources().getConfiguration().orientation =
                Configuration.ORIENTATION_LANDSCAPE;
        view.onContainerSizeChanged(/* width= */ 1800, /* height= */ 1080);
        assertManageDevicesSpacing(
                view,
                R.dimen.stts_manage_devices_divider_top_margin_landscape,
                R.dimen.stts_manage_devices_top_margin_landscape,
                R.dimen.stts_bottom_actions_bottom_padding_landscape);

        // Rotate phone back to portrait: default spacing is restored.
        mActivity.getResources().getConfiguration().orientation =
                Configuration.ORIENTATION_PORTRAIT;
        view.onContainerSizeChanged(/* width= */ 1080, /* height= */ 1800);
        assertManageDevicesSpacing(
                view,
                R.dimen.stts_sheet_margin,
                R.dimen.stts_manage_devices_top_margin,
                R.dimen.stts_sheet_margin);
    }

    /**
     * Tests that tablets (`sw600dp-land`) and desktop (`isLargeFormFactorUiEnabled` is `true`) in
     * landscape orientation preserve the standard vertical footer spacing.
     */
    @Test
    @Config(qualifiers = "sw600dp-land")
    public void testManageDevicesSpacing_tabletAndDesktopLandscape_preservesDefaultSpacing() {
        EnhancedTargetDevicePickerView tabletView =
                createViewWithDevices(
                        /* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ false);
        tabletView.onSheetStateChanged(SheetState.FULL, StateChangeReason.SWIPE);
        assertManageDevicesSpacing(
                tabletView,
                R.dimen.stts_sheet_margin,
                R.dimen.stts_manage_devices_top_margin,
                R.dimen.stts_sheet_margin);

        EnhancedTargetDevicePickerView desktopView =
                createViewWithDevices(/* deviceCount= */ 4, /* isLargeFormFactorUiEnabled= */ true);
        desktopView.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        assertManageDevicesSpacing(
                desktopView,
                R.dimen.stts_sheet_margin,
                R.dimen.stts_manage_devices_top_margin,
                R.dimen.stts_sheet_margin);
    }

    private int getExpectedBuiltInHandlebarHeightPx(boolean isLargeFormFactorUiEnabled) {
        int layoutId =
                isLargeFormFactorUiEnabled ? R.layout.bottom_sheet_desktop : R.layout.bottom_sheet;
        View sheetView = LayoutInflater.from(mActivity).inflate(layoutId, /* root= */ null);
        View handlebar = sheetView.findViewById(R.id.handlebar);
        handlebar.measure(
                View.MeasureSpec.makeMeasureSpec(MAX_SHEET_WIDTH_PX, View.MeasureSpec.AT_MOST),
                View.MeasureSpec.makeMeasureSpec(MAX_SHEET_HEIGHT_PX, View.MeasureSpec.AT_MOST));
        int handlebarHeightPx = handlebar.getMeasuredHeight();
        assertTrue(handlebarHeightPx > 0);
        return handlebarHeightPx;
    }

    private static int getMeasuredHeightWithVerticalMargins(View view) {
        ViewGroup.LayoutParams params = view.getLayoutParams();
        int margins = 0;
        if (params instanceof ViewGroup.MarginLayoutParams marginParams) {
            margins = marginParams.topMargin + marginParams.bottomMargin;
        }
        return view.getMeasuredHeight() + margins;
    }

    private static int getMeasuredChildrenHeightPx(RecyclerView listView, int count) {
        int totalHeightPx = 0;
        for (int i = 0; i < count; i++) {
            totalHeightPx += getMeasuredHeightWithVerticalMargins(listView.getChildAt(i));
        }
        return totalHeightPx;
    }

    private static int getExpectedNonListHeightPx(
            EnhancedTargetDevicePickerView view,
            int expectedHandlebarHeightPx,
            boolean includeManageDevices) {
        View headerView = view.getContentView().findViewById(R.id.sheet_title);
        return expectedHandlebarHeightPx
                + getMeasuredHeightWithVerticalMargins(headerView)
                + view.mBottomActionsBlock.getPaddingTop()
                + getMeasuredHeightWithVerticalMargins(view.mSendButton)
                + view.mBottomActionsBlock.getPaddingBottom()
                + (includeManageDevices
                        ? getMeasuredHeightWithVerticalMargins(view.mManageDevicesBlock)
                        : 0);
    }

    private void setAvailableHeightPx(boolean isLargeFormFactorUiEnabled, int availableHeightPx) {
        if (isLargeFormFactorUiEnabled) {
            when(mBottomSheetController.getMaxSheetHeight()).thenReturn(availableHeightPx);
        } else {
            when(mBottomSheetController.getContainerHeight()).thenReturn(availableHeightPx);
        }
    }

    private void assertNonOverflowingBuiltInHandlebarHeight(
            boolean isLargeFormFactorUiEnabled, int expectedHandlebarHeightPx) {
        final int deviceCount = 2;
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(deviceCount, isLargeFormFactorUiEnabled);
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        RecyclerView listView = view.getSheetItemListView();
        assertFalse(listView.isVerticalFadingEdgeEnabled());
        assertEquals(ViewGroup.LayoutParams.WRAP_CONTENT, listView.getLayoutParams().height);
        assertEquals(deviceCount, listView.getChildCount());
        int expectedListHeightPx = getMeasuredChildrenHeightPx(listView, deviceCount);
        int expectedNonListHalfPx =
                getExpectedNonListHeightPx(
                        view, expectedHandlebarHeightPx, isLargeFormFactorUiEnabled);
        assertEquals(expectedNonListHalfPx + expectedListHeightPx, view.getDesiredSheetHeightPx());
    }

    private void assertBuiltInHandlebarHeightAndClamping(boolean isLargeFormFactorUiEnabled) {
        final int deviceCount = 5;
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(deviceCount, isLargeFormFactorUiEnabled);
        int expectedHandlebarHeightPx =
                getExpectedBuiltInHandlebarHeightPx(isLargeFormFactorUiEnabled);

        // Verify half-state initial list height and desired sheet height directly so neither
        // omits nor double-counts the built-in handlebar height.
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        int desiredSheetHeightPx = view.getDesiredSheetHeightPx();
        RecyclerView listView = view.getSheetItemListView();
        int halfClampedListHeightPx = listView.getLayoutParams().height;
        assertEquals(deviceCount, listView.getChildCount());
        int expectedInitialListHeightPx =
                getMeasuredChildrenHeightPx(
                        listView, BottomSheetListViewBase.MAX_FULLY_VISIBLE_LIST_ITEM_COUNT);
        View peekingChild =
                listView.getChildAt(BottomSheetListViewBase.MAX_FULLY_VISIBLE_LIST_ITEM_COUNT);
        int peekingTopMarginPx =
                peekingChild.getLayoutParams() instanceof ViewGroup.MarginLayoutParams marginParams
                        ? marginParams.topMargin
                        : 0;
        expectedInitialListHeightPx += peekingChild.getMeasuredHeight() / 2 + peekingTopMarginPx;
        assertEquals(expectedInitialListHeightPx, halfClampedListHeightPx);
        int expectedNonListHalfPx =
                getExpectedNonListHeightPx(
                        view, expectedHandlebarHeightPx, isLargeFormFactorUiEnabled);
        assertEquals(expectedNonListHalfPx + expectedInitialListHeightPx, desiredSheetHeightPx);

        int maxSheetHeightPx = view.getMaximumSheetHeightPx();
        int expectedNonListFullPx =
                getExpectedNonListHeightPx(
                        view, expectedHandlebarHeightPx, /* includeManageDevices= */ true);
        int expectedFullListHeightPx = getMeasuredChildrenHeightPx(listView, deviceCount);
        assertEquals(expectedNonListFullPx + expectedFullListHeightPx, maxSheetHeightPx);

        // Verify constrained half-state list clamping reserves room for the built-in handlebar
        // height.
        int tightHalfAvailableHeightPx = desiredSheetHeightPx - 50;
        assertTrue(tightHalfAvailableHeightPx > expectedNonListHalfPx);
        setAvailableHeightPx(isLargeFormFactorUiEnabled, tightHalfAvailableHeightPx);
        view.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        assertTrue(listView.isVerticalFadingEdgeEnabled());
        int tightHalfClampedListHeightPx = listView.getLayoutParams().height;
        assertEquals(
                expectedNonListHalfPx, tightHalfAvailableHeightPx - tightHalfClampedListHeightPx);

        // Verify full-state list clamping reserves room for the built-in handlebar height so
        // bottom actions are not clipped on constrained containers.
        int tightFullAvailableHeightPx = maxSheetHeightPx - 100;
        assertTrue(tightFullAvailableHeightPx > 0);
        setAvailableHeightPx(isLargeFormFactorUiEnabled, tightFullAvailableHeightPx);
        view.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        assertTrue(listView.isVerticalFadingEdgeEnabled());
        int fullClampedListHeightPx = listView.getLayoutParams().height;
        assertTrue(fullClampedListHeightPx > 0);
        assertEquals(expectedNonListFullPx, tightFullAvailableHeightPx - fullClampedListHeightPx);

        assertNonOverflowingBuiltInHandlebarHeight(
                isLargeFormFactorUiEnabled, expectedHandlebarHeightPx);
    }

    /**
     * Tests that the sheet opts into the framework's built-in handlebar and does not inflate a
     * custom drag handlebar inside its content layout.
     */
    @Test
    public void testUsesBuiltInHandlebar() {
        EnhancedTargetDevicePickerView view =
                createViewWithDevices(
                        /* deviceCount= */ 3, /* isLargeFormFactorUiEnabled= */ false);

        assertTrue(view.showHandlebar());

        ViewGroup contentView = (ViewGroup) view.getContentView();
        View sheetTitle = contentView.findViewById(R.id.sheet_title);
        assertEquals(sheetTitle, contentView.getChildAt(0));
        RelativeLayout.LayoutParams titleParams =
                (RelativeLayout.LayoutParams) sheetTitle.getLayoutParams();
        assertEquals(RelativeLayout.TRUE, titleParams.getRule(RelativeLayout.ALIGN_PARENT_TOP));
        assertEquals(0, titleParams.getRule(RelativeLayout.BELOW));
    }

    /**
     * Tests that desired (overflowing and non-overflowing) and maximum sheet heights, plus
     * constrained half- and full-state list clamping, account for the standard built-in handlebar
     * height on phones.
     */
    @Test
    public void testBuiltInHandlebarHeightAndClamping_phone() {
        assertBuiltInHandlebarHeightAndClamping(/* isLargeFormFactorUiEnabled= */ false);
    }

    /**
     * Tests that desired (overflowing and non-overflowing) and maximum sheet heights, plus
     * constrained half- and full-state list clamping, account for the desktop built-in handlebar
     * height on large form factor devices.
     */
    @Test
    public void testBuiltInHandlebarHeightAndClamping_desktop() {
        assertBuiltInHandlebarHeightAndClamping(/* isLargeFormFactorUiEnabled= */ true);
    }
}
