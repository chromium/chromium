// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextmenu;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.hasSize;
import static org.mockito.Mockito.doReturn;

import static org.chromium.content_public.browser.test.util.TestSelectionDropdownMenuDelegate.ListMenuItemType.MENU_ITEM;
import static org.chromium.ui.listmenu.ListItemType.MENU_ITEM_WITH_SUBMENU;
import static org.chromium.ui.listmenu.ListMenuItemProperties.CLICK_LISTENER;
import static org.chromium.ui.listmenu.ListMenuItemProperties.ENABLED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;
import static org.chromium.ui.listmenu.ListMenuSubmenuItemProperties.SUBMENU_PROVIDER;

import android.app.Activity;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.blink_public.common.ContextMenuDataMediaFlags;
import org.chromium.blink_public.common.ContextMenuDataMediaType;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.widget.ContextMenuDialog;
import org.chromium.components.embedder_support.contextmenu.ContextMenuNativeDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuParams;
import org.chromium.components.embedder_support.contextmenu.ContextMenuSwitches;
import org.chromium.components.embedder_support.contextmenu.ContextMenuUtils;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragStateTracker;
import org.chromium.ui.hierarchicalmenu.FlyoutController;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.List;
import java.util.Set;

/** Unit tests for the context menu. Use density=mdpi so the screen density is 1. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU})
public class ContextMenuCoordinatorTest {
    private static final int TOP_CONTENT_OFFSET_PX = 17;
    public static final String PARENT_LABEL = "Parent item";

    /** Helper class to access the protected constructor of ViewAndroidDelegate. */
    public static class TestViewAndroidDelegate extends ViewAndroidDelegate {
        public TestViewAndroidDelegate(ViewGroup containerView) {
            super(containerView);
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock ContextMenuNativeDelegate mNativeDelegate;
    @Mock WebContentsImpl mWebContentsMock;
    @Mock private MenuModelBridge mMenuModelBridge;
    @Mock WindowAndroid mWindowAndroid;

    private ContextMenuCoordinator mCoordinator;
    private Activity mActivity;
    private final Profile mProfile = Mockito.mock(Profile.class);

    @Before
    public void setUpTest() {
        mActivityScenarioRule.getScenario().onActivity((activity) -> mActivity = activity);
        mCoordinator =
                new ContextMenuCoordinator(
                        mActivity,
                        TOP_CONTENT_OFFSET_PX,
                        mNativeDelegate,
                        /* isCustomItemPresent= */ false);
        Profile.setProfileFromWebContentsForTesting(mProfile);
        ContextMenuHeaderCoordinator.setDisableForTesting(true);
        ContextMenuDialog.setForceEmptyForTesting(true);
    }

    @Test
    @Config(qualifiers = "mdpi")
    public void testCreateContextMenuDialog() {
        ContextMenuDialog dialog = createContextMenuDialogForTest(/* isPopup= */ false);

        Assert.assertFalse(
                "Dialog should have scrim behind.", dialog.getShouldRemoveScrimForTesting());
    }

    @Test
    @EnableFeatures({ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU})
    @Config(qualifiers = "mdpi")
    @CommandLineFlags.Add(ContextMenuSwitches.FORCE_CONTEXT_MENU_POPUP)
    public void testCreateContextMenuDialog_PopupStyle() {
        ContextMenuDialog dialog = createContextMenuDialogForTest(/* isPopup= */ true);

        Assert.assertTrue(
                "Dialog should remove scrim behind.", dialog.getShouldRemoveScrimForTesting());
        Assert.assertNotNull(
                "TouchEventDelegateView should not be null when drag drop is enabled.",
                dialog.getTouchEventDelegateViewForTesting());
    }

    @Test
    @Config(qualifiers = "mdpi")
    public void testDismissDialogCalledOnVisibilityChanged_Hidden() {
        final int triggeringTouchXDp = 100;
        final int triggeringTouchYDp = 200;
        ContextMenuDialog dialog =
                displayContextMenuDialogAtLocation(triggeringTouchXDp, triggeringTouchYDp);
        dialog.show();

        WebContentsObserver webContentsObserver = mCoordinator.getWebContentsObserverForTesting();

        webContentsObserver.onVisibilityChanged(Visibility.HIDDEN);

        Assert.assertTrue(dialog.isDismissedForTesting());
    }

    @Test
    @Config(qualifiers = "mdpi")
    public void testDismissDialogCalledOnVisibilityChanged_Visible() {
        final int triggeringTouchXDp = 100;
        final int triggeringTouchYDp = 200;
        ContextMenuDialog dialog =
                displayContextMenuDialogAtLocation(triggeringTouchXDp, triggeringTouchYDp);
        dialog.show();

        WebContentsObserver webContentsObserver = mCoordinator.getWebContentsObserverForTesting();

        webContentsObserver.onVisibilityChanged(Visibility.VISIBLE);

        Assert.assertFalse(dialog.isDismissedForTesting());
    }

    @Test
    public void testGetContextMenuTriggerRectFromWeb() {
        final int shadowImgWidth = 50;
        final int shadowImgHeight = 40;
        setupMocksForDragShadowImage(true, shadowImgWidth, shadowImgHeight);

        final int centerX = 100;
        final int centerY = 200;
        Rect rect = ContextMenuUtils.computeDragShadowRect(mWebContentsMock, centerX, centerY);

        Assert.assertEquals("rect.left does not match.", /*100 - 50 / 2 =*/ 75, rect.left);
        Assert.assertEquals("rect.right does not match.", /*100 + 50 / 2 =*/ 125, rect.right);
        Assert.assertEquals("rect.top does not match.", /*200 - 40 / 2 =*/ 180, rect.top);
        Assert.assertEquals("rect.bottom does not match.", /*200 + 40 / 2 =*/ 220, rect.bottom);
    }

    @Test
    public void testGetContextMenuTriggerRectFromWeb_DragNotStarted() {
        setupMocksForDragShadowImage(false, 50, 40);

        final int centerX = 100;
        final int centerY = 200;
        Rect rect = ContextMenuUtils.computeDragShadowRect(mWebContentsMock, centerX, centerY);

        // Rect should be a point when drag not started.
        Assert.assertEquals("rect.left does not match.", centerX, rect.left);
        Assert.assertEquals("rect.right does not match.", centerX, rect.right);
        Assert.assertEquals("rect.top does not match.", centerY, rect.top);
        Assert.assertEquals("rect.bottom does not match.", centerY, rect.bottom);
    }

    @Test
    public void testGetContextMenuTriggerRectFromWeb_NoViewAndroidDelegate() {
        final int centerX = 100;
        final int centerY = 200;
        Rect rect = ContextMenuUtils.computeDragShadowRect(mWebContentsMock, centerX, centerY);

        // Rect should be a point when no ViewAndroidDelegate attached to web content.
        Assert.assertEquals("rect.left does not match.", centerX, rect.left);
        Assert.assertEquals("rect.right does not match.", centerX, rect.right);
        Assert.assertEquals("rect.top does not match.", centerY, rect.top);
        Assert.assertEquals("rect.bottom does not match.", centerY, rect.bottom);
    }

    @Test
    @DisableFeatures(ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU)
    @Config(qualifiers = "mdpi")
    public void testDisplayMenu() {
        final int triggeringTouchXDp = 100;
        final int triggeringTouchYDp = 200;
        ContextMenuDialog dialog =
                displayContextMenuDialogAtLocation(triggeringTouchXDp, triggeringTouchYDp);

        List<ContextMenuListView> listViews = mCoordinator.getListViewsForTest();
        Assert.assertEquals("There should be exactly 1 ListView.", 1, listViews.size());
        ContextMenuListView listView = listViews.get(0);

        Assert.assertFalse(
                "Fading edge should not be enabled.", listView.isVerticalFadingEdgeEnabled());

        // Verify rect is calculated correctly. Note that the calculation done below assume the
        // density is 1.0.
        Rect rect = dialog.getRectForTesting();
        Assert.assertEquals("rect.left for ContextMenuDialog does not match.", 100, rect.left);
        Assert.assertEquals("rect.right for ContextMenuDialog does not match.", 100, rect.right);
        Assert.assertEquals(
                "rect.top for ContextMenuDialog does not match.", /*200 + 17 =*/ 217, rect.top);
        Assert.assertEquals(
                "rect.bottom for ContextMenuDialog does not match.", /*200 + 17 =*/
                217,
                rect.bottom);
    }

    @Test
    @DisabledTest(message = "crbug.com/40912149")
    @EnableFeatures({ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU})
    @Config(qualifiers = "mdpi")
    @CommandLineFlags.Add(ContextMenuSwitches.FORCE_CONTEXT_MENU_POPUP)
    public void testDisplayMenu_DragEnabled() {
        final int shadowImgWidth = 50;
        final int shadowImgHeight = 40;
        setupMocksForDragShadowImage(true, shadowImgWidth, shadowImgHeight);

        final int triggeringTouchXDp = 100;
        final int triggeringTouchYDp = 200;
        ContextMenuDialog dialog =
                displayContextMenuDialogAtLocation(triggeringTouchXDp, triggeringTouchYDp);

        List<ContextMenuListView> listViews = mCoordinator.getListViewsForTest();
        Assert.assertEquals("There should be exactly 1 ListView.", 1, listViews.size());
        ContextMenuListView listView = listViews.get(0);

        Assert.assertTrue("Fading edge should be enabled.", listView.isVerticalFadingEdgeEnabled());
        Assert.assertEquals(
                "Fading edge size is wrong.",
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.context_menu_fading_edge_size),
                listView.getVerticalFadingEdgeLength());

        // Verify rect is calculated correctly.
        Rect rect = dialog.getRectForTesting();
        Assert.assertEquals(
                "rect.left for ContextMenuDialog does not match.", /*100 - 50 / 2 =*/
                75,
                rect.left);
        Assert.assertEquals(
                "rect.right for ContextMenuDialog does not match.", /*100 + 50 / 2 =*/
                125,
                rect.right);
        Assert.assertEquals(
                "rect.top for ContextMenuDialog does not match.", /*200 + 17 - 40 / 2 =*/
                197,
                rect.top);
        Assert.assertEquals(
                "rect.bottom for ContextMenuDialog does not match.",
                /*200 + 17 + 40 / 2 =*/ 237,
                rect.bottom);
    }

    @Test
    @EnableFeatures({ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU})
    @Config(qualifiers = "mdpi")
    @CommandLineFlags.Add(ContextMenuSwitches.FORCE_CONTEXT_MENU_POPUP)
    public void testFocusAfterSubmenuNavigation() {
        final int triggeringTouchXDp = 100;
        final int triggeringTouchYDp = 200;

        List<ListItem> submenu =
                List.of(
                        new ListItem(
                                MENU_ITEM,
                                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                        .with(TITLE, "Example title")
                                        .with(ENABLED, true)
                                        .build()));
        ListItem submenuParent =
                new ListItem(
                        MENU_ITEM_WITH_SUBMENU,
                        new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS)
                                .with(TITLE, PARENT_LABEL)
                                .with(ENABLED, true)
                                .with(SUBMENU_PROVIDER, () -> submenu)
                                .build());
        ModelList modelList = new ModelList();
        modelList.add(submenuParent);

        ContextMenuDialog dialog =
                displayContextMenuDialogAtLocation(
                        triggeringTouchXDp, triggeringTouchYDp, List.of(modelList));
        dialog.show();

        List<ContextMenuListView> listViews = mCoordinator.getListViewsForTest();
        assertThat("Expected there to be 1 ContextMenuListView", listViews, hasSize(1));
        ContextMenuListView listView = listViews.get(0);
        // Navigate to submenu
        ListItem lastListItem = mCoordinator.getItem(mCoordinator.getCount() - 1);
        Assert.assertEquals(
                "Expected last list item to be the submenu parent",
                PARENT_LABEL,
                String.valueOf(lastListItem.model.get(TITLE)));
        lastListItem.model.get(CLICK_LISTENER).onClick(listView);

        // Verify that 1st item is selected
        Assert.assertEquals(
                "Expected 1st list item to be selected", 0, listView.getSelectedItemPosition());
    }

    @Test
    @EnableFeatures({ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU})
    @Config(qualifiers = "mdpi")
    @CommandLineFlags.Add(ContextMenuSwitches.FORCE_CONTEXT_MENU_POPUP)
    public void testArrowKeyNavigationMovesKeyboardFocus() {
        ModelList group1 = new ModelList();
        group1.add(
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(TITLE, "Open in new tab")
                                .with(ENABLED, true)
                                .build()));
        ModelList group2 = new ModelList();
        group2.add(
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(TITLE, "Ask Gemini")
                                .with(ENABLED, true)
                                .build()));

        ContextMenuDialog dialog =
                displayContextMenuDialogAtLocation(100, 200, List.of(group1, group2));
        dialog.show();

        List<ContextMenuListView> listViews = mCoordinator.getListViewsForTest();
        assertThat("Expected there to be 1 ContextMenuListView", listViews, hasSize(1));
        ContextMenuListView listView = listViews.get(0);
        mActivity.setContentView((View) listView.getParent().getParent());
        RobolectricUtil.measureAndLayout(listView, 300, 500);

        // ModelList contains: [0: HEADER, 1: DIVIDER, 2: "Open in new tab", 3: DIVIDER, 4: "Ask
        // Gemini"].
        // First Down arrow should skip HEADER (0) and DIVIDER (1) and focus "Open in new tab" (2).
        Assert.assertTrue(
                listView.onKeyDown(
                        KeyEvent.KEYCODE_DPAD_DOWN,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_DOWN)));
        Assert.assertEquals(2, listView.getSelectedItemPosition());
        Assert.assertTrue(listView.getChildAt(2).hasFocus());

        // Second Down arrow should skip DIVIDER (3) and focus "Ask Gemini" (4).
        Assert.assertTrue(
                listView.onKeyDown(
                        KeyEvent.KEYCODE_DPAD_DOWN,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_DOWN)));
        Assert.assertEquals(4, listView.getSelectedItemPosition());
        Assert.assertTrue(listView.getChildAt(4).hasFocus());

        // Up arrow should skip DIVIDER (3) and return focus to "Open in new tab" (2).
        Assert.assertTrue(
                listView.onKeyDown(
                        KeyEvent.KEYCODE_DPAD_UP,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP)));
        Assert.assertEquals(2, listView.getSelectedItemPosition());
        Assert.assertTrue(listView.getChildAt(2).hasFocus());
    }

    @Test
    @EnableFeatures({ContentFeatures.TOUCH_DRAG_AND_CONTEXT_MENU})
    @Config(qualifiers = "mdpi")
    @CommandLineFlags.Add(ContextMenuSwitches.FORCE_CONTEXT_MENU_POPUP)
    public void testTabNavigationReachesQuickShareIcon() {
        ModelList group = new ModelList();
        group.add(
                new ListItem(
                        ContextMenuCoordinator.ContextMenuItemType
                                .CONTEXT_MENU_ITEM_WITH_ICON_BUTTON,
                        new PropertyModel.Builder(ContextMenuItemWithIconButtonProperties.ALL_KEYS)
                                .with(TITLE, "Share link")
                                .with(ENABLED, true)
                                .with(
                                        ContextMenuItemWithIconButtonProperties.END_BUTTON_IMAGE,
                                        new ColorDrawable())
                                .build()));
        group.add(
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(TITLE, "Ask Gemini")
                                .with(ENABLED, true)
                                .build()));

        ContextMenuDialog dialog = displayContextMenuDialogAtLocation(100, 200, List.of(group));
        dialog.show();

        ContextMenuListView listView = mCoordinator.getListViewsForTest().get(0);
        mActivity.setContentView((View) listView.getParent().getParent());
        RobolectricUtil.measureAndLayout(listView, 300, 500);

        // ModelList contains: [0: HEADER, 1: DIVIDER, 2: "Share link" + quick-share icon,
        // 3: "Ask Gemini"].
        View shareRow = listView.getChildAt(2);
        View shareMainItem = shareRow.findViewById(R.id.menu_row_item);
        View shareQuickIcon = shareRow.findViewById(R.id.menu_row_share_icon);

        // First Tab focuses the Share row's main item.
        Assert.assertTrue(
                listView.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB)));
        Assert.assertEquals(2, listView.getSelectedItemPosition());
        Assert.assertTrue(shareMainItem.hasFocus());

        // Second Tab focuses the Share row's inline quick-share button.
        Assert.assertTrue(
                listView.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB)));
        Assert.assertEquals(2, listView.getSelectedItemPosition());
        Assert.assertTrue(shareQuickIcon.hasFocus());

        // Third Tab advances to the "Ask Gemini" row.
        Assert.assertTrue(
                listView.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB)));
        Assert.assertEquals(3, listView.getSelectedItemPosition());
        Assert.assertTrue(listView.getChildAt(3).hasFocus());

        // Shift+Tab from "Ask Gemini" moves back to the quick-share button first, then main item.
        KeyEvent shiftTab =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_TAB,
                        0,
                        KeyEvent.META_SHIFT_ON);
        Assert.assertTrue(listView.onKeyDown(KeyEvent.KEYCODE_TAB, shiftTab));
        Assert.assertEquals(2, listView.getSelectedItemPosition());
        Assert.assertTrue(shareQuickIcon.hasFocus());

        Assert.assertTrue(listView.onKeyDown(KeyEvent.KEYCODE_TAB, shiftTab));
        Assert.assertEquals(2, listView.getSelectedItemPosition());
        Assert.assertTrue(shareMainItem.hasFocus());
    }

    @Test
    @Config(qualifiers = "w320dp-h800dp-mdpi")
    public void testNarrowWindowHidesShortcutHints() {
        PropertyModel longTitleModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(TITLE, "A".repeat(200))
                        .with(ENABLED, true)
                        .build();
        PropertyModel shortcutModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(TITLE, "Open")
                        .with(ListMenuItemProperties.SHORTCUT_TEXT, "Ctrl+Shift+Alt+Del")
                        .with(ENABLED, true)
                        .build();
        ModelList modelList = new ModelList();
        modelList.add(new ListItem(MENU_ITEM, longTitleModel));
        modelList.add(new ListItem(MENU_ITEM, shortcutModel));

        displayContextMenuDialogAtLocation(100, 200, List.of(modelList));
        Assert.assertNull(shortcutModel.get(ListMenuItemProperties.SHORTCUT_TEXT));
        ContextMenuListView listView = mCoordinator.getListViewsForTest().get(0);
        listView.measure(
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        int postClearWidth =
                UiUtils.computeListAdapterContentDimensions(
                        listView.getAdapter(),
                        listView,
                        Set.of(ContextMenuCoordinator.ContextMenuItemType.HEADER))[0];
        Assert.assertEquals(postClearWidth, listView.getMeasuredWidth());
    }

    private ContextMenuDialog createContextMenuDialogForTest(boolean isPopup) {
        View contentView = new View(mActivity);
        View rootView = new View(mActivity);
        View webContentView = new View(mActivity);

        return ContextMenuCoordinator.createContextMenuDialog(
                mActivity,
                mWindowAndroid,
                rootView,
                contentView,
                isPopup,
                false,
                ContextMenuUtils.isPopupSupported(mActivity),
                0,
                0,
                null,
                webContentView,
                new Rect(0, 0, 0, 0),
                /* onDismissCallback= */ null,
                /* flyoutExtraPaddingY= */ 0);
    }

    private ContextMenuDialog displayContextMenuDialogAtLocation(
            int triggeringTouchXDp, int triggeringTouchYDp, List<ModelList> items) {
        final ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        triggeringTouchXDp,
                        triggeringTouchYDp,
                        0,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        final Window window = Mockito.mock(Window.class);

        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        doReturn(window).when(mWindowAndroid).getWindow();
        final WindowManager.LayoutParams attrs = new WindowManager.LayoutParams();
        doReturn(attrs).when(window).getAttributes();
        final View decorView = new View(mActivity);
        doReturn(decorView).when(window).getDecorView();

        final ViewGroup containerView = new FrameLayout(mActivity);
        final ViewAndroidDelegate viewAndroidDelegate = new TestViewAndroidDelegate(containerView);
        doReturn(viewAndroidDelegate).when(mWebContentsMock).getViewAndroidDelegate();

        mCoordinator.displayMenu(mWindowAndroid, mWebContentsMock, params, items, null, null, null);

        FlyoutController<ContextMenuDialog> controller =
                mCoordinator.getHierarchicalMenuControllerForTest().getFlyoutController();
        Assert.assertEquals("mDialogs contains no windows.", 1, controller.getNumberOfPopups());
        return controller.getMainPopup();
    }

    private ContextMenuDialog displayContextMenuDialogAtLocation(
            int triggeringTouchXDp, int triggeringTouchYDp) {
        return displayContextMenuDialogAtLocation(
                triggeringTouchXDp, triggeringTouchYDp, List.of(new ModelList()));
    }

    private void setupMocksForDragShadowImage(
            boolean isDragging, int dragShadowWidth, int dragShadowHeight) {
        final ViewAndroidDelegate viewAndroidDelegate = Mockito.mock(ViewAndroidDelegate.class);
        final DragStateTracker dragStateTracker = Mockito.mock(DragStateTracker.class);
        doReturn(viewAndroidDelegate).when(mWebContentsMock).getViewAndroidDelegate();
        doReturn(dragStateTracker).when(viewAndroidDelegate).getDragStateTracker();

        doReturn(isDragging).when(dragStateTracker).isDragStarted();
        doReturn(dragShadowWidth).when(dragStateTracker).getDragShadowWidth();
        doReturn(dragShadowHeight).when(dragStateTracker).getDragShadowHeight();
    }
}
