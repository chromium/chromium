// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.hierarchicalmenu;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.ALL_MENU_ITEM_KEYS;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.ALL_SUBMENU_ITEM_KEYS;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.CLICK_LISTENER;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.ENABLED;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.IS_HIGHLIGHTED;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.MENU_ITEM;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.MENU_ITEM_ID;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.MENU_ITEM_SUBMENU_HEADER;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.MENU_ITEM_WITH_SUBMENU;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.SUBMENU_PROVIDER;
import static org.chromium.ui.hierarchicalmenu.HierarchicalMenuTestUtils.TITLE;

import android.app.Activity;
import android.content.Context;
import android.os.Looper;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;
import android.widget.ArrayAdapter;
import android.widget.ListView;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowAccessibilityManager;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.hierarchicalmenu.FlyoutController.FlyoutHandler;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController.SubmenuHeaderFactory;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link FlyoutController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FlyoutControllerUnitTest {

    private static final int TEST_MENU_ITEM_ID = 3; // Arbitrary int for testing
    private static final String TOP_LEVEL_ITEM = "Top level item";
    private static final String SUBMENU_LEVEL_0 = "Submenu level 0";
    private static final String SUBMENU_0_CHILD_1 = "Submenu 0 child 1";
    private static final String SUBMENU_LEVEL_1 = "Submenu level 1";
    private static final String SUBMENU_1_CHILD_0 = "Submenu 1 child 0";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OnClickListener mItemClickListener;
    @Mock private FlyoutHandler<Object> mFlyoutHandler;

    private ListView mListView;
    private FlyoutController<Object> mFlyoutController;
    private View.OnScrollChangeListener mMainPopupScrollListener;

    private ListItem mListItemWithModelClickCallback;
    private ListItem mSubmenuLevel1;
    private ListItem mSubmenu0Child1;
    private ListItem mSubmenuLevel0;
    private ListItem mListItemWithoutModelClickCallback;
    private HierarchicalMenuController<Object> mHierarchicalMenuController;

    private Context mContext;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        // Attach the list to a window so that it has a Handler and can send a11y events.
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mListView = new ListView(activity);
        List<String> items = new ArrayList<>();
        for (int i = 0; i < 50; i++) items.add("Item " + i);
        mListView.setAdapter(
                new ArrayAdapter<>(activity, android.R.layout.simple_list_item_1, items));
        activity.setContentView(mListView);
        ShadowLooper.idleMainLooper();

        HierarchicalMenuKeyProvider keyProvider = HierarchicalMenuTestUtils.createKeyProvider();
        SubmenuHeaderFactory headerFactory =
                (clickedItem, backRunnable) -> {
                    PropertyModel.Builder builder =
                            new PropertyModel.Builder(ALL_SUBMENU_ITEM_KEYS);
                    HierarchicalMenuController.populateDefaultHeaderProperties(
                            builder, keyProvider, clickedItem.model.get(TITLE), backRunnable);
                    return new ListItem(MENU_ITEM_SUBMENU_HEADER, builder.build());
                };

        mHierarchicalMenuController =
                new HierarchicalMenuController<>(mContext, keyProvider, headerFactory);

        mFlyoutController =
                new FlyoutController<>(
                        mFlyoutHandler,
                        HierarchicalMenuTestUtils.createKeyProvider(),
                        new Object(),
                        mHierarchicalMenuController,
                        (listener) -> mMainPopupScrollListener = listener);

        mListItemWithModelClickCallback =
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ALL_MENU_ITEM_KEYS)
                                .with(ENABLED, true)
                                .with(TITLE, SUBMENU_1_CHILD_0)
                                .with(CLICK_LISTENER, mItemClickListener)
                                .with(IS_HIGHLIGHTED, false)
                                .build());

        mSubmenuLevel1 =
                new ListItem(
                        MENU_ITEM_WITH_SUBMENU,
                        new PropertyModel.Builder(ALL_SUBMENU_ITEM_KEYS)
                                .with(TITLE, SUBMENU_LEVEL_1)
                                .with(ENABLED, true)
                                .with(
                                        SUBMENU_PROVIDER,
                                        () -> List.of(mListItemWithModelClickCallback))
                                .with(IS_HIGHLIGHTED, false)
                                .build());

        mSubmenu0Child1 =
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ALL_MENU_ITEM_KEYS)
                                .with(TITLE, SUBMENU_0_CHILD_1)
                                .with(ENABLED, true)
                                .with(MENU_ITEM_ID, TEST_MENU_ITEM_ID)
                                .with(IS_HIGHLIGHTED, false)
                                .build());
        mSubmenuLevel0 =
                new ListItem(
                        MENU_ITEM_WITH_SUBMENU,
                        new PropertyModel.Builder(ALL_SUBMENU_ITEM_KEYS)
                                .with(TITLE, SUBMENU_LEVEL_0)
                                .with(ENABLED, true)
                                .with(
                                        SUBMENU_PROVIDER,
                                        () -> List.of(mSubmenuLevel1, mSubmenu0Child1))
                                .with(IS_HIGHLIGHTED, false)
                                .build());

        mListItemWithoutModelClickCallback =
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ALL_MENU_ITEM_KEYS)
                                .with(TITLE, TOP_LEVEL_ITEM)
                                .with(ENABLED, true)
                                .with(MENU_ITEM_ID, TEST_MENU_ITEM_ID)
                                .with(IS_HIGHLIGHTED, false)
                                .build());
    }

    @Test
    public void hoverShowsFlyoutAfterDelay() {
        // Start hover on one of the items on the main menu (level 0).
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));

        // Verify that before the delay, no new window is added.
        Assert.assertEquals("There should be 1 popup.", 1, mFlyoutController.getNumberOfPopups());
        verify(mFlyoutHandler, never()).createAndShowFlyoutPopup(any(), any(), any(), any());

        // Wait for the UI delay.
        waitForUiDelay();

        // Verify that the call to create a new popup (level 1) is called.
        verify(mFlyoutHandler)
                .createAndShowFlyoutPopup(
                        eq(List.of(mSubmenuLevel1, mSubmenu0Child1)), eq(mListView), any(), any());
        Assert.assertEquals("There should be 2 popups.", 2, mFlyoutController.getNumberOfPopups());

        // Hover on an item inside the level 1 popup for long enough.
        triggerHoverEnter(mSubmenuLevel1, 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();

        // Verify that the call to create another popup (level 2) is called.
        verify(mFlyoutHandler)
                .createAndShowFlyoutPopup(
                        eq(List.of(mListItemWithModelClickCallback)), eq(mListView), any(), any());
        Assert.assertEquals("There should be 3 popups.", 3, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void hoverOnNewItemClosesAllDescendentPopups() {
        // Create level 1 and 2 popup windows.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();
        triggerHoverEnter(mSubmenuLevel1, 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();

        // Hover on a different item on the level 0 popup.
        triggerHoverEnter(
                mListItemWithoutModelClickCallback, 0, List.of(mListItemWithoutModelClickCallback));
        waitForUiDelay();

        // Popups of level 1 and 2 should be removed.
        Assert.assertEquals("There should be 1 popup.", 1, mFlyoutController.getNumberOfPopups());

        // Create level 1 and 2 popup windows.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();
        triggerHoverEnter(mSubmenuLevel1, 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();

        // Hover on a different item on the level 1 popup.
        triggerHoverEnter(mSubmenu0Child1, 1, List.of(mSubmenuLevel0, mSubmenu0Child1));
        waitForUiDelay();

        // Level 2 popup should be removed, but level 1 popup should remain.
        Assert.assertEquals("There should be 2 popups.", 2, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void hoverOnOriginalItemKeepsDirectChild() {
        // Create level 1 and 2 popup windows.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();
        triggerHoverEnter(mSubmenuLevel1, 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();

        // Hover on the original item on the level 0 popup.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();

        // Level 2 popup should be removed, but level 1 popup should remain.
        Assert.assertEquals("There should be 2 popups.", 2, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void scrollOnParentDismissesFlyouts() {
        // Create level 1 and 2 popup windows.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();
        triggerHoverEnter(mSubmenuLevel1, 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();

        Assert.assertEquals("There should be 3 popups.", 3, mFlyoutController.getNumberOfPopups());

        // Capture the scroll listener for level 1 popup.
        ArgumentCaptor<View.OnScrollChangeListener> listenerCaptor =
                ArgumentCaptor.forClass(View.OnScrollChangeListener.class);
        verify(mFlyoutHandler, times(2))
                .createAndShowFlyoutPopup(any(), any(), any(), listenerCaptor.capture());
        View.OnScrollChangeListener level1Listener = listenerCaptor.getAllValues().get(0);

        // Simulate scroll on level 1 popup.
        Assert.assertEquals(0, mListView.getFirstVisiblePosition());
        level1Listener.onScrollChange(mListView, 0, 0, 0, 0);

        scrollListViewTo(1);
        level1Listener.onScrollChange(mListView, 0, 0, 0, 0);

        // Level 2 popup should be removed, level 1 and 0 should remain.
        Assert.assertEquals("There should be 2 popups.", 2, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void scrollOnMainMenuDismissesAllFlyouts() {
        // Create level 1 and 2 popup windows.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();
        triggerHoverEnter(mSubmenuLevel1, 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();

        Assert.assertEquals("There should be 3 popups.", 3, mFlyoutController.getNumberOfPopups());

        // Simulate scroll on main menu (level 0).
        Assert.assertNotNull(mMainPopupScrollListener);

        Assert.assertEquals(0, mListView.getFirstVisiblePosition());
        mMainPopupScrollListener.onScrollChange(mListView, 0, 0, 0, 0);

        scrollListViewTo(1);
        mMainPopupScrollListener.onScrollChange(mListView, 0, 0, 0, 0);

        // All flyouts (level 1 and 2) should be removed. Only main menu (level 0) remains.
        Assert.assertEquals("There should be 1 popup.", 1, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void hoverOnDisabledOnlySubmenuDoesNotStealWindowFocus() {
        Object mainPopup = mFlyoutController.getMainPopup();
        Object flyoutPopup = new Object();
        when(mFlyoutHandler.createAndShowFlyoutPopup(any(), any(), any(), any()))
                .thenReturn(flyoutPopup);

        ListItem disabledItem =
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ALL_MENU_ITEM_KEYS)
                                .with(TITLE, "Empty")
                                .with(ENABLED, false)
                                .build());
        ListItem dividerItem = new ListItem(0, new PropertyModel());
        ListItem emptySubmenu =
                new ListItem(
                        MENU_ITEM_WITH_SUBMENU,
                        new PropertyModel.Builder(ALL_SUBMENU_ITEM_KEYS)
                                .with(TITLE, "Empty Submenu")
                                .with(ENABLED, true)
                                .with(SUBMENU_PROVIDER, () -> List.of(disabledItem, dividerItem))
                                .with(IS_HIGHLIGHTED, false)
                                .build());

        ShadowAccessibilityManager shadowA11yManager =
                shadowOf(mListView.getContext().getSystemService(AccessibilityManager.class));
        shadowA11yManager.setEnabled(true);

        triggerHoverEnter(emptySubmenu, 0, List.of(emptySubmenu));
        waitForUiDelay();

        Assert.assertEquals("There should be 2 popups.", 2, mFlyoutController.getNumberOfPopups());
        verify(mFlyoutHandler).setWindowFocus(flyoutPopup, false);
        verify(mFlyoutHandler, never()).setWindowFocus(mainPopup, false);
        List<String> announcements = new ArrayList<>();
        for (AccessibilityEvent event : shadowA11yManager.getSentAccessibilityEvents()) {
            if (event.getEventType() == AccessibilityEvent.TYPE_ANNOUNCEMENT) {
                announcements.add(event.getText().toString());
            }
        }
        Assert.assertEquals(List.of("[Empty]"), announcements);
    }

    @Test
    public void exitFlyoutFromParentItemClosesChildFlyoutOnly() {
        // Create level 1 popup window.
        triggerHoverEnter(mSubmenuLevel0, 0, List.of(mSubmenuLevel0));
        waitForUiDelay();

        Assert.assertEquals("There should be 2 popups.", 2, mFlyoutController.getNumberOfPopups());

        // Exit child flyout from index 1.
        mFlyoutController.exitFlyoutWithoutDelay(1, List.of(mSubmenuLevel0));

        Assert.assertEquals("There should be 1 popup.", 1, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void destroy_handlesReEntrantDismissCollapsingPopups() {
        Object mainPopup = mFlyoutController.getMainPopup();
        Object[] flyouts = openTwoFlyoutsWithReEntrantDismiss();

        mFlyoutController.destroy();

        InOrder order = inOrder(mFlyoutHandler);
        order.verify(mFlyoutHandler).dismissPopup(flyouts[1]);
        order.verify(mFlyoutHandler).dismissPopup(flyouts[0]);
        order.verify(mFlyoutHandler).dismissPopup(mainPopup);
        verify(mFlyoutHandler, never()).setWindowFocus(any(), /* hasFocus= */ eq(true));
        Assert.assertFalse(mSubmenuLevel0.model.get(HierarchicalMenuTestUtils.IS_EXPANDED));
        Assert.assertFalse(mSubmenuLevel1.model.get(HierarchicalMenuTestUtils.IS_EXPANDED));
        Assert.assertEquals(
                "All popups should be cleared.", 0, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void removeFlyoutWindows_handlesReEntrantDismissCollapsingPopups() {
        Object mainPopup = mFlyoutController.getMainPopup();
        Object[] flyouts = openTwoFlyoutsWithReEntrantDismiss();

        mFlyoutController.exitFlyoutWithoutDelay(/* clearFromIndex= */ 1, List.of(mSubmenuLevel0));

        InOrder order = inOrder(mFlyoutHandler);
        order.verify(mFlyoutHandler).dismissPopup(flyouts[1]);
        order.verify(mFlyoutHandler).dismissPopup(flyouts[0]);
        order.verify(mFlyoutHandler).setWindowFocus(mainPopup, /* hasFocus= */ true);
        Assert.assertEquals(
                "Only the main popup should remain.", 1, mFlyoutController.getNumberOfPopups());
    }

    @Test
    public void destroyFlyoutController_clearsReferenceBeforeDestroy() {
        Object mainPopup = new Object();
        mHierarchicalMenuController.setupFlyoutController(
                mFlyoutHandler,
                mainPopup,
                /* scrollListenerAttacher= */ listener -> {},
                /* drillDownOverrideValue= */ false);

        doAnswer(
                        invocation -> {
                            Assert.assertNull(mHierarchicalMenuController.getFlyoutController());
                            mHierarchicalMenuController.destroyFlyoutController();
                            return null;
                        })
                .when(mFlyoutHandler)
                .dismissPopup(mainPopup);

        mHierarchicalMenuController.destroyFlyoutController();

        verify(mFlyoutHandler).dismissPopup(mainPopup);
        Assert.assertNull(mHierarchicalMenuController.getFlyoutController());
    }

    /**
     * Opens two nested flyouts and stubs dismissing the deepest flyout to synchronously trigger
     * level-1 dismissal (collapsing mPopups to length 1 mid-loop).
     */
    private Object[] openTwoFlyoutsWithReEntrantDismiss() {
        Object flyout1 = new Object();
        Object flyout2 = new Object();
        List<Runnable> dismissRunnables = new ArrayList<>();
        when(mFlyoutHandler.createAndShowFlyoutPopup(any(), any(), any(), any()))
                .thenAnswer(
                        invocation -> {
                            dismissRunnables.add(invocation.getArgument(2));
                            return dismissRunnables.size() == 1 ? flyout1 : flyout2;
                        });

        triggerHoverEnter(mSubmenuLevel0, /* level= */ 0, List.of(mSubmenuLevel0));
        waitForUiDelay();
        triggerHoverEnter(mSubmenuLevel1, /* level= */ 1, List.of(mSubmenuLevel0, mSubmenuLevel1));
        waitForUiDelay();
        Assert.assertEquals("There should be 3 popups.", 3, mFlyoutController.getNumberOfPopups());

        clearInvocations((Object) mFlyoutHandler);
        doAnswer(
                        invocation -> {
                            dismissRunnables.get(0).run();
                            return null;
                        })
                .when(mFlyoutHandler)
                .dismissPopup(flyout2);
        return new Object[] {flyout1, flyout2};
    }

    private void triggerHoverEnter(ListItem item, int level, List<ListItem> path) {
        mFlyoutController.onItemHovered(item, mListView, level, path, () -> {});
    }

    private void scrollListViewTo(int position) {
        mListView.setSelection(position);
        ShadowLooper.idleMainLooper();
        Assert.assertEquals(position, mListView.getFirstVisiblePosition());
    }

    private static void waitForUiDelay() {
        shadowOf(Looper.getMainLooper()).idle();
        ShadowLooper.runMainLooperOneTask();
    }
}
