// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.tray;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.pm.ApplicationInfo;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;

import androidx.recyclerview.widget.RecyclerView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.LooperMode;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.util.ReflectionHelpers;
import org.robolectric.util.ReflectionHelpers.ClassParameter;

import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.download.DownloadStateModel;
import org.chromium.chrome.browser.download.R;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.Action;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.CompletionPopupCloseReason;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.offline_items_collection.LegacyHelpers;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.util.List;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link DownloadTrayCoordinator}'s popup lifecycle. */
@RunWith(BaseRobolectricTestRunner.class)
@LooperMode(LooperMode.Mode.PAUSED)
public class DownloadTrayCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OfflineContentProvider mProvider;
    @Mock private DownloadTrayDelegate mDelegate;

    private Activity mActivity;
    private DownloadStateModel mModel;
    private DownloadTrayCoordinator mCoordinator;
    private View mAnchor;
    private boolean mIsIncognitoSelected;

    @Before
    public void setUp() {
        ActivityController<Activity> activityController = Robolectric.buildActivity(Activity.class);
        // Robolectric's synthesized ApplicationInfo omits android:supportsRtl="true".
        activityController.get().getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        mActivity = activityController.setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        FrameLayout root = new FrameLayout(mActivity);
        mAnchor = new View(mActivity);
        root.addView(mAnchor, new FrameLayout.LayoutParams(100, 100));
        mActivity.setContentView(root);
        ShadowLooper.idleMainLooper();

        mModel = new DownloadStateModel(mProvider);
        mCoordinator =
                new DownloadTrayCoordinator(
                        mActivity,
                        mModel,
                        () -> mAnchor,
                        /* isWindowFocused= */ () -> true,
                        /* isIncognitoSelected= */ () -> mIsIncognitoSelected,
                        mDelegate);
    }

    @After
    public void tearDown() {
        // Dismisses any popup still showing; safe to call again after testDestroy_dismissesPopup.
        mCoordinator.destroy();
        AccessibilityStateTestHelper.uninitializeForTesting();
    }

    private OfflineItem inProgressDownload(String id, String title, long timeOffsetMs) {
        OfflineItem item = new OfflineItem();
        item.id = LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ false, id);
        item.title = title;
        item.state = OfflineItemState.IN_PROGRESS;
        item.creationTimeMs = TimeUtils.currentTimeMillis() + timeOffsetMs;
        return item;
    }

    private OfflineItem completeDownload() {
        return completeDownload(/* offTheRecord= */ false);
    }

    private OfflineItem completeDownload(boolean offTheRecord) {
        OfflineItem item = inProgressDownload("a", "report.pdf", /* timeOffsetMs= */ 0);
        if (offTheRecord) {
            item.isOffTheRecord = true;
            item.otrProfileId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());
        }
        mModel.onItemsAdded(List.of(item));
        OfflineItem completed = item.clone();
        completed.state = OfflineItemState.COMPLETE;
        mModel.onItemUpdated(completed, /* updateDelta= */ null);
        return completed;
    }

    private AnchoredPopupWindow shownPopup() {
        AnchoredPopupWindow popup = mCoordinator.getPopupForTesting();
        assertNotNull(popup);
        assertTrue(popup.isShowing());
        return popup;
    }

    private View shownContent() {
        View content = shownPopup().getContentView();
        assertNotNull(content);
        return content;
    }

    private SimpleRecyclerViewAdapter shownAdapter() {
        RecyclerView list = shownContent().findViewById(R.id.download_tray_list);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) list.getAdapter();
        assertNotNull(adapter);
        return adapter;
    }

    /** Builds and binds the first row as the list would; it only lays out rows when drawn. */
    private View firstRow() {
        SimpleRecyclerViewAdapter adapter = shownAdapter();
        RecyclerView list = shownContent().findViewById(R.id.download_tray_list);
        SimpleRecyclerViewAdapter.ViewHolder holder =
                adapter.createViewHolder(list, DownloadTrayItemProperties.ROW_TYPE);
        adapter.bindViewHolder(holder, 0);
        return holder.itemView;
    }

    private void assertTheme(View content, boolean isIncognito) {
        int expectedSurface =
                mActivity.getColor(
                        isIncognito
                                ? R.color.gm3_baseline_surface_bright_dark
                                : R.color.gm3_baseline_surface_bright_light);
        int expectedText =
                mActivity.getColor(
                        isIncognito ? R.color.baseline_neutral_90 : R.color.baseline_neutral_10);
        assertEquals(
                expectedSurface, SemanticColorUtils.getColorSurfaceBright(content.getContext()));
        assertEquals(expectedText, SemanticColorUtils.getDefaultTextColor(firstRow().getContext()));
        LayerDrawable popupBackground =
                (LayerDrawable) ((View) content.getParent()).getBackground();
        GradientDrawable backgroundShape = (GradientDrawable) popupBackground.getDrawable(1);
        assertNotNull(backgroundShape.getColor());
        assertEquals(expectedSurface, backgroundShape.getColor().getDefaultColor());
    }

    private static void assertHasHeaderAndFooter(View content, boolean hasHeaderAndFooter) {
        assertEquals(hasHeaderAndFooter, content.findViewById(R.id.download_tray_header) != null);
        assertEquals(
                hasHeaderAndFooter, content.findViewById(R.id.download_tray_full_history) != null);
    }

    /** Returns whether the window showing {@code content} can take focus. */
    private static boolean isFocusable(View content) {
        WindowManager.LayoutParams params =
                (WindowManager.LayoutParams) content.getRootView().getLayoutParams();
        return (params.flags & WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE) == 0;
    }

    private static void dispatchTouch(View view, int action, float x, float y) {
        MotionEvent event = MotionEvent.obtain(0, 0, action, x, y, /* metaState= */ 0);
        event.setSource(InputDevice.SOURCE_TOUCHSCREEN);
        view.dispatchTouchEvent(event);
        event.recycle();
    }

    private static void dispatchMouseHover(View view, int action) {
        MotionEvent event = MotionEvent.obtain(0, 0, action, 1, 1, /* metaState= */ 0);
        event.setSource(InputDevice.SOURCE_MOUSE);
        view.dispatchGenericMotionEvent(event);
        event.recycle();
    }

    private static void dispatchMouseHoverOnPopupPadding(View content) {
        // Robolectric drops menu_bg_tinted's 9-patch padding, so add padding on PopupBackgroundView
        // so the (1, 1) hover hits the decor container rather than the laid-out row.
        View root = content.getRootView();
        View background = (View) content.getParent();
        assertNotSame(root, background);
        background.setPadding(10, 10, 10, 10);
        ShadowLooper.idleMainLooper();
        assertTrue(content.getLeft() > 1 && content.getTop() > 1);
        dispatchMouseHover(root, MotionEvent.ACTION_HOVER_ENTER);
    }

    @Test
    public void testCompletion_showsPopupThatAutoDismisses() {
        HistogramWatcher closeReason =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM,
                        CompletionPopupCloseReason.AUTO_DISMISSED);
        completeDownload();
        assertEquals(1, shownAdapter().getItemCount());
        assertHasHeaderAndFooter(shownContent(), false);
        // It opens on its own, so it leaves focus in the page.
        assertFalse(isFocusable(shownContent()));
        assertFalse(mAnchor.isSelected());

        ShadowLooper.idleMainLooper(
                DownloadTrayCoordinator.AUTO_DISMISS_MS - 1, TimeUnit.MILLISECONDS);
        shownPopup();
        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        assertNull(mCoordinator.getPopupForTesting());
        closeReason.assertExpected();
    }

    @Test
    public void testMouseEnteringPopup_cancelsAutoDismiss() {
        completeDownload();
        View row = firstRow();

        dispatchMouseHover(row, MotionEvent.ACTION_HOVER_ENTER);

        ShadowLooper.idleMainLooper(DownloadTrayCoordinator.AUTO_DISMISS_MS, TimeUnit.MILLISECONDS);
        shownPopup();
    }

    @Test
    public void testMouseEnteringPopupContainer_cancelsAutoDismiss() {
        completeDownload();
        ShadowLooper.idleMainLooper();

        dispatchMouseHoverOnPopupPadding(shownContent());

        ShadowLooper.idleMainLooper(DownloadTrayCoordinator.AUTO_DISMISS_MS, TimeUnit.MILLISECONDS);
        shownPopup();
    }

    @Test
    public void testMouseEnteringPopupContainerAfterFlip_cancelsAutoDismiss() {
        completeDownload();
        View initialRoot = shownContent().getRootView();
        ShadowLooper.idleMainLooper();

        // Move the anchor to the bottom so the popup flips above it, recreating PopupDecorView.
        FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) mAnchor.getLayoutParams();
        params.gravity = Gravity.BOTTOM;
        mAnchor.setLayoutParams(params);
        ShadowLooper.idleMainLooper();

        View content = shownContent();
        assertNotSame(initialRoot, content.getRootView());
        dispatchMouseHoverOnPopupPadding(content);

        ShadowLooper.idleMainLooper(DownloadTrayCoordinator.AUTO_DISMISS_MS, TimeUnit.MILLISECONDS);
        shownPopup();
    }

    @Test
    public void testTouchInsidePopup_cancelsAutoDismiss() {
        completeDownload();
        View root = shownContent().getRootView();
        ShadowLooper.idleMainLooper();

        dispatchTouch(root, MotionEvent.ACTION_DOWN, 1, 1);

        ShadowLooper.idleMainLooper(DownloadTrayCoordinator.AUTO_DISMISS_MS, TimeUnit.MILLISECONDS);
        shownPopup();
    }

    @Test
    public void testScreenReader_popupDoesNotAutoDismiss() {
        AccessibilityStateTestHelper.setIsTouchExplorationEnabledForTesting(true);
        completeDownload();

        ShadowLooper.idleMainLooper(DownloadTrayCoordinator.AUTO_DISMISS_MS, TimeUnit.MILLISECONDS);
        shownPopup();
    }

    @Test
    public void testClickingRow_opensAndDismisses() {
        HistogramWatcher closeReason =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM,
                        CompletionPopupCloseReason.ITEM_OPENED);
        OfflineItem item = completeDownload();

        firstRow().performClick();

        assertFalse(mModel.isCompletionUnactioned(item.id));
        verify(mDelegate).openItem(item);
        assertNull(mCoordinator.getPopupForTesting());
        closeReason.assertExpected();
    }

    @Test
    public void testFullTray_hasHeaderAndFooterTakesFocusAndStaysUntilClosed() {
        HistogramWatcher metrics =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM,
                                CompletionPopupCloseReason.REPLACED_BY_FULL_TRAY)
                        .expectIntRecord(DownloadTrayMetrics.ACTION_HISTOGRAM, Action.CLOSE)
                        .build();
        completeDownload();
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        View content = shownContent();
        assertEquals(1, shownAdapter().getItemCount());
        assertHasHeaderAndFooter(content, true);
        assertTrue(isFocusable(content));
        assertTrue(mAnchor.isSelected());

        // Opened by the user, it neither auto-dismisses nor closes on hover.
        ShadowLooper.idleMainLooper(DownloadTrayCoordinator.AUTO_DISMISS_MS, TimeUnit.MILLISECONDS);
        shownPopup();

        View closeButton = content.findViewById(R.id.download_tray_close);
        assertEquals(
                content.getContext().getString(R.string.close),
                closeButton.getTooltipText().toString());
        closeButton.performClick();
        assertNull(mCoordinator.getPopupForTesting());
        assertFalse(mAnchor.isSelected());
        // Closing the full tray doesn't record a second completion-popup close reason.
        metrics.assertExpected();
    }

    @Test
    public void testFullTray_closesOnOutsideTapsOnly() {
        completeDownload();
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        HistogramWatcher noCloseReason =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM)
                        .build();
        View header = shownContent().findViewById(R.id.download_tray_header);
        View root = header.getRootView();
        ShadowLooper.idleMainLooper();

        // A tap on a part of the tray that isn't a button, e.g. its title, leaves it open.
        int[] headerLocation = new int[2];
        header.getLocationInWindow(headerLocation);
        dispatchTouch(root, MotionEvent.ACTION_DOWN, headerLocation[0] + 1, headerLocation[1] + 1);
        shownPopup();

        // So does one on the toolbar button, whose own click then toggles the tray closed.
        int[] anchorLocation = new int[2];
        mAnchor.getLocationOnScreen(anchorLocation);
        dispatchTouch(
                root, MotionEvent.ACTION_OUTSIDE, anchorLocation[0] + 1, anchorLocation[1] + 1);
        shownPopup();

        dispatchTouch(
                root,
                MotionEvent.ACTION_OUTSIDE,
                anchorLocation[0] + 2 * mAnchor.getWidth(),
                anchorLocation[1] + 2 * mAnchor.getHeight());
        assertNull(mCoordinator.getPopupForTesting());
        noCloseReason.assertExpected();
    }

    @Test
    public void testFullTray_dismissesOnWindowFocusLoss() {
        completeDownload();
        ShadowLooper.idleMainLooper();
        // The non-focusable completion popup does not observe window focus.
        View completionContent = shownContent();
        // ViewTreeObserver.dispatchOnWindowFocusChange is @hide, so invoke via reflection.
        ReflectionHelpers.callInstanceMethod(
                completionContent.getViewTreeObserver(),
                "dispatchOnWindowFocusChange",
                ClassParameter.from(boolean.class, false));
        assertNotNull(mCoordinator.getPopupForTesting());

        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        ShadowLooper.idleMainLooper();
        View content = shownContent();

        // Gaining window focus leaves the tray open; losing it (e.g. Alt+Tab) dismisses it.
        ReflectionHelpers.callInstanceMethod(
                content.getViewTreeObserver(),
                "dispatchOnWindowFocusChange",
                ClassParameter.from(boolean.class, true));
        assertNotNull(mCoordinator.getPopupForTesting());

        ReflectionHelpers.callInstanceMethod(
                content.getViewTreeObserver(),
                "dispatchOnWindowFocusChange",
                ClassParameter.from(boolean.class, false));
        assertNull(mCoordinator.getPopupForTesting());
    }

    @Test
    public void testFullTrayInShortWindow_onlyListShrinks() {
        completeDownload();
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        View content = shownContent();
        View header = content.findViewById(R.id.download_tray_header);
        View list = content.findViewById(R.id.download_tray_list);
        View footer = content.findViewById(R.id.download_tray_full_history);
        int widthSpec = MeasureSpec.makeMeasureSpec(320, MeasureSpec.EXACTLY);
        content.measure(widthSpec, MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
        int headerHeight = header.getMeasuredHeight();
        int listHeight = list.getMeasuredHeight();
        int footerHeight = footer.getMeasuredHeight();

        // Laid out shorter than it wants, as the popup is in a short window, the header and footer
        // keep their height and the list, which scrolls, takes what is left, as on desktop.
        int shortfall = listHeight / 2;
        int shortHeight = content.getMeasuredHeight() - shortfall;
        content.measure(widthSpec, MeasureSpec.makeMeasureSpec(shortHeight, MeasureSpec.EXACTLY));
        assertEquals(headerHeight, header.getMeasuredHeight());
        assertEquals(footerHeight, footer.getMeasuredHeight());
        assertEquals(listHeight - shortfall, list.getMeasuredHeight());
    }

    @Test
    public void testFullTray_footerOpensDownloadManager() {
        completeDownload();
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        shownContent().findViewById(R.id.download_tray_full_history).performClick();

        verify(mDelegate).showDownloadManager(/* isIncognito= */ false);
        assertNull(mCoordinator.getPopupForTesting());
    }

    @Test
    public void testFullTray_touchModeShowsActionsAcrossRowsAndHoverSwitchesBack() {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        mModel.onItemsAdded(
                List.of(
                        inProgressDownload("a", "first.pdf", /* timeOffsetMs= */ 0),
                        inProgressDownload("b", "second.pdf", /* timeOffsetMs= */ 1)));

        // Opened by touch: both actionable rows show their action buttons immediately.
        mCoordinator.toggleFullTray(/* openedByTouch= */ true);
        View content = shownContent();
        RecyclerView list = content.findViewById(R.id.download_tray_list);
        ShadowLooper.idleMainLooper();
        assertEquals(2, list.getChildCount());
        View row0 = list.getChildAt(0);
        View actions0 = row0.findViewById(R.id.download_tray_item_actions);
        View actions1 = list.getChildAt(1).findViewById(R.id.download_tray_item_actions);
        assertEquals(View.VISIBLE, actions0.getVisibility());
        assertEquals(View.VISIBLE, actions1.getVisibility());

        // Hovering row 0 with a mouse switches the whole tray back to pointer mode.
        dispatchMouseHover(row0, MotionEvent.ACTION_HOVER_MOVE);
        assertEquals(View.VISIBLE, actions0.getVisibility());
        assertEquals(View.GONE, actions1.getVisibility());

        dispatchMouseHover(row0, MotionEvent.ACTION_HOVER_EXIT);
        assertEquals(View.GONE, actions0.getVisibility());
        assertEquals(View.GONE, actions1.getVisibility());

        // Touching the header switches the whole tray back to touch mode.
        View header = content.findViewById(R.id.download_tray_header);
        int[] headerLocation = new int[2];
        header.getLocationInWindow(headerLocation);
        dispatchTouch(
                header.getRootView(),
                MotionEvent.ACTION_DOWN,
                headerLocation[0] + 1,
                headerLocation[1] + 1);
        ShadowLooper.idleMainLooper();
        assertEquals(View.VISIBLE, actions0.getVisibility());
        assertEquals(View.VISIBLE, actions1.getVisibility());

        // Dismissing and reopening with pointer resets touch-action visibility.
        mCoordinator.dismiss();
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        RecyclerView reopenedList = shownContent().findViewById(R.id.download_tray_list);
        ShadowLooper.idleMainLooper();
        assertEquals(
                View.GONE,
                reopenedList
                        .getChildAt(0)
                        .findViewById(R.id.download_tray_item_actions)
                        .getVisibility());
    }

    @Test
    public void testDestroy_dismissesPopup() {
        HistogramWatcher closeReason =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM,
                        CompletionPopupCloseReason.OTHER);
        completeDownload();
        shownPopup();

        mCoordinator.destroy();
        assertNull(mCoordinator.getPopupForTesting());
        closeReason.assertExpected();
    }

    @Test
    @Config(qualifiers = "w320dp-h40dp")
    public void testNoRoomToShow_resetsState() {
        HistogramWatcher noRecords =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadTrayMetrics.SHOWN_HISTOGRAM)
                        .expectNoRecords(
                                DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM)
                        .build();
        // Too short a window for a touchable popup, so AnchoredPopupWindow doesn't show it.
        completeDownload();
        assertNull(mCoordinator.getPopupForTesting());
        noRecords.assertExpected();
    }

    @Test
    public void testCompletionPopup_outsideTapRecordsDismissedOutside() {
        completeDownload();
        View root = shownContent().getRootView();
        ShadowLooper.idleMainLooper();

        int[] anchorLocation = new int[2];
        mAnchor.getLocationOnScreen(anchorLocation);
        HistogramWatcher noCloseReason =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM)
                        .build();
        // An outside tap on the anchor is left to the button and doesn't dismiss or record.
        dispatchTouch(
                root, MotionEvent.ACTION_OUTSIDE, anchorLocation[0] + 1, anchorLocation[1] + 1);
        shownPopup();
        noCloseReason.assertExpected();

        HistogramWatcher closeReason =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM,
                        CompletionPopupCloseReason.DISMISSED_OUTSIDE);
        dispatchTouch(
                root,
                MotionEvent.ACTION_OUTSIDE,
                anchorLocation[0] + 2 * mAnchor.getWidth(),
                anchorLocation[1] + 2 * mAnchor.getHeight());
        assertNull(mCoordinator.getPopupForTesting());
        closeReason.assertExpected();
    }

    @Test
    public void testCompletionPopup_anchorHiddenRecordsAnchorHidden() {
        HistogramWatcher closeReason =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.COMPLETION_POPUP_CLOSE_REASON_HISTOGRAM,
                        CompletionPopupCloseReason.ANCHOR_HIDDEN);
        completeDownload();
        shownPopup();

        ((ViewGroup) mAnchor.getParent()).removeView(mAnchor);
        assertNull(mCoordinator.getPopupForTesting());
        closeReason.assertExpected();
    }

    @Test
    @Config(qualifiers = "w800dp-h600dp")
    public void testPopup_rightAlignedWithAnchorNearEndEdge() {
        assertPopupsAlignEndEdgeWithAnchor(/* alignRight= */ true);
    }

    @Test
    @Config(qualifiers = "ar-ldrtl-w800dp-h600dp")
    public void testPopup_leftAlignedWithAnchorNearEndEdgeInRtl() {
        // In RTL, Gravity.END resolves to the left edge, so both popups open rightward and align
        // their left edge with the anchor's.
        assertEquals(View.LAYOUT_DIRECTION_RTL, mAnchor.getLayoutDirection());
        assertPopupsAlignEndEdgeWithAnchor(/* alignRight= */ false);
    }

    @Test
    public void testCompletionPopup_incognitoUsesDarkThemeInLightMode() {
        mIsIncognitoSelected = true;
        completeDownload(/* offTheRecord= */ true);

        assertTheme(shownContent(), /* isIncognito= */ true);
    }

    @Test
    public void testFullTray_switchesThemeBetweenIncognitoAndRegularInLightMode() {
        completeDownload();
        mCoordinator.dismiss();

        mIsIncognitoSelected = true;
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        assertTheme(shownContent(), /* isIncognito= */ true);

        mCoordinator.dismiss();
        mIsIncognitoSelected = false;
        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        assertTheme(shownContent(), /* isIncognito= */ false);
    }

    private void assertPopupsAlignEndEdgeWithAnchor(boolean alignRight) {
        FrameLayout.LayoutParams anchorParams =
                (FrameLayout.LayoutParams) mAnchor.getLayoutParams();
        anchorParams.gravity = Gravity.TOP | Gravity.END;
        anchorParams.setMarginEnd(60);
        mAnchor.setLayoutParams(anchorParams);
        ShadowLooper.idleMainLooper();

        int[] anchorLocation = new int[2];
        mAnchor.getLocationInWindow(anchorLocation);
        int expectedEdge = alignRight ? anchorLocation[0] + mAnchor.getWidth() : anchorLocation[0];

        completeDownload();
        assertEquals(expectedEdge, shownPopupEdge(alignRight));

        mCoordinator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(expectedEdge, shownPopupEdge(alignRight));
    }

    private int shownPopupEdge(boolean rightEdge) {
        WindowManager.LayoutParams params =
                (WindowManager.LayoutParams) shownContent().getRootView().getLayoutParams();
        return rightEdge ? params.x + params.width : params.x;
    }
}
