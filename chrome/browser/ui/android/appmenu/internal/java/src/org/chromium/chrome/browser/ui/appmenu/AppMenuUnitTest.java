// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.appmenu;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.intThat;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.graphics.Rect;
import android.view.ContextThemeWrapper;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.FrameLayout;
import android.widget.ListView;
import android.widget.PopupWindow;
import android.widget.RadioGroup;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ui.appmenu.AppMenu.AppMenuPopup;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler.AppMenuItemType;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.hierarchicalmenu.FlyoutController;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.listmenu.ListMenuUtils;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.AnchoredPopupWindow;

import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link AppMenu} and {@link AppMenuPopup}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AppMenuUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AppMenu.AppMenuVisibilityDelegate mVisibilityDelegate;
    @Mock private HierarchicalMenuController<AppMenuPopup> mHierarchicalMenuController;
    @Mock private FlyoutController<AppMenuPopup> mFlyoutController;
    @Mock private PopupWindow mMainPopup;
    @Mock private AnchoredPopupWindow mFlyoutPopup;
    @Mock private AppMenu.InitialSizingHelper mSizingHelper;
    @Mock private Callback<Throwable> mExceptionReporter;

    private Activity mActivity;
    private AppMenu mAppMenu;
    private View mContentView;
    private ModelList mMenuList;
    private ModelListAdapter mAdapter;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mAppMenu =
                new AppMenu(
                        mVisibilityDelegate, mActivity.getResources(), mHierarchicalMenuController);
        mContentView = new View(mActivity);
        mMenuList = new ModelList();
        mMenuList.add(new ListItem(AppMenuItemType.STANDARD, createMenuItemModel("Item")));
        mAdapter = new ModelListAdapter(mMenuList);
        AppMenuHandlerImpl.registerDefaultViewBinders(mAdapter, true);
        when(mSizingHelper.canBeLastVisibleInitialView(anyInt())).thenReturn(true);
    }

    @After
    public void tearDown() {
        AppMenu.setExceptionReporter(null);
    }

    private static PropertyModel createMenuItemModel(String title) {
        return new PropertyModel.Builder(AppMenuItemProperties.ALL_KEYS)
                .with(AppMenuItemProperties.TITLE, title)
                .build();
    }

    private Context getThemedContext() {
        return new ContextThemeWrapper(mActivity, R.style.AppMenuThemeOverlay);
    }

    private View getAnchorView() {
        return mActivity.findViewById(android.R.id.content);
    }

    private void showMenu(Rect visibleDisplayFrame, boolean isFromPointer) {
        mAppMenu.updateMenu(mSizingHelper, mAdapter);
        mAppMenu.show(
                getThemedContext(),
                getAnchorView(),
                /* isByPermanentButton= */ false,
                Surface.ROTATION_0,
                visibleDisplayFrame,
                /* footer= */ null,
                /* header= */ null,
                /* highlightedItemId= */ null,
                /* isMenuIconAtStart= */ false,
                /* controlsPosition= */ 0,
                /* addTopPaddingBeforeFirstRow= */ false,
                /* isFromBottomBar= */ false,
                /* reservedTopSpace= */ 0,
                isFromPointer,
                /* flyoutHandler= */ null);
    }

    private static KeyEvent createKeyUpEvent(int keyCode, int flags) {
        return new KeyEvent(
                /* downTime= */ 0,
                /* eventTime= */ 0,
                KeyEvent.ACTION_UP,
                keyCode,
                /* repeat= */ 0,
                /* metaState= */ 0,
                /* deviceId= */ 0,
                /* scancode= */ 0,
                flags);
    }

    private void setUpShowingMainPopup(View contentView) {
        when(mHierarchicalMenuController.getFlyoutController()).thenReturn(mFlyoutController);
        when(mFlyoutController.getMainPopup()).thenReturn(new AppMenuPopup(mMainPopup));
        when(mMainPopup.getContentView()).thenReturn(contentView);
    }

    @Test
    public void testAppMenuPopup_mainPopup() {
        when(mMainPopup.getContentView()).thenReturn(mContentView);
        AppMenuPopup popup = new AppMenuPopup(mMainPopup);

        assertTrue(popup.isMainPopup());
        assertSame(mMainPopup, popup.getMainPopup());
        assertSame(mContentView, popup.getContentView());

        popup.dismiss();
        verify(mMainPopup).dismiss();
    }

    @Test
    public void testAppMenuPopup_flyoutPopup() {
        when(mFlyoutPopup.getContentView()).thenReturn(mContentView);
        AppMenuPopup popup = new AppMenuPopup(mFlyoutPopup);

        assertFalse(popup.isMainPopup());
        assertSame(mContentView, popup.getContentView());

        popup.dismiss();
        verify(mFlyoutPopup).dismiss();
    }

    @Test
    public void testAppMenuPopup_setFocusableOnShowingMainPopup_updatesPopup() {
        when(mMainPopup.isShowing()).thenReturn(true);

        new AppMenuPopup(mMainPopup).setFocusable(true);

        verify(mMainPopup).setFocusable(true);
        verify(mMainPopup).update();
    }

    @Test
    public void testAppMenuPopup_setFocusableOnHiddenMainPopup_doesNotUpdatePopup() {
        when(mMainPopup.isShowing()).thenReturn(false);

        new AppMenuPopup(mMainPopup).setFocusable(false);

        verify(mMainPopup).setFocusable(false);
        verify(mMainPopup, never()).update();
    }

    @Test
    public void testAppMenuPopup_setFocusableOnFlyoutPopup() {
        new AppMenuPopup(mFlyoutPopup).setFocusable(true);

        verify(mFlyoutPopup).setFocusable(true);
    }

    @Test
    public void testAppMenuPopup_getPopupRect() {
        FrameLayout container = new FrameLayout(mActivity);
        mActivity.setContentView(
                container, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        container.addView(mContentView, new FrameLayout.LayoutParams(200, 100));
        ShadowLooper.idleMainLooper();
        mContentView.layout(10, 20, 210, 120);
        when(mMainPopup.getContentView()).thenReturn(mContentView);

        Rect rect = new AppMenuPopup(mMainPopup).getPopupRect();

        Rect displayFrame = new Rect();
        mContentView.getRootView().getWindowVisibleDisplayFrame(displayFrame);
        int[] location = new int[2];
        mContentView.getLocationOnScreen(location);
        assertEquals(location[0] - displayFrame.left, rect.left);
        assertEquals(location[1] - displayFrame.top, rect.top);
        assertEquals(200, rect.width());
        assertEquals(100, rect.height());
    }

    @Test
    public void testGetPopup_withoutFlyoutController_returnsNull() {
        assertNull(mAppMenu.getPopup());
    }

    @Test
    public void testGetPopup_returnsMainPopup() {
        setUpShowingMainPopup(mContentView);

        assertSame(mMainPopup, mAppMenu.getPopup());
    }

    @Test
    public void testSetContentDescription_withoutPopup_doesNothing() {
        mAppMenu.setContentDescription("Menu");

        verify(mMainPopup, never()).getContentView();
    }

    @Test
    public void testSetContentDescription_withoutContentView_doesNothing() {
        setUpShowingMainPopup(/* contentView= */ null);

        mAppMenu.setContentDescription("Menu");

        verify(mMainPopup).getContentView();
    }

    @Test
    public void testSetContentDescription_setsDescriptionAndLiveRegion() {
        setUpShowingMainPopup(mContentView);

        mAppMenu.setContentDescription("Menu");

        assertEquals("Menu", mContentView.getContentDescription());
        assertEquals(
                View.ACCESSIBILITY_LIVE_REGION_POLITE, mContentView.getAccessibilityLiveRegion());
    }

    @Test
    public void testSetContentDescription_nullClearsDescriptionAndLiveRegion() {
        setUpShowingMainPopup(mContentView);
        mAppMenu.setContentDescription("Menu");

        mAppMenu.setContentDescription(null);

        assertNull(mContentView.getContentDescription());
        assertEquals(
                View.ACCESSIBILITY_LIVE_REGION_NONE, mContentView.getAccessibilityLiveRegion());
    }

    @Test
    public void testDismiss_destroysFlyoutController() {
        when(mHierarchicalMenuController.getFlyoutController()).thenReturn(mFlyoutController);

        mAppMenu.dismiss();

        verify(mHierarchicalMenuController).destroyFlyoutController();
    }

    @Test
    public void testDismiss_withoutFlyoutController_doesNothing() {
        mAppMenu.dismiss();

        verify(mHierarchicalMenuController, never()).destroyFlyoutController();
    }

    @Test
    public void testShow_noScreenSpace_reportsException() {
        AppMenu.setExceptionReporter(mExceptionReporter);

        showMenu(new Rect(0, 0, 1000, 0), /* isFromPointer= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<Throwable> captor = ArgumentCaptor.forClass(Throwable.class);
        verify(mExceptionReporter).onResult(captor.capture());
        assertTrue(
                captor.getValue().getMessage().startsWith("there is no screen space for app menu"));
        verify(mVisibilityDelegate).onMenuVisibilityChanged(true);
    }

    @Test
    public void testShow_badTokenException_isIgnored() {
        setUpShowingMainPopup(mContentView);
        doThrow(new WindowManager.BadTokenException())
                .when(mMainPopup)
                .showAtLocation(any(View.class), anyInt(), anyInt(), anyInt());

        showMenu(new Rect(0, 0, 1000, 1000), /* isFromPointer= */ false);

        verify(mMainPopup).showAtLocation(any(View.class), anyInt(), anyInt(), anyInt());
        verify(mVisibilityDelegate).onMenuVisibilityChanged(true);
    }

    @Test
    public void testOnKey_untrackedKeyUp_returnsFalse() {
        showMenu(new Rect(0, 0, 1000, 1000), /* isFromPointer= */ false);

        assertFalse(
                mAppMenu.onKey(
                        getAnchorView(),
                        KeyEvent.KEYCODE_BACK,
                        createKeyUpEvent(KeyEvent.KEYCODE_BACK, /* flags= */ 0)));
    }

    @Test
    public void testOnKey_trackedMenuKeyUp_dismissesMenu() {
        showMenu(new Rect(0, 0, 1000, 1000), /* isFromPointer= */ false);
        when(mHierarchicalMenuController.getFlyoutController()).thenReturn(mFlyoutController);

        assertTrue(
                mAppMenu.onKey(
                        getAnchorView(),
                        KeyEvent.KEYCODE_MENU,
                        createKeyUpEvent(KeyEvent.KEYCODE_MENU, KeyEvent.FLAG_TRACKING)));

        verify(mHierarchicalMenuController).destroyFlyoutController();
    }

    @Test
    public void testOnKey_trackedBackKeyUpNotHandled_dismissesMenu() {
        showMenu(new Rect(0, 0, 1000, 1000), /* isFromPointer= */ false);
        when(mHierarchicalMenuController.getFlyoutController()).thenReturn(mFlyoutController);
        when(mHierarchicalMenuController.handleBackPress()).thenReturn(false);

        assertTrue(
                mAppMenu.onKey(
                        getAnchorView(),
                        KeyEvent.KEYCODE_BACK,
                        createKeyUpEvent(KeyEvent.KEYCODE_BACK, KeyEvent.FLAG_TRACKING)));

        verify(mHierarchicalMenuController).destroyFlyoutController();
    }

    @Test
    public void testCreateAndShowFlyoutPopup_setsRadioGroupAccessibility() {
        showMenu(new Rect(0, 0, 1000, 1000), /* isFromPointer= */ false);
        mMenuList.add(new ListItem(AppMenuItemType.STANDARD, createMenuItemModel("Item 2")));

        AppMenuPopup flyout =
                mAppMenu.createAndShowFlyoutPopup(
                        mAdapter, getAnchorView(), () -> {}, (v, x, y, oldX, oldY) -> {});

        ListView listView = flyout.getContentView().findViewById(R.id.app_menu_list);
        AccessibilityNodeInfo info = AccessibilityNodeInfo.obtain();
        listView.onInitializeAccessibilityNodeInfo(info);
        assertEquals(RadioGroup.class.getName(), info.getClassName());
        assertEquals(2, info.getCollectionInfo().getRowCount());
        flyout.dismiss();
    }

    @Test
    public void testUpdateMenuHeightWithAnimation_cancelsRunningAnimation() {
        setUpShowingMainPopup(mContentView);
        when(mMainPopup.isShowing()).thenReturn(true);
        // Both animations target a height of 0 because no menu has been shown, so there is no menu
        // spec. They start from different heights so that their updates can be told apart.
        when(mMainPopup.getHeight()).thenReturn(1000, 100);
        mAppMenu.updateMenu(mSizingHelper, mAdapter);

        mAppMenu.updateMenuHeightWithAnimation();
        mAppMenu.updateMenuHeightWithAnimation();
        clearInvocations(mMainPopup);
        ShadowLooper.idleMainLooper(1, TimeUnit.SECONDS);

        // Heights above 100 can only come from the first animation, which should be canceled.
        verify(mMainPopup, never()).update(anyInt(), intThat(height -> height > 100));
        verify(mMainPopup, atLeastOnce()).update(anyInt(), eq(0));
    }

    @Test
    public void testGetPopupPosition_belowAnchor() {
        View anchorView = new View(mActivity);
        anchorView.layout(0, 0, 40, 50);

        int[] position =
                AppMenu.getPopupPosition(
                        new int[2],
                        /* isByPermanentButton= */ false,
                        /* isFromBottomBar= */ false,
                        /* negativeSoftwareVerticalOffset= */ 10,
                        Surface.ROTATION_0,
                        new Rect(0, 0, 1000, 1000),
                        /* padding= */ new Rect(0, 5, 0, 0),
                        anchorView,
                        /* popupWidth= */ 100,
                        /* popupHeight= */ 200,
                        View.LAYOUT_DIRECTION_LTR,
                        /* positionBelowAnchor= */ true);

        assertArrayEquals(new int[] {40 - 100, 50 - 5}, position);
    }

    @Test
    public void testClearShortcutHints() {
        PropertyModel withShortcut = createMenuItemModel("A");
        withShortcut.set(AppMenuItemProperties.SHORTCUT_TEXT, "Ctrl+T");
        PropertyModel withEmptyShortcut = createMenuItemModel("B");
        withEmptyShortcut.set(AppMenuItemProperties.SHORTCUT_TEXT, "");

        AppMenu.clearShortcutHints(
                List.of(
                        new ListItem(AppMenuItemType.STANDARD, withShortcut),
                        new ListItem(AppMenuItemType.STANDARD, withEmptyShortcut)));

        assertNull(withShortcut.get(AppMenuItemProperties.SHORTCUT_TEXT));
        assertEquals("", withEmptyShortcut.get(AppMenuItemProperties.SHORTCUT_TEXT));
    }

    @Test
    public void testShowAndFlyout_twoColumnWidth() {
        mMenuList.clear();
        mMenuList.add(new ListItem(AppMenuItemType.STANDARD, createMenuItemModel("A".repeat(165))));
        PropertyModel shortcutModel = createMenuItemModel("B");
        shortcutModel.set(AppMenuItemProperties.SHORTCUT_TEXT, "Ctrl+Shift+Backspace");
        mMenuList.add(new ListItem(AppMenuItemType.STANDARD, shortcutModel));

        showMenu(new Rect(0, 0, 1000, 1000), /* isFromPointer= */ false);
        ArgumentCaptor<AppMenuPopup> popupCaptor = ArgumentCaptor.forClass(AppMenuPopup.class);
        verify(mHierarchicalMenuController)
                .setupFlyoutController(any(), popupCaptor.capture(), any(), any());
        PopupWindow popup = popupCaptor.getValue().getMainPopup();
        Rect bgPadding = new Rect();
        popup.getContentView().getBackground().getPadding(bgPadding);

        int singleRowWidth =
                UiUtils.computeListAdapterContentDimensions(mAdapter, mAppMenu.getListView())[0];
        int expectedWidth =
                ListMenuUtils.computeMenuContentDimensions(
                        mAdapter, mAppMenu.getListView(), Set.of())[0];
        assertTrue(expectedWidth > singleRowWidth);
        assertEquals(expectedWidth, popup.getWidth() - bgPadding.left - bgPadding.right);

        AppMenuPopup flyout =
                mAppMenu.createAndShowFlyoutPopup(
                        mAdapter, getAnchorView(), () -> {}, (v, x, y, oldX, oldY) -> {});
        View flyoutContent = flyout.getContentView();
        int flyoutPadding = flyoutContent.getPaddingLeft() + flyoutContent.getPaddingRight();
        assertEquals(expectedWidth, flyoutContent.getMeasuredWidth() - flyoutPadding);
        flyout.dismiss();
    }
}
