// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_ui.TabListMode;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.tab_ui.R;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link TabListCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabListCoordinatorUnitTest {
    private static final int TAB_ID = 1;
    private static final int RECYCLER_VIEW_SIZE_PX = 800;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private Profile mProfile;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private TabSwitcherDragHandler mTabSwitcherDragHandler;
    @Mock private TabListDataProvider mDataProvider;

    private final SettableNullableObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createNullable();

    private Activity mActivity;
    private MockTabModel mTabModel;
    private TabListCoordinator mCoordinator;

    @Before
    public void setUp() {
        mTabModel = new MockTabModel(mProfile, /* delegate= */ null);

        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.onDestroy();
        }
    }

    private TabListCoordinator createCoordinator(@Nullable TabListDataProvider dataProvider) {
        if (dataProvider != null) {
            when(dataProvider.supportsReorder()).thenReturn(true);
        }
        FrameLayout parentView = new FrameLayout(mActivity);
        mActivity.setContentView(parentView);
        return new TabListCoordinator(
                TabListMode.GRID,
                mActivity,
                mBrowserControlsStateProvider,
                mModalDialogManager,
                mTabModelSupplier,
                /* thumbnailProvider= */ null,
                TabListLayoutType.GROUPED,
                /* dataSharingTabManager= */ null,
                /* tabListItemOnClickListenerProvider= */ null,
                /* ungroupBarStatusHandler= */ null,
                TabActionState.CLOSABLE,
                /* selectionDelegateProvider= */ null,
                /* priceWelcomeMessageControllerSupplier= */ null,
                parentView,
                /* attachToParent= */ true,
                TabComponentId.GRID_TAB_SWITCHER,
                /* onModelTokenChange= */ null,
                /* emptyViewParent= */ null,
                /* emptyImageResId= */ 0,
                /* emptyHeadingStringResId= */ 0,
                /* emptySubheadingStringResId= */ 0,
                /* onTabGroupCreation= */ null,
                /* allowDragAndDrop= */ true,
                mTabSwitcherDragHandler,
                /* undoBarExplicitTrigger= */ null,
                /* snackbarManager= */ null,
                /* allowedSelectionCount= */ 0,
                dataProvider);
    }

    private TabGridView addAndLayoutCard(@UiType int uiType) {
        PropertyModel model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, TAB_ID)
                        .build();
        mCoordinator.getTabListModel().add(new ListItem(uiType, model));
        TabListRecyclerView recyclerView = mCoordinator.getContainerView();
        recyclerView.measure(
                View.MeasureSpec.makeMeasureSpec(RECYCLER_VIEW_SIZE_PX, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(RECYCLER_VIEW_SIZE_PX, View.MeasureSpec.EXACTLY));
        recyclerView.layout(0, 0, RECYCLER_VIEW_SIZE_PX, RECYCLER_VIEW_SIZE_PX);
        TabGridView child = (TabGridView) recyclerView.getChildAt(0);
        assertNotNull(child);
        assertTrue(child.getHeight() > 0);
        return child;
    }

    private boolean dispatchLongPressAtCenter(View child) {
        float x = child.getLeft() + child.getWidth() / 2f;
        float y = child.getTop() + child.getHeight() / 2f;
        MotionEvent event =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        x,
                        y,
                        /* metaState= */ 0);
        try {
            return mCoordinator.handleLongPress(event);
        } finally {
            event.recycle();
        }
    }

    @Test
    public void handleLongPress_WithProvider_StartsTabDrag() {
        mCoordinator = createCoordinator(mDataProvider);
        MockTab tab = new MockTab(TAB_ID, mProfile);
        when(mDataProvider.getTabById(TAB_ID)).thenReturn(tab);
        when(mTabSwitcherDragHandler.startTabDragAction(any(), eq(tab), any(), isNull()))
                .thenReturn(true);

        TabGridView child = addAndLayoutCard(UiType.TAB);
        assertTrue(dispatchLongPressAtCenter(child));
        verify(mTabSwitcherDragHandler).startTabDragAction(eq(child), eq(tab), any(), isNull());
    }

    @Test
    public void handleLongPress_WithProvider_StartsGroupDrag() {
        mCoordinator = createCoordinator(mDataProvider);
        MockTab tab = new MockTab(TAB_ID, mProfile);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        tab.setTabGroupId(tabGroupId);
        when(mDataProvider.getTabById(TAB_ID)).thenReturn(tab);
        when(mTabSwitcherDragHandler.startGroupDragAction(any(), eq(tabGroupId), any(), isNull()))
                .thenReturn(true);

        TabGridView child = addAndLayoutCard(UiType.TAB_GROUP);
        FrameLayout colorViewContainer = child.findViewById(R.id.tab_group_color_view_container);
        colorViewContainer.addView(new View(mActivity));

        assertTrue(dispatchLongPressAtCenter(child));
        verify(mTabSwitcherDragHandler)
                .startGroupDragAction(eq(child), eq(tabGroupId), any(), isNull());
    }

    @Test
    public void handleLongPress_MissingTab_ReturnsFalse() {
        mCoordinator = createCoordinator(mDataProvider);
        when(mDataProvider.getTabById(TAB_ID)).thenReturn(null);

        TabGridView child = addAndLayoutCard(UiType.TAB);
        assertFalse(dispatchLongPressAtCenter(child));
        verify(mTabSwitcherDragHandler, never()).startTabDragAction(any(), any(), any(), any());
        verify(mTabSwitcherDragHandler, never()).startGroupDragAction(any(), any(), any(), any());
    }

    @Test
    public void handleLongPress_WithoutProvider_ReadsCurrentTabModel() {
        mTabModelSupplier.set(mTabModel);
        mCoordinator = createCoordinator(/* dataProvider= */ null);
        MockTab tab = new MockTab(TAB_ID, mProfile);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        when(mTabSwitcherDragHandler.startTabDragAction(any(), eq(tab), any(), isNull()))
                .thenReturn(true);

        TabGridView child = addAndLayoutCard(UiType.TAB);
        assertTrue(dispatchLongPressAtCenter(child));
        verify(mTabSwitcherDragHandler).startTabDragAction(eq(child), eq(tab), any(), isNull());
    }
}
