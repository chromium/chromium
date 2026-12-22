// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip.reorder;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipData.Item;
import android.content.ClipDescription;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.res.Resources;
import android.graphics.Point;
import android.graphics.PointF;
import android.net.Uri;
import android.os.Build.VERSION_CODES;
import android.text.format.DateUtils;
import android.view.DragEvent;
import android.view.View;
import android.view.View.DragShadowBuilder;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;
import android.widget.TextView;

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
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowBuild;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper;
import org.chromium.chrome.browser.compositor.overlays.strip.TestTabModel;
import org.chromium.chrome.browser.dragdrop.ChromeDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeMultiTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabGroupDropDataAndroid;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadataExtractor;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragAndDropDelegate;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropResult;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;
import org.chromium.ui.dragdrop.DropDataAndroid;
import org.chromium.ui.widget.ToastManager;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.function.Supplier;

/** Tests for {@link TabStripDragHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp", sdk = VERSION_CODES.S, shadows = ShadowToast.class)
@DisableFeatures({
    ChromeFeatureList.TAB_STRIP_LINK_DRAG_DROP,
    TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS
})
public class TabStripDragHandlerTest {

    private static class TestChromeTabbedActivity extends ChromeTabbedActivity {
        private int mTaskId;
        private @SupportedProfileType int mSupportedProfileType = SupportedProfileType.UNSET;

        @Override
        public int getTaskId() {
            return mTaskId;
        }

        @Override
        public @SupportedProfileType int getSupportedProfileType() {
            return mSupportedProfileType;
        }
    }

    private static final int CURR_INSTANCE_ID = 100;
    private static final int ANOTHER_INSTANCE_ID = 200;
    private static final int TAB_ID = 1;
    private static final int TAB_ID_NOT_DRAGGED = 2;
    private static final int GROUPED_TAB_ID_1 = 3;
    private static final int GROUPED_TAB_ID_2 = 4;
    private static final int TAB_ID_2 = 5;
    private static final float VIEW_WIDTH = 5f;
    private static final int TAB_INDEX = 2;
    private static final float POS_X = 20f;
    private static final float DRAG_MOVE_DISTANCE = 5f;
    private static final String[] SUPPORTED_TAB_MIME_TYPES = {"chrome/tab"};
    private static final String[] SUPPORTED_GROUP_MIME_TYPES = {"chrome/tab-group"};
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();
    private float mPosY;
    @Rule public MockitoRule mMockitoProcessorRule = MockitoJUnit.rule();
    @Mock private DragAndDropDelegate mDragDropDelegate;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private TabContentManager mTabContentManager;
    @Mock private Profile mProfile;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TestTabModel mTabModel;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WeakReference<Context> mWeakReferenceContext;
    @Mock private MultiWindowUtils mMultiWindowUtils;
    @Mock private FaviconHelper.Natives mFaviconHelperJniMock;

    // Instances that differ for source and destination for invocations and verifications.
    @Mock private StripLayoutHelper mSourceStripLayoutHelper;
    @Mock private StripLayoutHelper mDestStripLayoutHelper;
    @Mock private MultiInstanceManager mSourceMultiInstanceManager;
    @Mock private MultiInstanceManager mDestMultiInstanceManager;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;

    private final SettableMonotonicObservableSupplier<Integer> mTabStripHeightSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createMonotonic();

    private TabStripDragHandler mSourceInstance;
    private TabStripDragHandler mDestInstance;

    private Activity mActivity;
    private ViewGroup mTabsToolbarView;
    private Tab mTabBeingDragged;
    private Tab mGroupedTab1;
    private final ArrayList<Tab> mTabGroupBeingDragged = new ArrayList<>();
    private final ArrayList<Tab> mTabsBeingDragged = new ArrayList<>();
    private TabGroupMetadata mTabGroupMetadata;
    private static final PointF DRAG_START_POINT = new PointF(250, 0);
    private static final float TAB_POSITION_X = 200f;
    private int mTabStripHeight;
    private final Context mContext = ContextUtils.getApplicationContext();
    private boolean mTabStripVisible;
    private SharedPreferencesManager mSharedPreferencesManager;
    private UserActionTester mUserActionTest;

    /** Resets the environment before each test. */
    @Before
    @SuppressWarnings("DirectInvocationOnMock")
    public void beforeTest() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mTabStripHeight = mActivity.getResources().getDimensionPixelSize(R.dimen.tab_strip_height);

        mTabStripHeightSupplier.set(mTabStripHeight);
        mTabModelSupplier.set(mTabModel);

        mPosY = mTabStripHeight - 2 * DRAG_MOVE_DISTANCE;
        mTabStripVisible = true;

        // Create and spy on a simulated tab view.
        mTabsToolbarView = new FrameLayout(mActivity);
        mTabsToolbarView.setLayoutParams(new MarginLayoutParams(150, 50));

        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        mTabBeingDragged = MockTab.createAndInitialize(TAB_ID, mProfile);
        Tab tabBeingDragged2 = MockTab.createAndInitialize(TAB_ID_2, mProfile);

        // Setup tab group being dragged.
        setupTabGroup();

        // Setup multi-tab drag.
        mTabsBeingDragged.add(mTabBeingDragged);
        mTabsBeingDragged.add(tabBeingDragged2);

        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        when(mSourceMultiInstanceManager.getCurrentInstanceId()).thenReturn(CURR_INSTANCE_ID);
        when(mDestMultiInstanceManager.getCurrentInstanceId()).thenReturn(ANOTHER_INSTANCE_ID);
        when(mDragDropDelegate.startDragAndDrop(
                        eq(mTabsToolbarView),
                        any(DragShadowBuilder.class),
                        any(DropDataAndroid.class)))
                .thenReturn(true);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getContext()).thenReturn(mWeakReferenceContext);
        when(mWeakReferenceContext.get()).thenReturn(mContext);

        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        MultiWindowUtils.setInstanceForTesting(mMultiWindowUtils);
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowUtils.setInstanceCountForTesting(2);
        MultiWindowUtils.setVisibleTabbedTaskCountForTesting(2);

        when(mFaviconHelperJniMock.init()).thenReturn(1L);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);

        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTabBeingDragged);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mTabModelSupplier);

        Supplier<Activity> activitySupplier = () -> mWindowAndroid.getActivity().get();

        mSourceInstance =
                new TabStripDragHandler(
                        mActivity,
                        () -> mSourceStripLayoutHelper,
                        () -> mTabStripVisible,
                        ObservableSuppliers.createNonNull(mTabContentManager),
                        mSourceMultiInstanceManager,
                        mDragDropDelegate,
                        mBrowserControlsStateProvider,
                        activitySupplier,
                        mTabStripHeightSupplier,
                        () -> mTabWindowManager);
        mSourceInstance.setTabModelSelector(mTabModelSelector);

        mDestInstance =
                new TabStripDragHandler(
                        mActivity,
                        () -> mDestStripLayoutHelper,
                        () -> mTabStripVisible,
                        ObservableSuppliers.createNonNull(mTabContentManager),
                        mDestMultiInstanceManager,
                        mDragDropDelegate,
                        mBrowserControlsStateProvider,
                        activitySupplier,
                        mTabStripHeightSupplier,
                        () -> mTabWindowManager);
        mDestInstance.setTabModelSelector(mTabModelSelector);

        when(mTabWindowManager.getIdForWindow(any()))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);

        when(mSourceMultiInstanceManager.closeChromeWindowIfEmpty(anyInt())).thenReturn(false);

        mSharedPreferencesManager = ChromeSharedPreferences.getInstance();
        mUserActionTest = new UserActionTester();
    }

    @After
    public void cleanup() {
        if (DragDropGlobalState.hasValue()) {
            DragDropGlobalState.clearForTesting();
        }
        ShadowToast.reset();
        ToastManager.resetForTesting();
        mSharedPreferencesManager.removeKey(
                ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_START_TIME_MS);
        mSharedPreferencesManager.removeKey(
                ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_COUNT);
    }

    @Test
    public void test_startSingleTabDragAction_withEscKeyPressCancelDrag() {
        mSourceInstance.startTabDragAction(
                mTabsToolbarView, mTabBeingDragged, DRAG_START_POINT, TAB_POSITION_X, VIEW_WIDTH);

        assertTrue(
                "Should be in the dragging process.",
                mSourceInstance.getHandleBackPressChangedSupplier().get());

        Boolean res = mSourceInstance.handleEscPress();
        assertEquals(true, res);
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(DragEvent.ACTION_DRAG_ENDED, POS_X, mPosY, DragType.SINGLE_TAB));
        assertFalse("Global state should be cleared after cancel.", DragDropGlobalState.hasValue());
        assertFalse(
                "Should not be in the dragging process after an ESC key press.",
                mSourceInstance.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void test_startTabDragAction_withTabDragDropFF_returnsTrueForValidTab() {
        DeviceInfo.setIsXrForTesting(true);
        // Act and verify.
        boolean res =
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH);
        assertTrue("startTabDragAction returned false.", res);
        verify(mDragDropDelegate)
                .startDragAndDrop(
                        eq(mTabsToolbarView),
                        any(DragShadowBuilder.class),
                        any(DropDataAndroid.class));
        assertTrue(
                "Global state instanceId not set.",
                DragDropGlobalState.getForTesting().isDragSourceInstance(CURR_INSTANCE_ID));
        assertEquals(
                "Global state tabBeingDragged not set.",
                mTabBeingDragged,
                ((ChromeTabDropDataAndroid) DragDropGlobalState.getForTesting().getData()).tab);
        assertNotNull(
                "Shadow view should not be null for XR Device.",
                mSourceInstance.getShadowViewForTesting());
    }

    @Test
    public void test_startTabDragAction_withTabLinkDragDropFF_returnsTrueForValidTab() {
        // Act and verify.
        boolean res =
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH);
        assertTrue("startTabDragAction returned false.", res);
        verify(mDragDropDelegate)
                .startDragAndDrop(
                        eq(mTabsToolbarView),
                        any(DragShadowBuilder.class),
                        any(DropDataAndroid.class));
        assertTrue(
                "Global state instanceId not set.",
                DragDropGlobalState.getForTesting().isDragSourceInstance(CURR_INSTANCE_ID));
        assertEquals(
                "Global state tabBeingDragged not set.",
                mTabBeingDragged,
                ((ChromeTabDropDataAndroid) DragDropGlobalState.getForTesting().getData()).tab);
        View shadowView = mSourceInstance.getShadowViewForTesting();
        assertNotNull("Shadow view is unexpectedly null.", shadowView);
        assertNull("Shadow view should be inflated off-tree.", shadowView.getParent());
        assertEquals(
                "Root view should not have shadow view attached.",
                0,
                mTabsToolbarView.getChildCount());
    }

    @Test
    public void test_startTabDragAction_propagatesRtlLayoutDirectionAndClearsOnDestroy() {
        int originalFlags = mActivity.getApplicationInfo().flags;
        mActivity.getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        try {
            mTabsToolbarView.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
            assertEquals(View.LAYOUT_DIRECTION_RTL, mTabsToolbarView.getLayoutDirection());
            assertTrue(
                    mSourceInstance.startTabDragAction(
                            mTabsToolbarView,
                            mTabBeingDragged,
                            DRAG_START_POINT,
                            TAB_POSITION_X,
                            VIEW_WIDTH));
            StripDragShadowView shadowView =
                    (StripDragShadowView) mSourceInstance.getShadowViewForTesting();
            assertNotNull(shadowView);
            assertEquals(View.LAYOUT_DIRECTION_RTL, shadowView.getLayoutDirection());
            assertEquals(mTabBeingDragged, shadowView.getTabForTesting());

            mSourceInstance.destroy();
            assertNull(shadowView.getTabForTesting());
        } finally {
            mActivity.getApplicationInfo().flags = originalFlags;
        }
    }

    @Test
    public void test_startTabDragAction_exceptionForInvalidTab() {
        assertThrows(
                AssertionError.class,
                () ->
                        mSourceInstance.startTabDragAction(
                                mTabsToolbarView,
                                null,
                                DRAG_START_POINT,
                                TAB_POSITION_X,
                                VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_returnFalseForDragInProgress() {
        // Set state.
        DragDropGlobalState.store(CURR_INSTANCE_ID, mock(ChromeDropDataAndroid.class), null);

        assertFalse(
                "Tab drag should not start",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_withOneTabInMultiWindowMode_ReturnsTrue() {
        when(mTabModelSelector.getTotalTabCount()).thenReturn(1);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        assertTrue(
                "Should startTabDragAction for single tab in multi-window mode.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startMultiTabDragAction_withAllTabsSelectedInMultiWindowMode_ReturnsTrue() {
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        assertTrue(
                "Should startMultiTabDragAction for all tabs in multi-window mode.",
                mSourceInstance.startMultiTabDragAction(
                        mTabsToolbarView,
                        mTabsBeingDragged,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startGroupDragAction_withOneGroupInMultiWindowMode_ReturnsTrue() {
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(2);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        assertTrue(
                "Should startGroupDragAction for last group in multi-window mode.",
                mSourceInstance.startGroupDragAction(
                        mTabsToolbarView,
                        TAB_GROUP_ID,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_withOneTabAndOneWindow_ReturnsFalse() {
        when(mTabModelSelector.getTotalTabCount()).thenReturn(1);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        MultiWindowUtils.setVisibleTabbedTaskCountForTesting(1);
        assertFalse(
                "Should block startTabDragAction for last tab when only one window is open.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startMultiTabDragAction_withAllTabsSelectedAndOneWindow_ReturnsFalse() {
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        MultiWindowUtils.setVisibleTabbedTaskCountForTesting(1);
        assertFalse(
                "Should block startMultiTabDragAction for all tabs when only one window is open.",
                mSourceInstance.startMultiTabDragAction(
                        mTabsToolbarView,
                        mTabsBeingDragged,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startGroupDragAction_withOneGroupAndOneWindow_ReturnsFalse() {
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(2);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);
        MultiWindowUtils.setVisibleTabbedTaskCountForTesting(1);
        assertFalse(
                "Should block startGroupDragAction for sole group when only one window is open.",
                mSourceInstance.startGroupDragAction(
                        mTabsToolbarView,
                        TAB_GROUP_ID,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_withOneTabAndMinimizedSecondWindow_ReturnsFalse() {
        MultiWindowUtils.setVisibleTabbedTaskCountForTesting(null);
        addVisibleChromeTabbedActivity(/* taskId= */ 1, SupportedProfileType.MIXED);
        TestChromeTabbedActivity minimizedWindow =
                addVisibleChromeTabbedActivity(/* taskId= */ 2, SupportedProfileType.MIXED);
        ApplicationStatus.onStateChangeForTesting(minimizedWindow, ActivityState.STOPPED);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(1);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);

        assertFalse(
                "Should block startTabDragAction for last tab when second window is minimized.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_withIncognitoAsWindow_filtersByProfileType() {
        MultiWindowUtils.setVisibleTabbedTaskCountForTesting(null);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        addVisibleChromeTabbedActivity(/* taskId= */ 1, SupportedProfileType.REGULAR);
        addVisibleChromeTabbedActivity(/* taskId= */ 2, SupportedProfileType.OFF_THE_RECORD);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(1);
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(true);

        // Only 1 visible REGULAR window -> last regular tab drag should be blocked.
        when(mTabModel.isOffTheRecord()).thenReturn(false);
        assertFalse(
                "Should block startTabDragAction when only visible second window is incognito.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));

        // Only 1 visible OFF_THE_RECORD window -> last incognito tab drag should be blocked.
        when(mTabModel.isOffTheRecord()).thenReturn(true);
        assertFalse(
                "Should block startTabDragAction when only visible second window is regular.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));

        // Add a second visible REGULAR window -> regular tab drag should now succeed, while
        // incognito tab drag remains blocked.
        addVisibleChromeTabbedActivity(/* taskId= */ 3, SupportedProfileType.REGULAR);
        when(mTabModel.isOffTheRecord()).thenReturn(false);
        assertTrue(
                "Should allow startTabDragAction when two visible regular windows are open.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
        mSourceInstance.onDrag(
                mTabsToolbarView, mockDragEndEvent(/* res= */ false, DragType.SINGLE_TAB));

        // isIncognitoBranded() remains false (default), so this also covers non-Incognito OTR.
        when(mTabModel.isOffTheRecord()).thenReturn(true);
        assertFalse(
                "Should still block incognito last-tab drag with only one incognito window.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    private TestChromeTabbedActivity addVisibleChromeTabbedActivity(
            int taskId, @SupportedProfileType int profileType) {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.mTaskId = taskId;
        activity.mSupportedProfileType = profileType;
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
        return activity;
    }

    @Test
    public void test_startTabDragAction_releaseTrackerTokenWhenDragDidNotStart() {
        when(mDragDropDelegate.startDragAndDrop(
                        eq(mTabsToolbarView),
                        any(DragShadowBuilder.class),
                        any(DropDataAndroid.class)))
                .thenReturn(false);

        assertFalse(
                "Tab drag should not start",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
        assertFalse("Global state should not be set", DragDropGlobalState.hasValue());
    }

    @Test
    public void test_startTabDragAction_returnFalseForNonSplitScreen() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);

        // verify.
        assertFalse(
                "Tab drag should not start",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_FullScreenWithMultipleTabs() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);

        // Verify.
        callAndVerifyAllowDragToCreateInstance(true);
    }

    @Test
    public void test_startMultiTabDragAction_FullScreenWithMultipleTabs() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(3);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);

        // Verify.
        callAndVerifyAllowMultiTabDragToCreateInstance(true);
    }

    @Test
    public void test_startTabDragAction_FullScreenWithOneTab() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(1);

        // Verify.
        assertFalse(
                "Tab drag should not start.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startMultiTabDragAction_FullScreenWithAllTabsSelected() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);

        // Verify.
        assertFalse(
                "Tab drag should not start.",
                mSourceInstance.startMultiTabDragAction(
                        mTabsToolbarView,
                        mTabsBeingDragged,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
    }

    @Test
    public void test_startTabDragAction_FullScreenWithMaxChromeInstances() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Verify.
        callAndVerifyAllowDragToCreateInstance(false);
    }

    @Test
    public void test_startMultiTabDragAction_FullScreenWithMaxChromeInstances() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(3);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Verify.
        callAndVerifyAllowMultiTabDragToCreateInstance(false);
    }

    @Test
    public void test_startTabDragAction_FullScreenWithMaxInstanceAllowlistedOEM() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);
        ShadowBuild.setManufacturer("samsung");

        callAndVerifyAllowDragToCreateInstance(true);
    }

    @Test
    public void test_startMultiTabDragAction_FullScreenWithMaxInstanceAllowlistedOEM() {
        // Set params.
        when(mMultiWindowUtils.isInMultiWindowMode(mActivity)).thenReturn(false);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(3);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);
        ShadowBuild.setManufacturer("samsung");

        callAndVerifyAllowMultiTabDragToCreateInstance(true);
    }

    @Test
    public void test_startTabDragAction_SplitScreenWithMaxChromeInstances() {
        // Set params.
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Verify.
        callAndVerifyAllowDragToCreateInstance(false);
    }

    @Test
    public void test_startMultiTabDragAction_SplitScreenWithMaxChromeInstances() {
        // Set params.
        when(mTabModelSelector.getTotalTabCount()).thenReturn(3);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Verify.
        callAndVerifyAllowMultiTabDragToCreateInstance(false);
    }

    @Test
    public void testOnProvideShadowMetrics_Xr() {
        DeviceInfo.setIsXrForTesting(true);
        doTestOnProvideShadowMetrics();
    }

    @Test
    public void testOnProvideShadowMetrics() {
        doTestOnProvideShadowMetrics();
    }

    private void doTestOnProvideShadowMetrics() {
        // Call startDrag to set class variables.
        mSourceInstance.startTabDragAction(
                mTabsToolbarView, mTabBeingDragged, DRAG_START_POINT, TAB_POSITION_X, VIEW_WIDTH);
        TabDragShadowBuilder tabDragShadowBuilder =
                (TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder();
        assert tabDragShadowBuilder != null;

        // Perform asking the TabDragShadowBuilder what is the anchor point.
        Point dragAnchor = new Point();
        tabDragShadowBuilder.onProvideShadowMetrics(new Point(), dragAnchor);

        // Validate anchor.
        Resources resources = ContextUtils.getApplicationContext().getResources();
        float headerHeight = resources.getDimension(R.dimen.tab_grid_card_header_height);
        float cardMargin = resources.getDimension(R.dimen.tab_grid_card_margin);
        float offsetX = DRAG_START_POINT.x - TAB_POSITION_X;
        int expectedX = Math.round(offsetX * resources.getDisplayMetrics().density);
        int expectedY = Math.round(headerHeight / 2 + cardMargin);
        assertEquals("Drag shadow x position is incorrect.", expectedX, dragAnchor.x);
        assertEquals("Drag shadow y position is incorrect.", expectedY, dragAnchor.y);
    }

    @Test
    public void testOnProvideShadowMetrics_clampsNegativeOffset() {
        // The touch point x is intentionally less than the tab position x, meaning the calculated
        // offset should be negative. We want to verify that this gets clamped to 0.
        float touchX = 0;
        float tabPositionX = 200;
        // Call startDrag to set class variables (with touchX < tabPositionX).
        mSourceInstance.startTabDragAction(
                mTabsToolbarView,
                mTabBeingDragged,
                new PointF(touchX, 0),
                tabPositionX,
                VIEW_WIDTH);
        TabDragShadowBuilder tabDragShadowBuilder =
                (TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder();
        assert tabDragShadowBuilder != null;

        // Perform asking the TabDragShadowBuilder what is the anchor point.
        Point dragAnchor = new Point();
        tabDragShadowBuilder.onProvideShadowMetrics(new Point(), dragAnchor);

        // Verify the x-position gets clamped to 0.
        assertEquals("Drag shadow x position should clamp to 0", 0, dragAnchor.x);
    }

    /**
     * Below tests test end to end tab and tab group drag drop flow for following combinations:
     *
     * <pre>
     * A] drop in tab strip - source instance (ie: reorder within strip).
     * B] drop in toolbar container (but outside of tab strip) - source instance.
     * C] drop outside of toolbar container - not implemented. Should be handled by
     *  {@link ChromeDragAndDropBrowserDelegateUnitTest}.
     * D] Test (A) for drop in destination instance with sub flows:
     *  D.1] drop in current model (i.e. drop incognito tab on incognito strip).
     *  D.2] drop in different model (i.e.: drop standard tab on incognito strip).
     *  D.3] With drag as window FF - hide shadow on drag enter.
     * E] Test (B) for drops in destination instance.
     * F] drag from strip to toolbar container and back to strip, drop in strip (to test re-enter).
     * G] error cases:
     *  G.1] invalid mimetype.
     *  G.2] invalid clip data.
     *  G.3] destination strip is not visible.
     * H] drag start special cases (see crbug.com/374480348):
     *  H.1] drag starts outside of the source strip - we trigger an #onDragExit after 50ms.
     *  H.2] drag starts outside of the source strip - we cancel the runnable after drag enter.
     *  H.3] drag starts outside of the source strip - we cancel the runnable after drag end.
     *  </pre>
     */
    private static final String ONDRAG_TEST_CASES = "";

    /** Test for tab drag {@link #ONDRAG_TEST_CASES} - Scenario A */
    @Test
    public void test_onDrag_dropInStrip_source() {
        doTestOnDragDropInStripSource(/* isGroupDrag= */ false);
    }

    /** Test for tab group drag {@link #ONDRAG_TEST_CASES} - Scenario A */
    @Test
    public void test_onDrag_dropInStrip_source_tabGroup() {
        doTestOnDragDropInStripSource(/* isGroupDrag= */ true);
    }

    /** Test for multi-tab drag {@link #ONDRAG_TEST_CASES} - Scenario A */
    @Test
    public void test_onDrag_dropInStrip_source_multiTab() {
        doTestOnDragDropInStripSource_multiTab();
    }

    /** Test for tab drag {@link #ONDRAG_TEST_CASES} - Scenario B */
    @Test
    public void test_onDrag_dropInToolbarContainer_source() {
        doTestOnDragDropInToolbarContainerSource(/* isGroupDrag= */ false);
    }

    /** Test for tab group drag {@link #ONDRAG_TEST_CASES} - Scenario B */
    @Test
    public void test_onDrag_dropInToolbarContainer_source_tabGroup() {
        doTestOnDragDropInToolbarContainerSource(/* isGroupDrag= */ true);
    }

    /** Test for multi-tab drag {@link #ONDRAG_TEST_CASES} - Scenario B */
    @Test
    public void test_onDrag_dropInToolbarContainer_source_multiTab() {
        doTestOnDragDropInToolbarContainerSource_multiTab();
    }

    @Test
    public void test_onDrag_unhandledDropOutside_maxChromeInstances() {
        doTestUnhandledDropOutsideWithMaxInstances(/* isGroupDrag= */ false);
    }

    @Test
    public void test_onDrag_unhandledDropOutside_maxChromeInstances_tabGroup() {
        doTestUnhandledDropOutsideWithMaxInstances(/* isGroupDrag= */ true);
    }

    @Test
    public void test_onDrag_multipleUnhandledDropsOutside_maxChromeInstances() {
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Simulate failures on day 1.
        doTriggerUnhandledDrop(4, /* isGroupDrag= */ false);

        // Force update the count start time saved in SharedPreferences for day 1 to restart count
        // for next day.
        mSharedPreferencesManager.writeLong(
                ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_START_TIME_MS,
                System.currentTimeMillis() - DateUtils.DAY_IN_MILLIS - 1);

        // Simulate a failure on day 2.
        doTriggerUnhandledDrop(1, /* isGroupDrag= */ false);
    }

    @Test
    public void test_onDrag_multipleUnhandledDropsOutside_maxChromeInstances_tabGroup() {
        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Simulate failures on day 1.
        doTriggerUnhandledDrop(4, /* isGroupDrag= */ true);

        // Force update the count start time saved in SharedPreferences for day 1 to restart count
        // for next day.
        mSharedPreferencesManager.writeLong(
                ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_START_TIME_MS,
                System.currentTimeMillis() - DateUtils.DAY_IN_MILLIS - 1);

        // Simulate a failure on day 2.
        doTriggerUnhandledDrop(1, /* isGroupDrag= */ true);
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario D.1 */
    @Test
    public void test_onDrag_dropInStrip_destination() {
        doTestDropInStripDestination(/* isGroupDrag= */ false, /* mhtmlTabTitle= */ null);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario D.1 */
    @Test
    public void test_onDrag_dropInStrip_destination_tabGroup() {
        doTestDropInStripDestination(/* isGroupDrag= */ true, /* mhtmlTabTitle= */ null);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario D.1 */
    @Test
    public void test_onDrag_dropInStrip_hasMhtmlTab_destination_tabGroup() {
        HistogramWatcher.Builder builder =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.DragDrop.TabGroup.FromStrip.Result",
                                DragDropResult.IGNORED_MHTML_TAB);
        HistogramWatcher histogramExpectation = builder.build();
        String url = "file:///example.mhtml";
        Uri uri = Uri.parse(url);
        GURL gurl = new GURL(uri.toString());
        String mhtmlTabTitle = "mhtmlTab";
        doReturn(gurl).when(mGroupedTab1).getUrl();
        doReturn(mhtmlTabTitle).when(mGroupedTab1).getTitle();
        mTabGroupMetadata =
                TabGroupMetadataExtractor.extractTabGroupMetadata(
                        mTabModel,
                        mTabGroupBeingDragged,
                        /* sourceWindowIndex= */ -1,
                        mGroupedTab1.getId());
        doTestDropInStripDestination(/* isGroupDrag= */ true, /* mhtmlTabTitle= */ mhtmlTabTitle);
        // Verify histogram recorded for ignored mhtml tab group .
        histogramExpectation.assertExpected();
    }

    /** Test for Multi-Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario D.1 */
    @Test
    public void test_onDrag_dropInStrip_destination_multiTab() {
        doTestDropInStripDestinationForMultiTab();
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario D.2 */
    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void test_onDrag_dropInStrip_differentModel_destination() {
        doTestDropInDestinationDifferentModel(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario D.2 */
    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void test_onDrag_dropInStrip_differentModel_destination_tabGroup() {
        doTestDropInDestinationDifferentModel(/* isGroupDrag= */ true);
    }

    /** Test for Multi-Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario D.2 */
    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void test_onDrag_dropInStrip_differentModel_destination_multiTab() {
        doTestDropInDestinationDifferentModel_multiTab();
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario D.2 */
    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void test_onDrag_dropInStrip_differentModel_fail_incognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        doTestDropInDestinationDifferentModel_fail(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario D.2 */
    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void test_onDrag_dropInStrip_differentModel_fail_tabGroup_incognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        doTestDropInDestinationDifferentModel_fail(/* isGroupDrag= */ true);
    }

    /** Test for Multi-Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario D.2 */
    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void test_onDrag_dropInStrip_differentModel_fail_multiTab_incognitoAsNewWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        doTestDropInDestinationDifferentModel_fail_multiTab();
    }

    /**
     * Test for {@link #ONDRAG_TEST_CASES} - Scenario D.3 - XR-specific flow currently does not
     * support moving tab groups.
     */
    @Test
    public void test_onDrag_dropInStrip_withDragAsWindowFF_destination() {
        DeviceInfo.setIsXrForTesting(true);
        new DragEventInvoker(DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                .verifyShadowVisibility(false)
                .drop(mDestInstance)
                .end(false);
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario E */
    @Test
    public void test_onDrag_dropInToolbarContainer_destination() {
        doTestDropInDestinationToolbarContainer(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario E */
    @Test
    public void test_onDrag_dropInToolbarContainer_destination_tabGroup() {
        doTestDropInDestinationToolbarContainer(/* isGroupDrag= */ true);
    }

    /** Test for Multi-Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario E */
    @Test
    public void test_onDrag_dropInToolbarContainer_destination_multiTab() {
        doTestDropInDestinationToolbarContainer_multiTab();
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario F */
    @Test
    public void test_onDrag_exitIntoToolbarAndReenterStripAndDrop_source() {
        doTestExitIntoSourceToolbarAndReenterStripAndDrop(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario F */
    @Test
    public void test_onDrag_exitIntoToolbarAndReenterStripAndDrop_source_tabGroup() {
        doTestExitIntoSourceToolbarAndReenterStripAndDrop(/* isGroupDrag= */ true);
    }

    /** Test for Multi-Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario F */
    @Test
    public void test_onDrag_exitIntoToolbarAndReenterStripAndDrop_source_multiTab() {
        doTestExitIntoSourceToolbarAndReenterStripAndDrop_multiTab();
    }

    /** Test for Tab and Tab Group Drag{@link #ONDRAG_TEST_CASES} - Scenario G.1 */
    @Test
    public void test_onDrag_invalidMimeType() {
        // Set state.
        DragDropGlobalState.store(CURR_INSTANCE_ID, mock(ChromeDropDataAndroid.class), null);

        DragEvent event = mock(DragEvent.class);
        when(event.getAction()).thenReturn(DragEvent.ACTION_DRAG_STARTED);
        when(event.getX()).thenReturn(POS_X);
        when(event.getY()).thenReturn(mPosY);
        when(event.getClipDescription())
                .thenReturn(new ClipDescription("", new String[] {"some_value"}));

        assertFalse(mSourceInstance.onDrag(mTabsToolbarView, event));
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario G.2 */
    @Test
    public void test_onDrag_invalidClipData() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder().expectNoRecords("Android.DragDrop.Tab.Type").build();
        doTestOnDragInvalidClipData(/* isGroupDrag= */ false);
        histogramExpectation.assertExpected();
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario G.2 */
    @Test
    public void test_onDrag_invalidClipData_tabGroup() {
        doTestOnDragInvalidClipData(/* isGroupDrag= */ true);
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario G.3 */
    @Test
    public void test_onDrag_destinationStripNotVisible() {
        doTestOnDragDestinationStripNotVisible(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario G.3 */
    @Test
    public void test_onDrag_destinationStripNotVisible_tabGroup() {
        doTestOnDragDestinationStripNotVisible(/* isGroupDrag= */ true);
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario H.1 */
    @Test
    public void test_onDrag_startsOutsideSourceStrip_runnableSuccess() {
        doTestOnDragStartsOutsideSourceStripRunnableSuccess(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag{@link #ONDRAG_TEST_CASES} - Scenario H.1 */
    @Test
    public void test_onDrag_startsOutsideSourceStrip_runnableSuccess_tabGroup() {
        doTestOnDragStartsOutsideSourceStripRunnableSuccess(/* isGroupDrag= */ true);
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario H.2 */
    @Test
    public void test_onDrag_startsOutsideSourceStrip_runnableCancelledOnEnter() {
        doTestOnDragStartsOutsideSourceStripRunnableCancelledOnEnter(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario H.2 */
    @Test
    public void test_onDrag_startsOutsideSourceStrip_runnableCancelledOnEnter_tabGroup() {
        doTestOnDragStartsOutsideSourceStripRunnableCancelledOnEnter(/* isGroupDrag= */ true);
    }

    /** Test for Tab Drag {@link #ONDRAG_TEST_CASES} - Scenario H.3 */
    @Test
    public void test_onDrag_startsOutsideSourceStrip_runnableCancelledOnEnd() {
        testOnDragStartsOutsideSourceStripRunnableCancelledOnEnd(/* isGroupDrag= */ false);
    }

    /** Test for Tab Group Drag {@link #ONDRAG_TEST_CASES} - Scenario H.3 */
    @Test
    public void test_onDrag_startsOutsideSourceStrip_runnableCancelledOnEnd_tabGroup() {
        testOnDragStartsOutsideSourceStripRunnableCancelledOnEnd(/* isGroupDrag= */ true);
    }

    @Test
    public void testHistogram_nonLastTabDroppedInStripDoesNotCloseWindow_source() {
        // Verify histograms.
        testNonLastTabDroppedInStripHistogram();

        // Verify the user action`TabRemovedFromGroup` is not recorded.
        assertEquals(
                "TabRemovedFromGroup should not be recorded as the tab being dragged is not in a"
                        + " tab group",
                0,
                mUserActionTest.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));
    }

    @Test
    public void testNonLastTabDroppedInStrip_RecordTabRemovedFromGroup() {
        // The tab being dragged is in a tab group.
        when(mTabModel.isTabInTabGroup(mTabBeingDragged)).thenReturn(true);

        // Verify histograms.
        testNonLastTabDroppedInStripHistogram();

        // Verify the user action`TabRemovedFromGroup` is recorded.
        assertEquals(
                "TabRemovedFromGroup should be recorded",
                1,
                mUserActionTest.getActionCount("MobileToolbarReorderTab.TabRemovedFromGroup"));
    }

    @Test
    public void testHistogram_lastTabDroppedInStripClosesWindow_source() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.Tab.SourceWindowClosed", true);
        // When the last tab is dragged/dropped, the source window will be closed.
        when(mSourceMultiInstanceManager.closeChromeWindowIfEmpty(anyInt())).thenReturn(true);

        invokeDropInDestinationStrip(/* dragEndRes= */ true, /* isGroupDrag= */ false);

        histogramExpectation.assertExpected();
    }

    @Test
    public void testHistogram_lastTabDragUnhandled_source() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.DragDrop.Tab.SourceWindowClosed")
                        .build();
        when(mSourceMultiInstanceManager.closeChromeWindowIfEmpty(anyInt())).thenReturn(false);

        // Assume that the drag was not handled.
        new DragEventInvoker(DragType.SINGLE_TAB).dragExit(mSourceInstance).end(false);

        histogramExpectation.assertExpected();
    }

    /** Tests fix for crash reported in crbug.com/327449234. */
    @Test
    public void test_onDrag_nullClipDescription() {
        // Mock drag event with null ClipDescription.
        DragEvent event =
                mockDragEvent(DragEvent.ACTION_DRAG_STARTED, POS_X, mPosY, DragType.SINGLE_TAB);
        when(event.getClipDescription()).thenReturn(null);

        // No exception should be thrown when #onDragStart is invoked.
        assertFalse(
                "#onDragStart should not be handled when ClipDescription is null.",
                mSourceInstance.onDrag(mTabsToolbarView, event));
    }

    /**
     * Tests fix for crash reported in crbug.com/379842187 when dropping tabs from a different
     * channel.
     */
    @Test
    public void test_onDrag_tabFromDifferentChannel() {
        assertFalse(
                "#onDragStart should return false when no global tab state exists.",
                mSourceInstance.onDrag(
                        mTabsToolbarView,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED, POS_X, mPosY, DragType.SINGLE_TAB)));
    }

    @Test
    public void test_onDrop_ChromeHandledDrop() {
        // Drop in destination strip.
        new DragEventInvoker(DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .dragEnter(mDestInstance)
                .drop(mDestInstance)
                .verifyNotifyChromeHandledDrop(/* didChromeHandleDrop= */ true)
                .end(/* res= */ true);

        // Verify the #onDragEnd runnable is not posted.
        assertFalse(
                "#onDragEnd runnable should not be posted.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragEndRunnableForTesting()));
    }

    @Test
    public void test_onDrop_ChromeDidNotHandleDrop() {
        // End without dropping on either strip.
        new DragEventInvoker(DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .dragEnter(mDestInstance)
                .verifyNotifyChromeHandledDrop(/* didChromeHandleDrop= */ false)
                .end(/* res= */ true);

        // Verify that the #onDragEnd runnable is posted.
        assertTrue(
                "#onDragEnd runnable should not be posted.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragEndRunnableForTesting()));

        // Start a new drag and verify that the #onDragEnd runnable was removed.
        new DragEventInvoker(DragType.SINGLE_TAB);
        assertFalse(
                "#onDragEnd runnable should not be posted.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragEndRunnableForTesting()));
    }

    @Test
    public void testDestroy_removesPendingOnDragExitRunnable() {
        startDragAction(DragType.SINGLE_TAB);
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(DragEvent.ACTION_DRAG_STARTED, POS_X, mPosY, DragType.SINGLE_TAB));
        assertTrue(
                "#onDragExit runnable should be posted.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragExitRunnableForTesting()));

        mSourceInstance.destroy();
        assertFalse(
                "#onDragExit runnable should be removed on destroy.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragExitRunnableForTesting()));
    }

    @Test
    public void testDestroy_removesPendingOnDragEndRunnable() {
        new DragEventInvoker(DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .dragEnter(mDestInstance)
                .verifyNotifyChromeHandledDrop(/* didChromeHandleDrop= */ false)
                .end(/* res= */ true);
        assertTrue(
                "#onDragEnd runnable should be posted.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragEndRunnableForTesting()));

        mSourceInstance.destroy();
        assertFalse(
                "#onDragEnd runnable should be removed on destroy.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragEndRunnableForTesting()));
    }

    private void doTestOnDragDropInStripSource(boolean isGroupDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");
        String reorderHistogram =
                String.format(
                        "Android.DragDrop.%s.ReorderStripWithDragDrop",
                        isGroupDrag ? "TabGroup" : "Tab");
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectBooleanRecord(reorderHistogram, false)
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .build();

        new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                .drop(mSourceInstance)
                .end(true);

        // Verify appropriate events are generated.
        // Strip prepares for drop on drag enter.
        verify(mSourceStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Stop reorder on drop and drag end.
        verify(mSourceStripLayoutHelper, times(2)).stopReorderMode(false);
        // Verify view not moved.
        verifyViewNotMovedToWindow(isGroupDrag);
        // Verify destination strip not invoked.
        verifyNoInteractions(mDestStripLayoutHelper);
        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestOnDragDropInStripSource_multiTab() {
        String resultHistogram = "Android.DragDrop.MultiTab.FromStrip.Result";
        String reorderHistogram = "Android.DragDrop.MultiTab.ReorderStripWithDragDrop";
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectBooleanRecord(reorderHistogram, false)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .build();

        new DragEventInvoker(DragType.MULTI_TAB).drop(mSourceInstance).end(true);

        // Verify appropriate events are generated.
        // Strip prepares for drop on drag enter.
        verify(mSourceStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Stop reorder on drop and drag end.
        verify(mSourceStripLayoutHelper, times(2)).stopReorderMode(false);
        // Verify view not moved.
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
        // Verify destination strip not invoked.
        verifyNoInteractions(mDestStripLayoutHelper);
        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestOnDragDropInToolbarContainerSource(boolean isGroupDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.IGNORED_TOOLBAR)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.ReorderStripWithDragDrop")
                        .build();
        new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                // Drag our of strip but within toolbar container.
                .dragLocationY(mSourceInstance, 3 * DRAG_MOVE_DISTANCE)
                // Shadow visible when drag moves out of strip.
                .verifyShadowVisibility(true)
                .drop(mSourceInstance)
                .end(false);

        // Verify appropriate events are generated.
        // Strip prepares for drop on drag enter.
        verify(mSourceStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Strip clears state for drop on drag exit.
        verify(mSourceStripLayoutHelper, times(1)).handleDragExit(anyBoolean(), anyBoolean());
        // Verify view is not moved since drop is on source toolbar.
        verifyViewNotMovedToWindow(isGroupDrag);
        // Verify tab cleared.
        verify(mSourceStripLayoutHelper, times(1)).stopReorderMode(false);
        // Verify destination strip not invoked.
        verifyNoInteractions(mDestStripLayoutHelper);
        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestOnDragDropInToolbarContainerSource_multiTab() {
        String resultHistogram = "Android.DragDrop.MultiTab.FromStrip.Result";
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.IGNORED_TOOLBAR)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.ReorderStripWithDragDrop")
                        .build();
        new DragEventInvoker(DragType.MULTI_TAB)
                // Drag our of strip but within toolbar container.
                .dragLocationY(mSourceInstance, 3 * DRAG_MOVE_DISTANCE)
                // Shadow visible when drag moves out of strip.
                .verifyShadowVisibility(true)
                .drop(mSourceInstance)
                .end(false);

        // Verify appropriate events are generated.
        // Strip prepares for drop on drag enter.
        verify(mSourceStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Strip clears state for drop on drag exit.
        verify(mSourceStripLayoutHelper, times(1)).handleDragExit(anyBoolean(), anyBoolean());
        // Verify view is not moved since drop is on source toolbar.
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
        // Verify tab cleared.
        verify(mSourceStripLayoutHelper, times(1)).stopReorderMode(false);
        // Verify destination strip not invoked.
        verifyNoInteractions(mDestStripLayoutHelper);
        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestUnhandledDropOutsideWithMaxInstances(boolean isGroupDrag) {
        HistogramWatcher.Builder builder =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.DragDrop.Tab.FromStrip.Result",
                                DragDropResult.IGNORED_MAX_INSTANCES)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop");
        HistogramWatcher histogramExpectation = builder.build();

        MultiWindowUtils.setInstanceCountForTesting(5);
        MultiWindowUtils.setMaxInstancesForTesting(5);

        new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .end(false);

        verify(mSourceMultiInstanceManager).showInstanceCreationLimitMessage();
        if (!isGroupDrag) {
            histogramExpectation.assertExpected();
        }
    }

    private void doTriggerUnhandledDrop(int failureCount, boolean isGroupDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");
        String failureHistogram = "Android.DragDrop.TabOrGroup.MaxInstanceFailureCount";
        var histogramBuilder =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                resultHistogram,
                                DragDropResult.IGNORED_MAX_INSTANCES,
                                failureCount);

        // Set histogram expectation.
        for (int i = 0; i < failureCount; i++) {
            histogramBuilder = histogramBuilder.expectIntRecord(failureHistogram, i + 1);
        }
        var histogramExpectation = histogramBuilder.build();

        // Simulate unhandled tab drops |failureCount| number of times.
        for (int i = 0; i < failureCount; i++) {
            new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                    .dragExit(mSourceInstance)
                    .end(false);
        }

        // Verify that the count is correctly updated in SharedPreferences and the histogram is
        // emitted as expected.
        String maxInstanceFailureKey =
                ChromePreferenceKeys.TAB_OR_GROUP_TEARING_MAX_INSTANCES_FAILURE_COUNT;
        assertEquals(
                "Tab drag max-instance failure count saved in shared prefs is incorrect.",
                failureCount,
                mSharedPreferencesManager.readInt(maxInstanceFailureKey));
        histogramExpectation.assertExpected();
    }

    private void doTestDropInStripDestination(boolean isGroupDrag, String mhtmlTabTitle) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");
        String typeHistogram =
                String.format("Android.DragDrop.%s.Type", isGroupDrag ? "TabGroup" : "Tab");
        HistogramWatcher.Builder builder =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectIntRecord(typeHistogram, DragDropType.TAB_STRIP_TO_TAB_STRIP)
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .expectNoRecords("Android.DragDrop.TabGroup.ReorderStripWithDragDrop");
        HistogramWatcher histogramExpectation = builder.build();

        when(mDestStripLayoutHelper.getTabIndexForTabDrop(anyFloat(), anyBoolean()))
                .thenReturn(TAB_INDEX);

        // Invoke drop.
        invokeDropInDestinationStrip(/* dragEndRes= */ mhtmlTabTitle == null, isGroupDrag);

        // Verify - drop failed and toast is shown for group that has mhtml tab.
        if (mhtmlTabTitle != null) {
            verifyViewNotMovedToWindow(isGroupDrag);
            verifyToast(
                    ContextUtils.getApplicationContext()
                            .getString(R.string.tab_cannot_be_moved, mhtmlTabTitle));
            return;
        }

        // Verify view moved to window.
        verifyViewMovedToWindow(isGroupDrag, TAB_INDEX);

        // Verify reorder mode cleared.
        verify(mSourceStripLayoutHelper, times(1)).stopReorderMode(false);
        // Verify destination strip calls.
        verify(mDestStripLayoutHelper)
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        verify(mDestStripLayoutHelper).stopReorderMode(false);

        assertNull(ShadowToast.getLatestToast());
        histogramExpectation.assertExpected();
    }

    private void doTestDropInStripDestinationForMultiTab() {
        when(mDestStripLayoutHelper.getTabIndexForTabDrop(anyFloat(), anyBoolean()))
                .thenReturn(TAB_INDEX);

        // Invoke drop.
        new DragEventInvoker(DragType.MULTI_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                .verifyShadowVisibility(true)
                .drop(mDestInstance)
                .end(true);

        // Verify view moved to window.
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(ANOTHER_INSTANCE_ID),
                        eq(mTabsBeingDragged),
                        eq(TAB_INDEX),
                        eq(-1),
                        eq(true));
        List<Integer> tabIds = new ArrayList<>();
        for (Tab tab : mTabsBeingDragged) {
            tabIds.add(tab.getId());
        }
        verify(mDestStripLayoutHelper, times(1))
                .maybeMergeToGroupOnDrop(eq(tabIds), eq(TAB_INDEX), eq(false));

        // Verify reorder mode cleared.
        verify(mSourceStripLayoutHelper, times(1)).stopReorderMode(false);
        // Verify destination strip calls.
        verify(mDestStripLayoutHelper)
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        verify(mDestStripLayoutHelper).stopReorderMode(false);

        assertNull(ShadowToast.getLatestToast());
    }

    private void doTestDropInDestinationDifferentModel(boolean isGroupDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");
        String typeHistogram =
                String.format("Android.DragDrop.%s.Type", isGroupDrag ? "TabGroup" : "Tab");
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectIntRecord(typeHistogram, DragDropType.TAB_STRIP_TO_TAB_STRIP)
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .expectNoRecords("Android.DragDrop.TabGroup.ReorderStripWithDragDrop")
                        .build();

        // Destination tab model is incognito.
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        TabModel standardModelDestination = mock(TabModel.class);
        when(standardModelDestination.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(false)).thenReturn(standardModelDestination);
        when(standardModelDestination.getCount()).thenReturn(5);

        // Verify - View moved to destination window at end.
        invokeDropInDestinationStrip(/* dragEndRes= */ true, isGroupDrag);
        verifyViewMovedToWindow(isGroupDrag, /* index= */ 5);

        // Verify toast.
        verifyToast(
                ContextUtils.getApplicationContext()
                        .getString(R.string.tab_dropped_different_model));
        assertNotNull(ShadowToast.getLatestToast());

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestDropInDestinationDifferentModel_multiTab() {
        String resultHistogram = "Android.DragDrop.MultiTab.FromStrip.Result";
        String typeHistogram = "Android.DragDrop.MultiTab.Type";
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectIntRecord(typeHistogram, DragDropType.TAB_STRIP_TO_TAB_STRIP)
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .build();

        // Destination tab model is incognito.
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        TabModel standardModelDestination = mock(TabModel.class);
        when(standardModelDestination.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(false)).thenReturn(standardModelDestination);
        when(standardModelDestination.getCount()).thenReturn(5);

        // Verify - View moved to destination window at end.
        new DragEventInvoker(DragType.MULTI_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                .verifyShadowVisibility(true)
                .drop(mDestInstance)
                .end(true);
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(ANOTHER_INSTANCE_ID), eq(mTabsBeingDragged), eq(5), eq(-1), eq(true));

        // Verify toast.
        verifyToast(
                ContextUtils.getApplicationContext()
                        .getString(R.string.tab_dropped_different_model));
        assertNotNull(ShadowToast.getLatestToast());

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestDropInDestinationDifferentModel_fail(boolean isGroupDrag) {
        // Destination tab model is incognito.
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        TabModel standardModelDestination = mock(TabModel.class);
        when(standardModelDestination.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(false)).thenReturn(standardModelDestination);
        when(standardModelDestination.getCount()).thenReturn(5);

        // Verify - View did not moved to destination window at end.
        invokeDropInDestinationStrip(/* dragEndRes= */ false, isGroupDrag);
        verifyViewNotMovedToWindow(isGroupDrag);
    }

    private void doTestDropInDestinationDifferentModel_fail_multiTab() {
        // Destination tab model is incognito.
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        TabModel standardModelDestination = mock(TabModel.class);
        when(standardModelDestination.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getModel(false)).thenReturn(standardModelDestination);
        when(standardModelDestination.getCount()).thenReturn(5);

        // Verify - View did not moved to destination window at end.
        new DragEventInvoker(DragType.MULTI_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                .verifyShadowVisibility(true)
                .drop(mDestInstance)
                .end(true);
        verifyViewNotMovedToWindow(/* isGroupDrag= */ false);
    }

    private void doTestDropInDestinationToolbarContainer(boolean isGroupDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");

        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.IGNORED_TOOLBAR)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.ReorderStripWithDragDrop")
                        .build();
        new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                // Move to toolbar container outside of tab strip.
                .dragLocationY(mDestInstance, 3 * DRAG_MOVE_DISTANCE)
                .verifyShadowVisibility(true)
                .drop(mDestInstance)
                .end(false);

        // Verify appropriate events are generated.
        // Source strip prepares for drop on drag enter.
        verify(mSourceStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Source strip clears state for drop on drag exit.
        verify(mSourceStripLayoutHelper, times(1)).handleDragExit(anyBoolean(), anyBoolean());
        // Destination strip prepares for drop on drag enter.
        verify(mDestStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Destination strip clears state for drop on drag exit.
        verify(mDestStripLayoutHelper, times(1)).handleDragExit(anyBoolean(), anyBoolean());

        // Verify not moved.
        verifyViewNotMovedToWindow(isGroupDrag);

        // Verify tab cleared.
        verify(mSourceStripLayoutHelper, times(1)).stopReorderMode(false);

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestDropInDestinationToolbarContainer_multiTab() {
        String resultHistogram = "Android.DragDrop.MultiTab.FromStrip.Result";

        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.IGNORED_TOOLBAR)
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .expectNoRecords("Android.DragDrop.Tab.ReorderStripWithDragDrop")
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.TabGroup.ReorderStripWithDragDrop")
                        .build();
        new DragEventInvoker(DragType.MULTI_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                // Move to toolbar container outside of tab strip.
                .dragLocationY(mDestInstance, 3 * DRAG_MOVE_DISTANCE)
                .verifyShadowVisibility(true)
                .drop(mDestInstance)
                .end(false);

        // Verify appropriate events are generated.
        // Source strip prepares for drop on drag enter.
        verify(mSourceStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Source strip clears state for drop on drag exit.
        verify(mSourceStripLayoutHelper, times(1)).handleDragExit(anyBoolean(), anyBoolean());
        // Destination strip prepares for drop on drag enter.
        verify(mDestStripLayoutHelper, times(1))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Destination strip clears state for drop on drag exit.
        verify(mDestStripLayoutHelper, times(1)).handleDragExit(anyBoolean(), anyBoolean());

        // Verify not moved.
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());

        // Verify tab cleared.
        verify(mSourceStripLayoutHelper, times(1)).stopReorderMode(false);

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestExitIntoSourceToolbarAndReenterStripAndDrop(boolean isGroupDrag) {
        String resultHistogram =
                String.format(
                        "Android.DragDrop.%s.FromStrip.Result", isGroupDrag ? "TabGroup" : "Tab");
        String reorderHistogram =
                String.format(
                        "Android.DragDrop.%s.ReorderStripWithDragDrop",
                        isGroupDrag ? "TabGroup" : "Tab");
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectBooleanRecord(reorderHistogram, true)
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .build();

        new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                .dragLocationY(mSourceInstance, 3 * DRAG_MOVE_DISTANCE) // move to toolbar
                .verifyShadowVisibility(true)
                .dragLocationY(mSourceInstance, -3 * DRAG_MOVE_DISTANCE) // move back to strip
                .verifyShadowVisibility(false)
                .drop(mSourceInstance)
                .end(true);

        // Verify appropriate events are generated.
        // Strip prepares for drop on drag enter. Entered twice.
        verify(mSourceStripLayoutHelper, times(2))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Stop reorder on drop and drag end.
        verify(mSourceStripLayoutHelper, times(2)).stopReorderMode(false);

        // Verify not moved.
        verifyViewNotMovedToWindow(isGroupDrag);

        // Verify destination strip not invoked.
        verifyNoInteractions(mDestStripLayoutHelper);

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestExitIntoSourceToolbarAndReenterStripAndDrop_multiTab() {
        String resultHistogram = "Android.DragDrop.MultiTab.FromStrip.Result";
        String reorderHistogram = "Android.DragDrop.MultiTab.ReorderStripWithDragDrop";
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(resultHistogram, DragDropResult.SUCCESS)
                        .expectBooleanRecord(reorderHistogram, true)
                        .expectNoRecords("Android.DragDrop.TabGroup.Type")
                        .expectNoRecords("Android.DragDrop.Tab.Type")
                        .build();

        new DragEventInvoker(DragType.MULTI_TAB)
                .dragLocationY(mSourceInstance, 3 * DRAG_MOVE_DISTANCE) // move to toolbar
                .verifyShadowVisibility(true)
                .dragLocationY(mSourceInstance, -3 * DRAG_MOVE_DISTANCE) // move back to strip
                .verifyShadowVisibility(false)
                .drop(mSourceInstance)
                .end(true);

        // Verify appropriate events are generated.
        // Strip prepares for drop on drag enter. Entered twice.
        verify(mSourceStripLayoutHelper, times(2))
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
        // Stop reorder on drop and drag end.
        verify(mSourceStripLayoutHelper, times(2)).stopReorderMode(false);

        // Verify not moved.
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());

        // Verify destination strip not invoked.
        verifyNoInteractions(mDestStripLayoutHelper);

        // Verify histograms.
        histogramExpectation.assertExpected();
    }

    private void doTestOnDragInvalidClipData(boolean isGroupDrag) {
        // Set state.
        DragDropGlobalState.store(CURR_INSTANCE_ID, mock(ChromeDropDataAndroid.class), null);

        // Trigger drop with invalid tabId.
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        DragEvent event;
        if (isGroupDrag) {
            event =
                    mockDragEvent(
                            DragEvent.ACTION_DROP,
                            POS_X,
                            mPosY,
                            /* tab= */ null,
                            mTabGroupMetadata,
                            DragType.TAB_GROUP);
            mSourceInstance.onDrag(mTabsToolbarView, event);

            // Verify - Move to new window not invoked.
            verify(mMultiInstanceOrchestrator, never())
                    .moveTabGroupToWindowByIdChecked(anyInt(), any(), anyInt(), anyBoolean());
        } else {
            event =
                    mockDragEvent(
                            DragEvent.ACTION_DROP,
                            POS_X,
                            mPosY,
                            MockTab.createAndInitialize(TAB_ID_NOT_DRAGGED, mProfile),
                            mTabGroupMetadata,
                            DragType.SINGLE_TAB);
            mSourceInstance.onDrag(mTabsToolbarView, event);

            // Verify - Move to new window not invoked.
            verify(mMultiInstanceOrchestrator, never())
                    .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
        }
    }

    private void doTestOnDragDestinationStripNotVisible(boolean isGroupDrag) {
        mTabStripVisible = false;

        // Start drag action.
        startDragAction(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB);

        boolean res =
                mDestInstance.onDrag(
                        mTabsToolbarView,
                        mockDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                POS_X,
                                mPosY,
                                isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        assertFalse("onDrag should return false.", res);
    }

    private void doTestOnDragStartsOutsideSourceStripRunnableSuccess(boolean isGroupDrag) {
        // Start drag action. Forgo DragEventInvoker, since it mocks the drag enter on start.
        startDragAction(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB);

        // Verify the drag shadow begins invisible after ACTION_DRAG_STARTED.
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        assertFalse(
                "Drag shadow should not yet be visible.",
                ((TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder())
                        .getShowDragShadow());

        // Verify the drag shadow is visible after the runnable completes.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(
                "Drag shadow should now be visible.",
                ((TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder())
                        .getShowDragShadow());
    }

    private void doTestOnDragStartsOutsideSourceStripRunnableCancelledOnEnter(boolean isGroupDrag) {
        // Start drag action. Forgo DragEventInvoker, since it mocks the drag enter on start.
        startDragAction(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB);

        // Verify the drag shadow begins invisible after ACTION_DRAG_STARTED.
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        assertFalse(
                "Drag shadow should not yet be visible.",
                ((TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder())
                        .getShowDragShadow());

        // Verify the drag shadow is not visible as the runnable has been cancelled after
        // #onDragEnter. Not triggered until ACTiON_DRAG_LOCATION since the drag's y-position is
        // needed to verify the tab strip part of the view was entered.
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_ENTERED,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_LOCATION,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertFalse(
                "Drag shadow should still not visible.",
                ((TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder())
                        .getShowDragShadow());
    }

    private void testOnDragStartsOutsideSourceStripRunnableCancelledOnEnd(boolean isGroupDrag) {
        // Start drag action. Forgo DragEventInvoker, since it mocks the drag enter on start.
        startDragAction(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB);

        // Verify the drag shadow begins invisible after ACTION_DRAG_STARTED.
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        assertTrue(
                "#onDragExit runnable should be posted.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragExitRunnableForTesting()));

        // Verify the runnable has been cancelled after ACTION_DRAG_ENDED.
        mSourceInstance.onDrag(
                mTabsToolbarView,
                mockDragEvent(
                        DragEvent.ACTION_DRAG_ENDED,
                        POS_X,
                        mPosY,
                        isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB));
        assertFalse(
                "#onDragExit runnable should be cleared.",
                mSourceInstance
                        .getHandlerForTesting()
                        .hasCallbacks(mSourceInstance.getOnDragExitRunnableForTesting()));
    }

    private void testNonLastTabDroppedInStripHistogram() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.Tab.SourceWindowClosed", false);
        when(mSourceMultiInstanceManager.closeChromeWindowIfEmpty(anyInt())).thenReturn(false);

        invokeDropInDestinationStrip(/* dragEndRes= */ true, /* isGroupDrag= */ false);

        histogramExpectation.assertExpected();
    }

    private void invokeDropInDestinationStrip(boolean dragEndRes, boolean isGroupDrag) {
        new DragEventInvoker(isGroupDrag ? DragType.TAB_GROUP : DragType.SINGLE_TAB)
                .dragExit(mSourceInstance)
                .verifyShadowVisibility(true)
                .dragEnter(mDestInstance)
                .verifyShadowVisibility(true)
                .drop(mDestInstance)
                .end(dragEndRes);
    }

    enum DragType {
        SINGLE_TAB,
        MULTI_TAB,
        TAB_GROUP
    }

    class DragEventInvoker {

        private final DragType mDragType;

        DragEventInvoker(DragType dragType) {
            mDragType = dragType;
            // Start drag action.
            startDragAction(mDragType);
            // drag invokes DRAG_START and DRAG_ENTER on source and DRAG_START on destination.
            mSourceInstance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_STARTED, POS_X, mPosY, mDragType));
            mDestInstance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_STARTED, POS_X, mPosY, mDragType));
            mSourceInstance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_ENTERED, POS_X, mPosY, mDragType));
            // Move within the tab strip area to set lastX / lastY.
            mSourceInstance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_LOCATION, POS_X + 10, mPosY, mDragType));
            // Verify shadow is not visible.
            verifyShadowVisibility(false);
        }

        public DragEventInvoker dragLocationY(TabStripDragHandler instance, float distance) {
            mPosY += distance;
            instance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_LOCATION, POS_X, mPosY, mDragType));
            return this;
        }

        public DragEventInvoker dragExit(TabStripDragHandler instance) {
            instance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_EXITED, /* x= */ 0, /* y= */ 0, mDragType));
            return this;
        }

        public DragEventInvoker dragEnter(TabStripDragHandler instance) {
            mPosY = mTabStripHeight - 2 * DRAG_MOVE_DISTANCE;
            instance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_ENTERED, POS_X, mPosY, mDragType));
            // Also trigger DRAG_LOCATION following DRAG_ENTERED since enter is no-op in
            // implementation.
            instance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DRAG_LOCATION, POS_X, mPosY, mDragType));
            return this;
        }

        public DragEventInvoker drop(TabStripDragHandler instance) {
            instance.onDrag(
                    mTabsToolbarView,
                    mockDragEvent(DragEvent.ACTION_DROP, POS_X, mPosY, mDragType));
            return this;
        }

        public DragEventInvoker end(boolean res) {
            mDestInstance.onDrag(mTabsToolbarView, mockDragEndEvent(res, mDragType));
            mSourceInstance.onDrag(mTabsToolbarView, mockDragEndEvent(res, mDragType));
            assertFalse(
                    "Global state should be cleared on all drag end",
                    DragDropGlobalState.hasValue());
            return this;
        }

        public DragEventInvoker verifyShadowVisibility(boolean visible) {
            assertEquals(
                    "Drag shadow visibility does not match.",
                    visible,
                    ((TabDragShadowBuilder) DragDropGlobalState.getDragShadowBuilder())
                            .getShowDragShadow());
            return this;
        }

        public DragEventInvoker verifyNotifyChromeHandledDrop(boolean didChromeHandleDrop) {
            assertEquals(
                    "Unexpected value for #didChromeHandleDrop.",
                    didChromeHandleDrop,
                    DragDropGlobalState.didChromeHandleDrop());
            return this;
        }
    }

    private DragEvent mockDragEndEvent(boolean res, DragType dragType) {
        DragEvent dragEvent =
                mockDragEvent(
                        DragEvent.ACTION_DRAG_ENDED,
                        /* x= */ 0f,
                        /* y= */ 0f,
                        mTabBeingDragged,
                        mTabGroupMetadata,
                        dragType);
        when(dragEvent.getResult()).thenReturn(res);
        return dragEvent;
    }

    private DragEvent mockDragEvent(int action, float x, float y, DragType dragType) {
        return mockDragEvent(action, x, y, mTabBeingDragged, mTabGroupMetadata, dragType);
    }

    private DragEvent mockDragEvent(
            int action,
            float x,
            float y,
            Tab tab,
            TabGroupMetadata tabGroupMetadata,
            DragType dragType) {
        DragEvent event = mock(DragEvent.class);
        ChromeDropDataAndroid dropData;
        String[] mimeTypes;
        switch (dragType) {
            case SINGLE_TAB:
                dropData = new ChromeTabDropDataAndroid.Builder().withTab(tab).build();
                mimeTypes = SUPPORTED_TAB_MIME_TYPES;
                break;
            case MULTI_TAB:
                dropData =
                        new ChromeMultiTabDropDataAndroid.Builder()
                                .withTabs(mTabsBeingDragged)
                                .build();
                mimeTypes = new String[] {"chrome/multi-tab"};
                break;
            case TAB_GROUP:
                dropData =
                        new ChromeTabGroupDropDataAndroid.Builder()
                                .withTabGroupMetadata(tabGroupMetadata)
                                .withTabs(Collections.singletonList(tab))
                                .build();
                mimeTypes = SUPPORTED_GROUP_MIME_TYPES;
                break;
            default:
                throw new IllegalArgumentException("Invalid drag type.");
        }

        when(event.getClipData())
                .thenReturn(
                        new ClipData(
                                null,
                                mimeTypes,
                                new Item(dropData.buildTabClipDataText(mContext), null)));
        when(event.getClipDescription()).thenReturn(new ClipDescription("", mimeTypes));
        when(event.getAction()).thenReturn(action);
        when(event.getX()).thenReturn(x);
        when(event.getY()).thenReturn(y);
        return event;
    }

    private void callAndVerifyAllowDragToCreateInstance(boolean expectedAllowDragToCreateInstance) {
        // Verify.
        assertTrue(
                "Tab drag should start.",
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
        var dropDataCaptor = ArgumentCaptor.forClass(ChromeDropDataAndroid.class);
        verify(mDragDropDelegate)
                .startDragAndDrop(
                        eq(mTabsToolbarView),
                        any(DragShadowBuilder.class),
                        dropDataCaptor.capture());
        assertEquals(
                "DropData.allowDragToCreateInstance value is not as expected.",
                expectedAllowDragToCreateInstance,
                dropDataCaptor.getValue().allowDragToCreateInstance);
    }

    private void callAndVerifyAllowMultiTabDragToCreateInstance(
            boolean expectedAllowDragToCreateInstance) {
        // Verify.
        assertTrue(
                "Multi-Tab drag should start.",
                mSourceInstance.startMultiTabDragAction(
                        mTabsToolbarView,
                        mTabsBeingDragged,
                        mTabBeingDragged,
                        DRAG_START_POINT,
                        TAB_POSITION_X,
                        VIEW_WIDTH));
        var dropDataCaptor = ArgumentCaptor.forClass(ChromeDropDataAndroid.class);
        verify(mDragDropDelegate)
                .startDragAndDrop(
                        eq(mTabsToolbarView),
                        any(DragShadowBuilder.class),
                        dropDataCaptor.capture());
        assertEquals(
                "DropData.allowDragToCreateInstance value is not as expected.",
                expectedAllowDragToCreateInstance,
                dropDataCaptor.getValue().allowDragToCreateInstance);
    }

    private void setupTabGroup() {
        mGroupedTab1 = spy(MockTab.createAndInitialize(GROUPED_TAB_ID_1, mProfile));
        Tab groupedTab2 = spy(MockTab.createAndInitialize(GROUPED_TAB_ID_2, mProfile));
        doReturn(TAB_GROUP_ID).when(mGroupedTab1).getTabGroupId();
        doReturn(TAB_GROUP_ID).when(groupedTab2).getTabGroupId();
        mTabGroupBeingDragged.add(mGroupedTab1);
        mTabGroupBeingDragged.add(groupedTab2);
        mTabGroupMetadata =
                TabGroupMetadataExtractor.extractTabGroupMetadata(
                        mTabModel,
                        mTabGroupBeingDragged,
                        /* sourceWindowIndex= */ -1,
                        mGroupedTab1.getId());
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(mTabGroupBeingDragged);
        when(mTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabModel.isTabInTabGroup(mGroupedTab1)).thenReturn(true);
        when(mTabModel.isTabInTabGroup(groupedTab2)).thenReturn(true);
        when(mTabModel.getTabById(mGroupedTab1.getId())).thenReturn(mGroupedTab1);
        when(mTabModel.getTabById(groupedTab2.getId())).thenReturn(groupedTab2);
    }

    private void startDragAction(DragType dragType) {
        switch (dragType) {
            case SINGLE_TAB:
                mSourceInstance.startTabDragAction(
                        mTabsToolbarView,
                        mTabBeingDragged,
                        new PointF(POS_X, mPosY),
                        TAB_POSITION_X,
                        VIEW_WIDTH);
                break;
            case MULTI_TAB:
                mSourceInstance.startMultiTabDragAction(
                        mTabsToolbarView,
                        mTabsBeingDragged,
                        mTabsBeingDragged.get(0),
                        new PointF(POS_X, mPosY),
                        TAB_POSITION_X,
                        VIEW_WIDTH);
                break;
            case TAB_GROUP:
                mSourceInstance.startGroupDragAction(
                        mTabsToolbarView,
                        TAB_GROUP_ID,
                        new PointF(POS_X, mPosY),
                        TAB_POSITION_X,
                        VIEW_WIDTH);
        }
    }

    private void verifyViewNotMovedToWindow(boolean isGroupDrag) {
        if (isGroupDrag) {
            // Verify tab group is not moved.
            verify(mMultiInstanceOrchestrator, never())
                    .moveTabGroupToWindowByIdChecked(anyInt(), any(), anyInt(), anyBoolean());
        } else {
            // Verify tab is not moved.
            verify(mMultiInstanceOrchestrator, never())
                    .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
        }
    }

    private void verifyViewMovedToWindow(boolean isGroupDrag, int index) {
        if (isGroupDrag) {
            // Verify tab group is moved.
            verify(mMultiInstanceOrchestrator)
                    .moveTabGroupToWindowByIdChecked(
                            eq(ANOTHER_INSTANCE_ID), eq(mTabGroupMetadata), eq(index), eq(true));
        } else {
            // Verify tab is moved.
            verify(mMultiInstanceOrchestrator)
                    .moveTabsToWindowByIdChecked(
                            eq(ANOTHER_INSTANCE_ID), any(), eq(index), eq(-1), eq(true));
        }
    }

    private static final String LINK_URL = "https://example.com/";

    private static DragEvent mockLinkDragEvent(
            int action, float x, float y, String mimeType, ClipData clipData) {
        DragEvent event = mock(DragEvent.class);
        when(event.getAction()).thenReturn(action);
        when(event.getX()).thenReturn(x);
        when(event.getY()).thenReturn(y);
        when(event.getClipDescription())
                .thenReturn(new ClipDescription(/* label= */ null, new String[] {mimeType}));
        when(event.getClipData()).thenReturn(clipData);
        return event;
    }

    private static ClipData createClipData(Item item) {
        return new ClipData(
                /* label= */ null, new String[] {ClipDescription.MIMETYPE_TEXT_PLAIN}, item);
    }

    private static Intent createLinkIntent(String url) {
        Intent intent = new Intent();
        intent.setData(Uri.parse(url));
        return intent;
    }

    /** Starts a link drag on the destination strip and drops the given item at the given y. */
    private boolean startAndDropLink(Item item, float dropY) {
        mDestInstance.onDrag(
                mTabsToolbarView,
                mockLinkDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        POS_X,
                        mPosY,
                        ClipDescription.MIMETYPE_TEXT_PLAIN,
                        /* clipData= */ null));
        return mDestInstance.onDrag(
                mTabsToolbarView,
                mockLinkDragEvent(
                        DragEvent.ACTION_DROP,
                        POS_X,
                        dropY,
                        ClipDescription.MIMETYPE_TEXT_PLAIN,
                        createClipData(item)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STRIP_LINK_DRAG_DROP)
    public void testLinkDragStart_acceptedForLinkMimeTypes() {
        for (String mimeType :
                new String[] {
                    ClipDescription.MIMETYPE_TEXT_PLAIN,
                    ClipDescription.MIMETYPE_TEXT_URILIST,
                    ClipDescription.MIMETYPE_TEXT_INTENT
                }) {
            assertTrue(
                    "Link drag should be accepted for " + mimeType,
                    mDestInstance.onDrag(
                            mTabsToolbarView,
                            mockLinkDragEvent(
                                    DragEvent.ACTION_DRAG_STARTED,
                                    POS_X,
                                    mPosY,
                                    mimeType,
                                    /* clipData= */ null)));
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_STRIP_LINK_DRAG_DROP)
    public void testLinkDragStart_rejectedWhenFlagDisabled() {
        assertFalse(
                "Link drag should be rejected when the flag is disabled.",
                mDestInstance.onDrag(
                        mTabsToolbarView,
                        mockLinkDragEvent(
                                DragEvent.ACTION_DRAG_STARTED,
                                POS_X,
                                mPosY,
                                ClipDescription.MIMETYPE_TEXT_PLAIN,
                                /* clipData= */ null)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STRIP_LINK_DRAG_DROP)
    public void testLinkDrag_locationEvents_forwardedToStrip() {
        String mimeType = ClipDescription.MIMETYPE_TEXT_PLAIN;
        mDestInstance.onDrag(
                mTabsToolbarView,
                mockLinkDragEvent(
                        DragEvent.ACTION_DRAG_STARTED,
                        POS_X,
                        mPosY,
                        mimeType,
                        /* clipData= */ null));

        // Drag onto the strip.
        assertTrue(
                mDestInstance.onDrag(
                        mTabsToolbarView,
                        mockLinkDragEvent(
                                DragEvent.ACTION_DRAG_LOCATION,
                                POS_X,
                                mPosY,
                                mimeType,
                                /* clipData= */ null)));
        verify(mDestStripLayoutHelper).handleLinkDragEnter(anyFloat());

        // Drag within the strip.
        assertTrue(
                mDestInstance.onDrag(
                        mTabsToolbarView,
                        mockLinkDragEvent(
                                DragEvent.ACTION_DRAG_LOCATION,
                                POS_X + 10,
                                mPosY,
                                mimeType,
                                /* clipData= */ null)));
        verify(mDestStripLayoutHelper).handleLinkDragWithin(anyFloat());

        // Drag off the strip onto the toolbar.
        assertTrue(
                mDestInstance.onDrag(
                        mTabsToolbarView,
                        mockLinkDragEvent(
                                DragEvent.ACTION_DRAG_LOCATION,
                                POS_X,
                                mTabStripHeight + 10,
                                mimeType,
                                /* clipData= */ null)));
        verify(mDestStripLayoutHelper).handleLinkDragExit();

        // End the drag.
        assertTrue(
                mDestInstance.onDrag(
                        mTabsToolbarView,
                        mockLinkDragEvent(
                                DragEvent.ACTION_DRAG_ENDED,
                                POS_X,
                                mPosY,
                                mimeType,
                                /* clipData= */ null)));
        verify(mDestStripLayoutHelper, times(2)).handleLinkDragExit();
        verify(mDestStripLayoutHelper, never())
                .handleDragEnter(anyFloat(), anyFloat(), anyBoolean(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STRIP_LINK_DRAG_DROP)
    public void testLinkDrop_inStrip_opensLink() {
        assertTrue(
                "Link drop in the strip should be handled.",
                startAndDropLink(
                        new Item("title\n" + LINK_URL, createLinkIntent(LINK_URL), null), mPosY));

        ArgumentCaptor<GURL> urlCaptor = ArgumentCaptor.forClass(GURL.class);
        verify(mDestStripLayoutHelper).handleLinkDrop(anyFloat(), urlCaptor.capture());
        assertEquals(LINK_URL, urlCaptor.getValue().getSpec());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STRIP_LINK_DRAG_DROP)
    public void testLinkDrop_outsideStrip_ignored() {
        assertFalse(
                "Link drop outside the strip should not be handled.",
                startAndDropLink(
                        new Item(LINK_URL, createLinkIntent(LINK_URL), null),
                        mTabStripHeight + 10));
        verify(mDestStripLayoutHelper, never()).handleLinkDrop(anyFloat(), any());
    }

    private void verifyToast(String expectedText) {
        assertNotNull(ShadowToast.getLatestToast());
        TextView textView = (TextView) ShadowToast.getLatestToast().getView();
        String actualText = textView == null ? "" : textView.getText().toString();
        assertEquals("Text for toast shown does not match.", expectedText, actualText);
    }
}
