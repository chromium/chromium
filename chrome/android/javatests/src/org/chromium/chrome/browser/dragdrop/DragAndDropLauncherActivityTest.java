// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.os.Build.VERSION_CODES;

import androidx.annotation.RequiresApi;
import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Matchers;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadataExtractor;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;
import org.chromium.ui.dragdrop.DragDropMetricUtils.UrlIntentSource;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ExecutionException;

/** Tests for {@link DragAndDropLauncherActivity}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "This class tests activity start behavior and thus cannot be batched.")
@MinAndroidSdkLevel(VERSION_CODES.S)
@RequiresApi(VERSION_CODES.S)
public class DragAndDropLauncherActivityTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private Context mContext;
    private String mLinkUrl;
    private final CallbackHelper mTabAddedCallback = new CallbackHelper();
    private UserActionTester mActionTester;
    private CtaPageStation mPage;
    private TabModelSelectorTabModelObserver mTabModelObserver;

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnBlankPage();
        mContext = ContextUtils.getApplicationContext();
        mLinkUrl = JUnitTestGURLs.EXAMPLE_URL.getSpec();
        mActionTester = new UserActionTester();
    }

    @After
    public void tearDown() {
        mActionTester.tearDown();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mTabModelObserver != null) {
                        mTabModelObserver.destroy();
                    }
                });
    }

    /**
     * Tests that a dragged link intent is launched in a new Chrome window from
     * DragAndDropLauncherActivity.
     */
    @Test
    @LargeTest
    public void testDraggedLink_newWindow() throws Exception {
        Intent intent = createLinkDragDropIntent(mLinkUrl, TabWindowManager.INVALID_WINDOW_ID);
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.DragDrop.Tab.Type", DragDropType.LINK_TO_NEW_INSTANCE);
        ChromeTabbedActivity lastAccessedActivity =
                mPage.startActivityTo(intent)
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(/* incognito= */ false)
                                        .inNewWindow())
                        .getActivity();

        // Verify that a new Chrome instance is created.
        Assert.assertEquals(
                "Number of Chrome instances should be correct.",
                2,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Verify that the link is opened in the activity tab of the new Chrome instance.
        Tab activityTab = ThreadUtils.runOnUiThreadBlocking(lastAccessedActivity::getActivityTab);
        Assert.assertEquals(
                "Activity tab URL should match the dragged link URL.",
                new GURL(mLinkUrl).getSpec(),
                ChromeTabUtils.getUrlOnUiThread(activityTab).getSpec());
        Assert.assertTrue(
                "User action should be logged.",
                mActionTester
                        .getActions()
                        .contains(DragAndDropLauncherActivity.LAUNCHED_FROM_LINK_USER_ACTION));
        // Verify metric is recorded.
        histogramExpectation.assertExpected();

        lastAccessedActivity.finish();
    }

    /**
     * Tests that a dragged link intent is launched in a new tab on the Chrome window with the
     * specified windowId from DragAndDropLauncherActivity when the max number of Chrome instances
     * is open.
     */
    @Test
    @LargeTest
    // TODO(crbug.com/559090451): Solve flakiness and re-enable on auto.
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testDraggedLink_existingWindow_maxInstances() throws Exception {
        // Simulate creation of max Chrome instances (= 2 for the purpose of testing) and establish
        // the last accessed instance. Actual max # of instances will not be created as this would
        // cause a significant overhead for testing this scenario where a link is opened in an
        // existing instance.
        Intent intent = createLinkDragDropIntent(mLinkUrl, TabWindowManager.INVALID_WINDOW_ID);
        ChromeTabbedActivity lastAccessedActivity =
                mPage.startActivityTo(intent)
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(/* incognito= */ false)
                                        .inNewWindow())
                        .getActivity();
        MultiWindowUtils.setMaxInstancesForTesting(2);
        int lastAccessedInstanceId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> MultiWindowUtils.getInstanceIdForLinkIntent(lastAccessedActivity));
        addTabModelSelectorObserver(lastAccessedActivity);

        // Simulate an attempt to open a new window from a dragged link intent when max instances
        // are open. Do this by setting the EXTRA_WINDOW_ID extra on the intent that is reflective
        // of this state.
        Intent newIntent =
                createLinkDragDropIntent(JUnitTestGURLs.MAPS_URL.getSpec(), lastAccessedInstanceId);
        mContext.startActivity(newIntent);
        mTabAddedCallback.waitForCallback(0);

        // Verify that no new Chrome instance is created.
        Assert.assertEquals(
                "Number of Chrome instances should be correct.",
                2,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Verify that the link is opened in the activity tab of the last accessed Chrome instance.
        CriteriaHelper.pollUiThread(
                () -> {
                    Tab activityTab = lastAccessedActivity.getActivityTab();
                    Criteria.checkThat(
                            "Activity tab URL should match the dragged link URL.",
                            ChromeTabUtils.getUrlOnUiThread(activityTab).getSpec(),
                            Matchers.is(JUnitTestGURLs.MAPS_URL.getSpec()));
                });

        lastAccessedActivity.finish();
    }

    /**
     * Tests that a dragged link intent is dropped by DragAndDropLauncherActivity when the intent
     * creation timestamp is invalid.
     */
    @Test
    @LargeTest
    public void testDraggedLink_invalidIntentCreationTimestamp() throws Exception {
        DragAndDropLauncherActivity.setDropTimeoutMsForTesting(500L);
        Intent intent = createLinkDragDropIntent(mLinkUrl, TabWindowManager.INVALID_WINDOW_ID);
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder().expectNoRecords("Android.DragDrop.Tab.Type").build();
        Thread.sleep(DragAndDropLauncherActivity.getDropTimeoutMs() + 1);
        mContext.startActivity(intent);
        // Verify that no new Chrome instance is created.
        Assert.assertEquals(
                "Number of instances should be correct.",
                1,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
        // Verify metric is not recorded.
        histogramExpectation.assertExpected();
    }

    /**
     * Tests that a dragged tab intent is launched by DragAndDropLauncherActivity in a new Chrome
     * window with successful tab reparenting.
     */
    @Test
    @LargeTest
    public void testDraggedTab_newWindow() throws Exception {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        ChromeTabbedActivity.HISTOGRAM_DRAGGED_TAB_OPENED_NEW_WINDOW, true);
        var sourceActivity = mActivityTestRule.getActivity();

        // Open a new tab in the current activity, that will be used as the dragged tab.
        mPage = mPage.openNewTabFast();

        var draggedTab = mPage.getTab();
        var initialTabCountInSourceActivity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> sourceActivity.getTabModelSelector().getTotalTabCount());

        // Simulate a tab drag/drop event to launch an intent in a new Chrome instance.
        Intent intent = createTabDragDropIntent(draggedTab, sourceActivity);
        ChromeTabbedActivity newActivity =
                mPage.startActivityTo(intent)
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(/* incognito= */ false)
                                        .inNewWindow())
                        .getActivity();

        // Verify that a new Chrome instance is created.
        Assert.assertEquals(
                "Number of Chrome instances should be correct.",
                2,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        CriteriaHelper.pollUiThread(
                () -> {
                    Tab activityTab = newActivity.getActivityTab();
                    Criteria.checkThat(
                            "Activity tab should be non-null.",
                            activityTab,
                            Matchers.notNullValue());
                    Criteria.checkThat(
                            "Tab should be moved from the source window.",
                            sourceActivity.getTabModelSelector().getTotalTabCount(),
                            Matchers.is(initialTabCountInSourceActivity - 1));
                });

        // Verify that the dragged tab is reparented in the new instance.
        int tabCountInNewActivity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> newActivity.getTabModelSelector().getTotalTabCount());
        Assert.assertEquals(
                "New window should have only the dragged tab.", 1, tabCountInNewActivity);
        Tab newActivityTab = ThreadUtils.runOnUiThreadBlocking(newActivity::getActivityTab);
        Assert.assertEquals(
                "New activity tab should be the same as the dragged tab.",
                draggedTab,
                newActivityTab);

        // Verify metrics are recorded.
        Assert.assertTrue(
                "User action should be logged.",
                mActionTester
                        .getActions()
                        .contains(DragAndDropLauncherActivity.LAUNCHED_FROM_TAB_USER_ACTION));
        histogramExpectation.assertExpected();

        newActivity.finish();
    }

    /**
     * Tests that a dragged tab intent from a secondary profile launches the new Chrome window in
     * the source tab's profile rather than the last-used profile.
     */
    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @DisabledTest(
            message = "crbug.com/590138463: New window uses last-used profile instead of source.")
    public void testDraggedTab_newWindow_preservesSourceProfile() throws Exception {
        Profile firstProfile = mPage.getOriginalProfile();
        // Open a secondary-profile window with a second tab to use as the dragged tab.
        RegularNewTabPageStation secondWindow =
                mPage.openNewWindowInNewProfileFast("Secondary").openNewTabFast();
        Profile secondProfile = secondWindow.getOriginalProfile();
        Tab draggedTab = secondWindow.getTab();

        // Switch focus back to the first window so the first profile is last-used before building
        // the drag intent and launching the new window.
        CriteriaHelper.pollUiThread(
                () ->
                        secondWindow.getActivity().getWindow().getDecorView().hasWindowFocus()
                                && !mPage.getActivity().getWindow().getDecorView().hasWindowFocus()
                                && secondProfile.equals(
                                        ProfileManager.getLastUsedRegularProfile()));
        mPage.bringWindowToFront();
        CriteriaHelper.pollUiThread(
                () -> firstProfile.equals(ProfileManager.getLastUsedRegularProfile()));

        Intent intent = createTabDragDropIntent(draggedTab, secondWindow.getActivity());
        CtaPageStation newWindow =
                mPage.startActivityTo(intent)
                        .reach(CtaPageStation.newGenericBuilder().inNewWindow(secondProfile));

        Assert.assertEquals(draggedTab, newWindow.getTab());
    }

    /**
     * Tests that a dragged tab group intent is launched by DragAndDropLauncherActivity in a new
     * Chrome window with successful tab group reparenting.
     */
    @Test
    @LargeTest
    public void testDraggedTabGroup_newWindow() throws Exception {
        var sourceActivity = mActivityTestRule.getActivity();

        // Open a tab group in the current activity, that will be used as the dragged tab group.
        List<Tab> draggedTabGroup = prepareTabGroup();

        var initialTabCountInSourceActivity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> sourceActivity.getTabModelSelector().getTotalTabCount());

        // Simulate a tab drag/drop event to launch an intent in a new Chrome instance.
        Intent intent = createTabGroupDragDropIntent(draggedTabGroup, sourceActivity);
        ChromeTabbedActivity newActivity =
                mPage.startActivityTo(intent)
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(/* incognito= */ false)
                                        .inNewWindow())
                        .getActivity();

        // Verify that a new Chrome instance is created.
        Assert.assertEquals(
                "Number of Chrome instances should be correct.",
                2,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        CriteriaHelper.pollUiThread(
                () -> {
                    Tab activityTab = newActivity.getActivityTab();
                    Criteria.checkThat(
                            "Activity tab should be non-null.",
                            activityTab,
                            Matchers.notNullValue());
                    Criteria.checkThat(
                            "Tab group should be moved from the source window.",
                            sourceActivity.getTabModelSelector().getTotalTabCount(),
                            Matchers.is(initialTabCountInSourceActivity - draggedTabGroup.size()));
                });

        // Verify that the dragged tab is reparented in the new instance.
        int tabCountInNewActivity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> newActivity.getTabModelSelector().getTotalTabCount());
        Assert.assertEquals(
                "New window should have only the dragged tab group.",
                draggedTabGroup.size(),
                tabCountInNewActivity);
        Tab newActivityTab = ThreadUtils.runOnUiThreadBlocking(newActivity::getActivityTab);
        Assert.assertEquals(
                "New activity selected tab should be the same as the dragged tab group selected"
                        + " tab.",
                draggedTabGroup.get(0),
                newActivityTab);

        // Verify metrics are recorded.
        Assert.assertTrue(
                "User action should be logged.",
                mActionTester
                        .getActions()
                        .contains(DragAndDropLauncherActivity.LAUNCHED_FROM_TAB_GROUP_USER_ACTION));
        newActivity.finish();
    }

    /**
     * Tests that a multi-tab dragged intent is launched by DragAndDropLauncherActivity in a new
     * Chrome window with successful tab reparenting.
     */
    @Test
    @LargeTest
    public void testDraggedMultipleTabs_newWindow() throws Exception {
        var sourceActivity = mActivityTestRule.getActivity();
        // Open new tabs in the current activity, that will be used as the dragged tabs.
        mPage = mPage.openNewTabFast();
        mPage = mPage.openNewTabFast();
        var initialTabCountInSourceActivity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> sourceActivity.getTabModelSelector().getTotalTabCount());
        var tabModel = sourceActivity.getTabModelSelector().getCurrentModel();
        var draggedTabs =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                new ArrayList<Tab>(
                                        Arrays.asList(tabModel.getTabAt(0), tabModel.getTabAt(1))));

        // Simulate a tab drag/drop event to launch an intent in a new Chrome instance.
        Intent intent = createMultiTabDragDropIntent(draggedTabs, sourceActivity);
        ChromeTabbedActivity newActivity =
                mPage.startActivityTo(intent)
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(/* incognito= */ false)
                                        .inNewWindow())
                        .getActivity();

        // Verify that a new Chrome instance is created.
        Assert.assertEquals(
                "Number of Chrome instances should be correct.",
                2,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        CriteriaHelper.pollUiThread(
                () -> {
                    Tab activityTab = newActivity.getActivityTab();
                    Criteria.checkThat(
                            "Activity tab should be non-null.",
                            activityTab,
                            Matchers.notNullValue());
                    Criteria.checkThat(
                            "Tabs should be moved from the source window.",
                            sourceActivity.getTabModelSelector().getTotalTabCount(),
                            Matchers.is(initialTabCountInSourceActivity - draggedTabs.size()));
                });

        // Verify that the dragged tabs are reparented in the new instance.
        int tabCountInNewActivity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> newActivity.getTabModelSelector().getTotalTabCount());
        Assert.assertEquals(
                "New window should have only the dragged tabs.",
                draggedTabs.size(),
                tabCountInNewActivity);
        Tab newActivityTab = ThreadUtils.runOnUiThreadBlocking(newActivity::getActivityTab);
        Assert.assertEquals(
                "New activity selected tab should be the last of the dragged tabs.",
                draggedTabs.get(draggedTabs.size() - 1),
                newActivityTab);
        newActivity.finish();
    }

    private void addTabModelSelectorObserver(ChromeTabbedActivity activity) {
        TabModelSelector tabModelSelector = activity.getTabModelSelector();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModelObserver =
                            new TabModelSelectorTabModelObserver(tabModelSelector) {
                                @Override
                                public void didAddTab(
                                        Tab tab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    mTabAddedCallback.notifyCalled();
                                }
                            };
                });
    }

    private Intent createLinkDragDropIntent(String linkUrl, Integer windowId)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        DragAndDropLauncherActivity.getLinkLauncherIntent(
                                mContext, linkUrl, windowId, UrlIntentSource.LINK));
    }

    private Intent createTabDragDropIntent(Tab tab, Activity sourceActivity)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int sourceWindowId =
                            TabWindowManagerSingleton.getInstance().getIdForWindow(sourceActivity);

                    return DragAndDropLauncherActivity.buildTabOrGroupIntent(
                            createTabDropData(tab, /* allowDragToCreateNewInstance= */ true),
                            sourceActivity,
                            sourceWindowId,
                            /* destWindowId= */ TabWindowManager.INVALID_WINDOW_ID);
                });
    }

    private Intent createMultiTabDragDropIntent(List<Tab> tabs, Activity sourceActivity)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int sourceWindowId =
                            TabWindowManagerSingleton.getInstance().getIdForWindow(sourceActivity);
                    return DragAndDropLauncherActivity.buildTabOrGroupIntent(
                            createMultiTabDropData(tabs, /* allowDragToCreateNewInstance= */ true),
                            sourceActivity,
                            sourceWindowId,
                            /* destWindowId= */ TabWindowManager.INVALID_WINDOW_ID);
                });
    }

    private Intent createTabGroupDragDropIntent(List<Tab> draggedTabGroup, Activity sourceActivity)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int sourceWindowId =
                            TabWindowManagerSingleton.getInstance().getIdForWindow(sourceActivity);

                    TabGroupMetadata tabGroupMetadata =
                            TabGroupMetadataExtractor.extractTabGroupMetadata(
                                    mActivityTestRule
                                            .getActivity()
                                            .getTabModelSelector()
                                            .getModel(false),
                                    draggedTabGroup,
                                    sourceWindowId,
                                    draggedTabGroup.get(0).getId());
                    return DragAndDropLauncherActivity.buildTabOrGroupIntent(
                            createTabGroupDropData(
                                    tabGroupMetadata, /* allowDragToCreateNewInstance= */ true),
                            sourceActivity,
                            sourceWindowId,
                            /* destWindowId= */ TabWindowManager.INVALID_WINDOW_ID);
                });
    }

    private List<Tab> prepareTabGroup() {
        // 1. Create two new tabs.
        mPage = mPage.openNewTabFast();
        mPage = mPage.openNewTabFast();

        // 2. Assert the normal tab strip is selected and there are 3 normal tabs in total.
        Assert.assertFalse(
                "Expected normal strip to be selected",
                mActivityTestRule.getActivity().getTabModelSelector().isIncognitoSelected());
        TabModel tabModel = mActivityTestRule.getActivity().getTabModelSelector().getCurrentModel();
        Assert.assertEquals(
                "There should be three tabs present", 3, getTabCountOnUiThread(tabModel));

        // 3. Create tab group with 2 tabs.
        List<Tab> tabGroup =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                new ArrayList<>(
                                        Arrays.asList(tabModel.getTabAt(0), tabModel.getTabAt(1))));
        Journeys.mergeTabsToGroupProgrammatically(mPage, tabGroup.get(1), tabGroup.get(0));
        return tabGroup;
    }

    private ChromeDropDataAndroid createTabGroupDropData(
            TabGroupMetadata tabGroupMetadata, boolean allowDragToCreateNewInstance) {
        return new ChromeTabGroupDropDataAndroid.Builder()
                .withTabGroupMetadata(tabGroupMetadata)
                .withTabs(new ArrayList<Tab>()) // Unimportant for this test; must be non-null.
                .withAllowDragToCreateInstance(allowDragToCreateNewInstance)
                .build();
    }

    private ChromeDropDataAndroid createTabDropData(Tab tab, boolean allowDragToCreateNewInstance) {
        return new ChromeTabDropDataAndroid.Builder()
                .withTab(tab)
                .withAllowDragToCreateInstance(allowDragToCreateNewInstance)
                .build();
    }

    private ChromeDropDataAndroid createMultiTabDropData(
            List<Tab> tabs, boolean allowDragToCreateNewInstance) {
        return new ChromeMultiTabDropDataAndroid.Builder()
                .withTabs(tabs)
                .withAllowDragToCreateInstance(allowDragToCreateNewInstance)
                .build();
    }
}
