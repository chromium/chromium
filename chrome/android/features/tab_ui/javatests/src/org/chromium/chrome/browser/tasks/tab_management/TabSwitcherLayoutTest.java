// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.pressImeActionButton;
import static androidx.test.espresso.action.ViewActions.replaceText;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.Visibility.GONE;
import static androidx.test.espresso.matcher.ViewMatchers.Visibility.VISIBLE;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withEffectiveVisibility;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.core.AllOf.allOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.ViewElement.displayingAtLeastOption;
import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.closeFirstTabGroupInTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.closeFirstTabInTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.closeNthTabInTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.createTabGroup;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.createTabs;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.enterTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.getSwipeToDismissAction;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.mergeAllNormalTabsToAGroup;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.verifyTabModelTabCount;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.verifyTabSwitcherCardCount;

import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Bitmap.Config;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.espresso.Espresso;
import androidx.test.espresso.NoMatchingViewException;
import androidx.test.espresso.ViewAssertion;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.espresso.matcher.BoundedMatcher;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Description;
import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.night_mode.GlobalNightModeStateProviderHolder;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_ui.TabCardThemeUtil;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarController;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoGroupSnackbarController;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupColorUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.hub.TabSwitcherStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.util.ColorUtils;
import org.chromium.ui.widget.ViewLookupCachingFrameLayout;

import java.io.FileOutputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.ExecutionException;

/** Tests for the {@link TabSwitcherLayout}. */
@SuppressWarnings("ConstantConditions")
@RunWith(ChromeJUnit4ClassRunner.class)
@Restriction(DeviceFormFactor.PHONE)
public class TabSwitcherLayoutTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @SuppressWarnings("FieldCanBeLocal")
    private EmbeddedTestServer mTestServer;

    private String mUrl;
    private int mRepeat;

    private NonNullObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    private RegularNewTabPageStation mNtp;

    @Before
    public void setUp() throws ExecutionException {
        mTestServer = mActivityTestRule.getTestServer();

        // After setUp, Chrome is launched and has one NTP.
        mNtp = mActivityTestRule.startOnNtp();

        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mUrl = mTestServer.getURL("/chrome/test/data/android/navigate/simple.html");
        mRepeat = 1;

        cta.getTabContentManager().setCaptureMinRequestTimeForTesting(0);

        CriteriaHelper.pollUiThread(cta.getTabModelSelector()::isTabStateInitialized);
        mModalDialogManagerSupplier =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> cta.getModalDialogManagerSupplier().asNonNull());
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.uninitializeForTesting());
        if (mModalDialogManagerSupplier != null) {
            dismissAllModalDialogs();
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUrlUpdatedNotCrashing_ForUndoableClosedTab() throws Exception {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        cta.getSnackbarManager().disableForTesting();
        mNtp.openNewTabFast();
        enterTabSwitcher(cta);

        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Tab currentTab = cta.getTabModelSelector().getCurrentTab();
                            cta.getTabModelSelector()
                                    .getCurrentModel()
                                    .getTabRemover()
                                    .closeTabs(
                                            TabClosureParams.closeTab(currentTab).build(),
                                            /* allowDialog= */ false);
                            return currentTab;
                        });
        mActivityTestRule.loadUrlInTab(
                mUrl, PageTransition.TYPED | PageTransition.FROM_ADDRESS_BAR, tab);
    }

    @Test
    @LargeTest
    public void testThumbnailAspectRatio_default() {
        Journeys.prepareTabsWithThumbnails(mNtp, 2, 0, "about:blank", WebPageStation::newBuilder);
        enterTabSwitcher(mActivityTestRule.getActivity());
        waitForView(tabSwitcherViewMatcher())
                .check(
                        ThumbnailAspectRatioAssertion.havingAspectRatio(
                                TabCardThemeUtil.getTabThumbnailAspectRatio(
                                        mActivityTestRule.getActivity(),
                                        mActivityTestRule
                                                .getActivity()
                                                .getBrowserControlsManager())));
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/413511949")
    public void testThumbnailFetchingResult_jpeg() throws Exception {
        // May be called when setting both grid card size and thumbnail fetcher.
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                TabContentManager.UMA_THUMBNAIL_FETCHING_RESULT,
                                TabContentManager.ThumbnailFetchingResult.GOT_JPEG)
                        .allowExtraRecords(TabContentManager.UMA_THUMBNAIL_FETCHING_RESULT)
                        .build();

        simulateJpegHasCachedWithDefaultAspectRatio();

        enterTabSwitcher(mActivityTestRule.getActivity());

        waitForView(
                isDescendantOfA(
                        withId(
                                TabUiTestHelper.getTabSwitcherAncestorId(
                                        mActivityTestRule.getActivity()))),
                withId(R.id.tab_thumbnail));

        histograms.assertExpected();
    }

    @Test
    @MediumTest
    public void testRecycling_defaultAspectRatio() {
        Journeys.prepareTabsWithThumbnails(mNtp, 10, 0, mUrl, WebPageStation::newBuilder);
        ChromeTriggers.selectTabProgrammatically(mActivityTestRule.getActivity(), 0);
        enterTabSwitcher(mActivityTestRule.getActivity());
        onView(tabSwitcherViewMatcher()).perform(RecyclerViewActions.scrollToPosition(9));
    }

    @Test
    @MediumTest
    public void testCloseTabViaCloseButton() throws Exception {
        mActivityTestRule.getActivity().getSnackbarManager().disableForTesting();
        enterTabSwitcher(mActivityTestRule.getActivity());

        onView(
                        allOf(
                                withId(R.id.action_button),
                                withParent(withId(R.id.content_view)),
                                withEffectiveVisibility(VISIBLE)))
                .perform(click());
    }

    @Test
    @MediumTest
    public void testCloseTabViaCloseButton_peripheralClick_noUndoSnackbar() {
        // Setup
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = activity.getSnackbarManager();
        createTabs(activity, /* isIncognito= */ false, /* tabsCount= */ 3);
        enterTabSwitcher(activity);
        verifyTabSwitcherCardCount(activity, /* count= */ 3);
        assertNull(snackbarManager.getCurrentSnackbarForTesting());

        // Act
        closeNthTabInTabSwitcher(activity, /* index= */ 0, /* performMouseClick= */ true);

        // Assert: no undo snackbar & tab closed
        assertNull(snackbarManager.getCurrentSnackbarForTesting());
        verifyTabSwitcherCardCount(activity, /* count= */ 2);
    }

    @Test
    @MediumTest
    public void testSwipeToDismiss_Gts() {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        // Create 3 tabs and merge the first two tabs into one group.
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);
        waitForTabSwitcherCardCount(cta, 2);
        verifyTabModelTabCount(cta, 3, 0);

        // Swipe to dismiss a single tab card (from interior edge to avoid OS back gesture).
        onView(tabSwitcherViewMatcher())
                .perform(
                        RecyclerViewActions.actionOnItemAtPosition(
                                1, getSwipeToDismissAction(true)));
        verifyTabModelTabCount(cta, 2, 0);
        waitForTabSwitcherCardCount(cta, 1);

        // Swipe to dismiss a tab group card (from interior edge to avoid OS back gesture).
        onView(tabSwitcherViewMatcher())
                .perform(
                        RecyclerViewActions.actionOnItemAtPosition(
                                0, getSwipeToDismissAction(false)));
        verifyTabModelTabCount(cta, 0, 0);
        waitForTabSwitcherCardCount(cta, 0);
    }

    private static class ThumbnailAspectRatioAssertion implements ViewAssertion {
        private final double mExpectedRatio;

        public static ThumbnailAspectRatioAssertion havingAspectRatio(double ratio) {
            return new ThumbnailAspectRatioAssertion(ratio);
        }

        private ThumbnailAspectRatioAssertion(double expectedRatio) {
            mExpectedRatio = expectedRatio;
        }

        @Override
        public void check(View view, NoMatchingViewException noMatchException) {
            if (noMatchException != null) throw noMatchException;

            RecyclerView recyclerView = (RecyclerView) view;

            RecyclerView.Adapter adapter = recyclerView.getAdapter();
            boolean hasAtLeastOneValidViewHolder = false;
            for (int i = 0; i < adapter.getItemCount(); i++) {
                RecyclerView.ViewHolder viewHolder =
                        recyclerView.findViewHolderForAdapterPosition(i);
                if (viewHolder != null) {
                    hasAtLeastOneValidViewHolder = true;
                    ViewLookupCachingFrameLayout tabView =
                            (ViewLookupCachingFrameLayout) viewHolder.itemView;
                    TabThumbnailView thumbnail = tabView.fastFindViewById(R.id.tab_thumbnail);

                    double thumbnailViewRatio = thumbnail.getWidth() * 1.0 / thumbnail.getHeight();
                    int pixelDelta =
                            Math.abs(
                                    (int) Math.round(thumbnail.getHeight() * mExpectedRatio)
                                            - thumbnail.getWidth());
                    assertTrue(
                            "Actual ratio: "
                                    + thumbnailViewRatio
                                    + "; Expected ratio: "
                                    + mExpectedRatio
                                    + "; Pixel delta: "
                                    + pixelDelta,
                            pixelDelta
                                    <= thumbnail.getWidth()
                                            * TabContentManager.PIXEL_TOLERANCE_PERCENT);
                }
            }
            assertTrue("should have at least one valid ViewHolder", hasAtLeastOneValidViewHolder);
        }
    }

    @Test
    @MediumTest
    public void verifyTabGroupStateAfterReparenting() throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mActivityTestRule.loadUrl(mUrl);

        // Create a tab group.
        TabCreator tabCreator = ThreadUtils.runOnUiThreadBlocking(() -> cta.getTabCreator(false));
        LoadUrlParams loadUrlParams = new LoadUrlParams(mUrl);
        Tab childTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Tab parentTab = cta.getTabModelSelector().getCurrentTab();
                            return tabCreator.createNewTab(
                                    loadUrlParams,
                                    TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP,
                                    parentTab);
                        });
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
        TabModel tabModel = cta.getTabModelSelector().getCurrentModel();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabModel.getTabUngrouper()
                                .ungroupTabs(
                                        List.of(childTab),
                                        /* trailing= */ true,
                                        /* allowDialog= */ false));
        verifyTabSwitcherCardCount(cta, 2);

        ThreadUtils.runOnUiThreadBlocking(
                () -> ChromeNightModeTestUtils.setUpNightModeForChromeActivity(true));
        final ChromeTabbedActivity ctaNightMode =
                ActivityTestUtils.waitForActivity(
                        InstrumentationRegistry.getInstrumentation(), ChromeTabbedActivity.class);
        assertTrue(ColorUtils.inNightMode(ctaNightMode));
        CriteriaHelper.pollUiThread(ctaNightMode.getTabModelSelector()::isTabStateInitialized);
        verifyTabSwitcherCardCount(ctaNightMode, 2);
    }

    @Test
    @MediumTest
    public void testActivityRecreation_zeroTabsInHub_opensInitialNtpInBrowsing() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
        closeFirstTabInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 0);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            cta.getTabModelSelector().getTotalTabCount(), Matchers.is(0));
                    Criteria.checkThat(
                            cta.getLayoutManager().isLayoutVisible(LayoutType.HUB),
                            Matchers.is(true));
                });

        boolean targetNightMode =
                !ThreadUtils.runOnUiThreadBlocking(
                        () -> GlobalNightModeStateProviderHolder.getInstance().isInNightMode());
        try {
            final ChromeTabbedActivity ctaNightMode =
                    ApplicationTestUtils.waitForActivityWithClass(
                            ChromeTabbedActivity.class,
                            Stage.RESUMED,
                            () ->
                                    ChromeNightModeTestUtils.setUpNightModeForChromeActivity(
                                            targetNightMode));
            mActivityTestRule.getActivityTestRule().setActivity(ctaNightMode);
            assertEquals(targetNightMode, ColorUtils.inNightMode(ctaNightMode));
            mActivityTestRule.waitForActivityNativeInitializationComplete();
            CriteriaHelper.pollUiThread(ctaNightMode.getTabModelSelector()::isTabStateInitialized);
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                ctaNightMode.getTabModelSelector().getTotalTabCount(),
                                Matchers.is(1));
                        var layoutManager = ctaNightMode.getLayoutManager();
                        Criteria.checkThat(layoutManager, Matchers.notNullValue());
                        Criteria.checkThat(
                                layoutManager.isLayoutVisible(LayoutType.HUB), Matchers.is(false));
                        Criteria.checkThat(
                                layoutManager.isLayoutVisible(LayoutType.BROWSING),
                                Matchers.is(true));
                        Tab activeTab = ctaNightMode.getActivityTab();
                        Criteria.checkThat(activeTab, Matchers.notNullValue());
                        Criteria.checkThat(
                                UrlUtilities.isNtpUrl(activeTab.getUrl()), Matchers.is(true));
                        Criteria.checkThat(activeTab.isLoading(), Matchers.is(false));
                    });
        } finally {
            mActivityTestRule.closeAllWindowsAndDeleteInstanceAndTabState();
            ThreadUtils.runOnUiThreadBlocking(
                    ChromeNightModeTestUtils::tearDownNightModeAfterChromeActivityDestroyed);
        }
    }

    @Test
    @MediumTest
    public void testUndoClosure_AccessibilityMode() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(true));
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 3);

        // When grid tab switcher is enabled for accessibility mode, tab closure should still show
        // undo snack bar.
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);
        assertNull(snackbarManager.getCurrentSnackbarForTesting());
        closeFirstTabInTabSwitcher(cta);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoBarController);
        verifyTabSwitcherCardCount(cta, 2);
        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 3);
    }

    @Test
    @MediumTest
    public void testUndoGroupClosureInTabSwitcher() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);
        verifyTabSwitcherCardCount(cta, 1);

        // Verify close this tab group and undo in tab switcher.
        closeFirstTabGroupInTabSwitcher(cta);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoBarController);
        verifyTabSwitcherCardCount(cta, 0);
        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/360393681")
    public void testTabGroupOverflowMenuInTabSwitcher_renameGroupAccept() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the rename action button to rename the group
        String renameButtonText = cta.getString(R.string.rename_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(renameButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the visual data dialog exists.
        waitForView(withId(R.id.visual_data_dialog_layout));
        // Wait until the keyboard is showing.
        KeyboardVisibilityDelegate delegate = cta.getWindowAndroid().getKeyboardDelegate();
        CriteriaHelper.pollUiThread(
                () -> delegate.isKeyboardObscuring(cta.getCompositorViewHolderForTesting()));

        // Change the title.
        editGroupVisualDataDialogTitle(cta, "Test");
        // Change the color.
        String blueColor = cta.getString(R.string.tab_group_color_blue);
        onView(withContentDescription(blueColor)).perform(click());

        // Accept the change.
        onView(withId(R.id.positive_button)).perform(click());
        verifyModalDialogHidingAnimationCompleteInTabSwitcher();
        // Check that the title change is reflected.
        verifyFirstCardTitle("Test");
        // Verify the color icon exists.
        verifyFirstCardColor(TabGroupColorId.BLUE);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/360393681")
    public void testTabGroupOverflowMenuInTabSwitcher_renameGroupDecline() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the rename action button to rename the group
        String renameButtonText = cta.getString(R.string.rename_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(renameButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the visual data dialog exists.
        waitForView(withId(R.id.visual_data_dialog_layout));
        // Wait until the keyboard is showing.
        KeyboardVisibilityDelegate delegate = cta.getWindowAndroid().getKeyboardDelegate();
        CriteriaHelper.pollUiThread(
                () -> delegate.isKeyboardObscuring(cta.getCompositorViewHolderForTesting()));

        // Change the title.
        editGroupVisualDataDialogTitle(cta, "Test");
        // Change the color.
        String blueColor = cta.getString(R.string.tab_group_color_blue);
        onView(withContentDescription(blueColor)).perform(click());

        // Decline the change.
        onView(withId(R.id.negative_button)).perform(click());
        verifyModalDialogHidingAnimationCompleteInTabSwitcher();
        // Check that the title change is reflected.
        verifyFirstCardTitle("2 tabs");
        // Verify the color icon exists.
        verifyFirstCardColor(TabGroupColorId.GREY);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/360393681")
    public void testTabGroupOverflowMenuInTabSwitcher_ungroupAccept() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the ungroup action button to ungroup the group
        String ungroupButtonText = cta.getString(R.string.ungroup_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(ungroupButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the ungroup dialog exists.
        waitForView(withId(R.id.stop_showing_check_box));
        // Confirm the action.
        onView(withId(R.id.positive_button)).perform(click());
        // Verify the tab group was ungrouped.
        verifyTabSwitcherCardCount(cta, 2);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/353946452")
    public void testTabGroupOverflowMenuInTabSwitcher_ungroupDecline() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the ungroup action button to ungroup the group
        String ungroupButtonText = cta.getString(R.string.ungroup_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(ungroupButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the ungroup dialog exists.
        waitForView(withId(R.id.stop_showing_check_box));
        // Decline the action.
        onView(withId(R.id.negative_button)).perform(click());
        // Verify the tab group was not ungrouped.
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "Flaky - crbug.com/353463207")
    public void testTabGroupOverflowMenuInTabSwitcher_ungroupDoNotShowAgain() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the ungroup action button to ungroup the group
        String ungroupButtonText = cta.getString(R.string.ungroup_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(ungroupButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the ungroup dialog exists.
        waitForView(withId(R.id.stop_showing_check_box));
        // Select the checkbox.
        onView(withId(R.id.stop_showing_check_box)).perform(click());
        // Confirm the action.
        onView(withId(R.id.positive_button)).perform(click());
        // Verify the tab group was ungrouped.
        verifyTabSwitcherCardCount(cta, 2);

        // Regroup the tabs.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Click the ungroup action button to ungroup the group
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(ungroupButtonText), withId(R.id.menu_item_text))).perform(click());
        // Verify the ungroup dialog does not exist.
        onView(withId(R.id.stop_showing_check_box)).check(doesNotExist());
        // Verify the tab group was ungrouped.
        verifyTabSwitcherCardCount(cta, 2);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "Flaky - crbug.com/353463207")
    public void testTabGroupOverflowMenuInTabSwitcher_deleteGroupAccept() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the delete action button to close the group
        String deleteButtonText = cta.getString(R.string.delete_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(deleteButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the delete dialog exists.
        waitForView(withId(R.id.stop_showing_check_box));
        // Confirm the action.
        onView(withId(R.id.positive_button)).perform(click());
        // Verify the tab group was closed.
        verifyTabSwitcherCardCount(cta, 0);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/360393681")
    public void testTabGroupOverflowMenuInTabSwitcher_noDeleteIncognito() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        Journeys.prepareTabsWithThumbnails(mNtp, 1, 2, "about:blank", WebPageStation::newBuilder);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        // Ignore color because incognito's color state list is different.

        // Click the delete action button to close the group
        String deleteButtonText = cta.getString(R.string.delete_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(deleteButtonText), withId(R.id.menu_item_text)))
                .check(doesNotExist());

        String closeButtonText = cta.getString(R.string.close_tab_group_menu_item);
        onView(allOf(withText(closeButtonText), withId(R.id.menu_item_text))).perform(click());

        // Closing the last incognito tabs will select the regular tab model.
        CriteriaHelper.pollUiThread(
                () -> {
                    return !cta.getTabModelSelectorSupplier()
                            .get()
                            .isIncognitoBrandedModelSelected();
                });

        // Verify the regular tab model still has a tab.
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/353463207")
    public void testTabGroupOverflowMenuInTabSwitcher_deleteGroupDecline() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        verifyFirstCardTitle("2 tabs");
        verifyFirstCardColor(TabGroupColorId.GREY);

        // Click the delete action button to close the group
        String deleteButtonText = cta.getString(R.string.delete_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(deleteButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the delete dialog exists.
        waitForView(withId(R.id.stop_showing_check_box));
        // Decline the action.
        Espresso.pressBack();
        // Verify the tab group was not closed.
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/360393681")
    public void testTabGroupOverflowMenuInTabSwitcher_deleteGroupDoNotShowAgain() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        String expectedDescription = "Open the tab group action menu for tab group Test";
        SnackbarManager snackbarManager = cta.getSnackbarManager();
        createTabs(cta, false, 4);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 4);

        // Merge last two tabs into a group.
        TabListEditorTestingRobot robot = new TabListEditorTestingRobot();
        enterTabListEditor(tabSwitcher);
        robot.resultRobot.verifyTabListEditorIsVisible();

        robot.actionRobot.clickItemAtAdapterPosition(2);
        robot.actionRobot.clickItemAtAdapterPosition(3);
        robot.actionRobot.clickToolbarMenuButton().clickToolbarMenuItem("Group tabs");
        robot.resultRobot.verifyTabListEditorIsHidden();

        // Verify the visual data dialog exists.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        waitForView(withId(R.id.visual_data_dialog_layout));

        // Change the title.
        editGroupVisualDataDialogTitle(cta, "Test");
        // Accept the change.
        onView(withId(R.id.positive_button)).perform(click());
        verifyModalDialogHidingAnimationCompleteInTabSwitcher();
        verifyTabSwitcherCardCount(cta, 3);

        // Merge first two tabs into a group.
        robot = new TabListEditorTestingRobot();
        enterTabListEditor(tabSwitcher);
        robot.resultRobot.verifyTabListEditorIsVisible();

        robot.actionRobot.clickItemAtAdapterPosition(0);
        robot.actionRobot.clickItemAtAdapterPosition(1);
        robot.actionRobot.clickToolbarMenuButton().clickToolbarMenuItem("Group tabs");
        robot.resultRobot.verifyTabListEditorIsHidden();

        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Click the delete action button to close the group "Test"
        String deleteButtonText = cta.getString(R.string.delete_tab_group_menu_item);
        onView(allOf(withContentDescription(expectedDescription), withId(R.id.action_button)))
                .perform(click());
        onView(allOf(withText(deleteButtonText), withId(R.id.menu_item_text))).perform(click());

        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the delete dialog exists.
        waitForView(withId(R.id.stop_showing_check_box));
        // Select the checkbox.
        onView(withId(R.id.stop_showing_check_box)).perform(click());
        // Confirm the action.
        onView(withId(R.id.positive_button)).perform(click());
        // Verify the tab group was closed.
        verifyTabSwitcherCardCount(cta, 1);

        // Click the delete action button to delete the group
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(deleteButtonText), withId(R.id.menu_item_text))).perform(click());
        // Verify the delete dialog does not exist.
        onView(withId(R.id.stop_showing_check_box)).check(doesNotExist());
        // Verify the tab group was closed.
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoBarController);
        verifyTabSwitcherCardCount(cta, 0);
        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    public void testTabGroupDialogSingleTab() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 1);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 1);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/360393681")
    public void testTabGroupOverflowMenuInTabSwitcher_deleteGroupNoShowSyncDisabled() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        TabSwitcherStation tabSwitcher = enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        // Create a tab group.
        mergeNormalTabsToGroupWithDialog(tabSwitcher, 2);
        verifyGroupVisualDataDialogOpenedAndDismiss(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Verify the delete action button does not exist
        String deleteButtonText = cta.getString(R.string.delete_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(deleteButtonText), withId(R.id.menu_item_text)))
                .check(doesNotExist());
    }

    @Test
    @MediumTest
    public void testUndoGroupMergeInTabSwitcher_TabToGroupAdjacent() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        // Get the next suggested color id.
        TabModel tabModel = getCurrentModel();
        int nextSuggestedColorId = getNextSuggestedColorId(tabModel);

        // Merge first two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);
        ThreadUtils.runOnUiThreadBlocking(
                () -> tabModel.setTabGroupTitle(normalTabModel.getTabAt(0).getTabGroupId(), "Foo"));
        verifyTabSwitcherCardCount(cta, 2);

        // Assert default color was set properly.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(0));

        // Merge tab group of 2 at first index with the 3rd tab.
        mergeAllNormalTabsToAGroup(cta);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoGroupSnackbarController);

        // Assert the default color is still the tab group color
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(0));

        // Undo merge in tab switcher.
        verifyTabSwitcherCardCount(cta, 1);
        assertEquals("3", snackbarManager.getCurrentSnackbarForTesting().getTextForTesting());
        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab tab0 = normalTabModel.getTabAt(0);
                    Tab tab1 = normalTabModel.getTabAt(1);
                    Tab tab2 = normalTabModel.getTabAt(2);
                    assertEquals(tab0.getTabGroupId(), tab1.getTabGroupId());
                    assertEquals(tab0.getTabGroupId(), tab1.getTabGroupId());
                    assertNull(tab2.getTabGroupId());
                    assertEquals("Foo", tabModel.getTabGroupTitle(tab1.getTabGroupId()));
                    assertEquals(
                            nextSuggestedColorId, tabModel.getTabGroupColor(tab1.getTabGroupId()));
                });
    }

    @Test
    @MediumTest
    public void testGroupMerge_UndoBarGoneAfterManualUngroup() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        // Merge first two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);

        // Merge tab group of 2 at first index with the 3rd tab.
        mergeAllNormalTabsToAGroup(cta);

        waitForView(withId(R.id.snackbar_button), displayingAtLeastOption(100));

        String ungroupButtonText = cta.getString(R.string.ungroup_tab_group_menu_item);
        onView(withId(R.id.action_button)).perform(click());
        onView(allOf(withText(ungroupButtonText), withId(R.id.menu_item_text))).perform(click());

        onView(withId(R.id.snackbar_button)).check(doesNotExist());
    }

    @Test
    @MediumTest
    public void testUndoGroupMergeInTabSwitcher_GroupToGroupNonAdjacent() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 5);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 5);

        // Get the next suggested color id.
        TabModel tabModel = cta.getTabModelSelectorSupplier().get().getCurrentModel();
        int nextSuggestedColorId1 = getNextSuggestedColorId(tabModel);

        // Merge last two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(3, 4);
        createTabGroup(cta, false, tabGroup);
        verifyTabSwitcherCardCount(cta, 4);

        // Assert default color 1 was set properly.
        assertEquals(nextSuggestedColorId1, getTabGroupColorForTabAt(4));

        // Get the next suggested color id.
        int nextSuggestedColorId2 = getNextSuggestedColorId(tabModel);

        // Merge first two tabs into a group.
        List<Tab> tabGroup2 = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup2);
        verifyTabSwitcherCardCount(cta, 3);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabModel.setTabGroupTitle(normalTabModel.getTabAt(3).getTabGroupId(), "Foo");
                    tabModel.setTabGroupTitle(normalTabModel.getTabAt(1).getTabGroupId(), "Bar");
                });

        // Assert default color 2 was set properly.
        assertEquals(nextSuggestedColorId2, getTabGroupColorForTabAt(1));

        // Merge the two tab groups into a group.
        List<Tab> tabGroup3 = getTabsAtIndices(0, 3);
        createTabGroup(cta, false, tabGroup3);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoGroupSnackbarController);

        // Assert default color 2 was set as the overall merged group color.
        assertEquals(nextSuggestedColorId2, getTabGroupColorForTabAt(3));

        // Undo merge in tab switcher.
        verifyTabSwitcherCardCount(cta, 2);
        assertEquals("4", snackbarManager.getCurrentSnackbarForTesting().getTextForTesting());
        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 3);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "Foo",
                            tabModel.getTabGroupTitle(normalTabModel.getTabAt(4).getTabGroupId()));
                    assertEquals(
                            "Bar",
                            tabModel.getTabGroupTitle(normalTabModel.getTabAt(0).getTabGroupId()));
                    assertEquals(
                            nextSuggestedColorId1,
                            tabModel.getTabGroupColor(normalTabModel.getTabAt(4).getTabGroupId()));
                    assertEquals(
                            nextSuggestedColorId2,
                            tabModel.getTabGroupColor(normalTabModel.getTabAt(0).getTabGroupId()));
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupMergeInTabSwitcher_GroupToGroupNonAdjacent_TabsAreSelected() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 5);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 5);

        // Get the next suggested color id.
        TabModel tabModel = cta.getTabModelSelectorSupplier().get().getCurrentModel();
        int nextSuggestedColorId1 = getNextSuggestedColorId(tabModel);

        // Merge last two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(3, 4);
        createTabGroup(cta, false, tabGroup);
        verifyTabSwitcherCardCount(cta, 4);

        // Assert default color 1 was set properly.
        assertEquals(nextSuggestedColorId1, getTabGroupColorForTabAt(4));

        // Get the next suggested color id.
        int nextSuggestedColorId2 = getNextSuggestedColorId(tabModel);

        // Merge first two tabs into a group.
        List<Tab> tabGroup2 = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup2);
        verifyTabSwitcherCardCount(cta, 3);

        // Assert default color 2 was set properly.
        assertEquals(nextSuggestedColorId2, getTabGroupColorForTabAt(1));

        // Verify the 2nd tab group is selected.
        verifyItemSelectedAtPosition(2);

        // Merge the two tab groups into a group.
        List<Tab> tabGroup3 = getTabsAtIndices(0, 3);
        createTabGroup(cta, false, tabGroup3);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoGroupSnackbarController);

        // Assert default color 2 was set as the overall merged group color.
        assertEquals(nextSuggestedColorId2, getTabGroupColorForTabAt(3));

        // After the merge, the tab group which was merged should now be selected.
        verifyItemSelectedAtPosition(0);

        // Undo merge in tab switcher.
        verifyTabSwitcherCardCount(cta, 2);
        assertEquals("4", snackbarManager.getCurrentSnackbarForTesting().getTextForTesting());
        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 3);

        // After the undo, the original tab group should be selected.
        verifyItemSelectedAtPosition(2);
    }

    @Test
    @MediumTest
    public void testUndoGroupMergeInTabSwitcher_PostMergeGroupTitleCommit() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        // Get the next suggested color id.
        TabModel tabModel = cta.getTabModelSelectorSupplier().get().getCurrentModel();
        int nextSuggestedColorId = getNextSuggestedColorId(tabModel);

        // Merge first two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabModel.setTabGroupTitle(normalTabModel.getTabAt(0).getTabGroupId(), "Foo");
                });
        verifyTabSwitcherCardCount(cta, 2);

        // Assert default color was set properly.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(1));

        // Merge tab group of 2 at first index with the 3rd tab.
        mergeAllNormalTabsToAGroup(cta);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoGroupSnackbarController);

        // Assert default color was set properly for the overall merged group.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(2));

        // Check that the old group title was handed over when the group merge is committed.
        ThreadUtils.runOnUiThreadBlocking(() -> snackbarManager.dismissAllSnackbars());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "Foo",
                            tabModel.getTabGroupTitle(normalTabModel.getTabAt(0).getTabGroupId()));
                });

        // Assert color still exists post snackbar dismissal.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(1));
    }

    @Test
    @MediumTest
    public void testUndoClosure_UndoGroupClosure() {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        TabModel tabModel = getCurrentModel();
        createTabs(cta, false, 2);

        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        assertNull(snackbarManager.getCurrentSnackbarForTesting());

        // Get the next suggested color id.
        int nextSuggestedColorId = getNextSuggestedColorId(getCurrentModel());

        // Merge first two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);
        verifyTabSwitcherCardCount(cta, 1);

        // Assert default color was set properly.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(1));
        ThreadUtils.runOnUiThreadBlocking(() -> snackbarManager.dismissAllSnackbars());

        // Temporarily save the tab to get the tab group id later.
        Tab tab2 = ThreadUtils.runOnUiThreadBlocking(() -> normalTabModel.getTabAt(1));

        closeFirstTabGroupInTabSwitcher(cta);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoBarController);
        verifyTabSwitcherCardCount(cta, 0);

        CriteriaHelper.pollInstrumentationThread(TabUiTestHelper::verifyUndoBarShowingAndClickUndo);
        verifyTabSwitcherCardCount(cta, 1);

        // Assert default color still persists.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(1));
    }

    @Test
    @MediumTest
    public void testUndoClosure_AcceptGroupClosure() {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = mActivityTestRule.getActivity().getSnackbarManager();
        createTabs(cta, false, 2);

        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        assertNull(snackbarManager.getCurrentSnackbarForTesting());

        // Get the next suggested color id.
        int nextSuggestedColorId = getNextSuggestedColorId(getCurrentModel());

        // Merge first two tabs into a group.
        TabModel normalTabModel = cta.getTabModelSelector().getModel(false);
        List<Tab> tabGroup = getTabsAtIndices(0, 1);
        createTabGroup(cta, false, tabGroup);
        verifyTabSwitcherCardCount(cta, 1);

        // Assert default color was set properly.
        assertEquals(nextSuggestedColorId, getTabGroupColorForTabAt(1));
        ThreadUtils.runOnUiThreadBlocking(() -> snackbarManager.dismissAllSnackbars());

        // Check that the tab group ID is set before closure.
        Tab tab2 = ThreadUtils.runOnUiThreadBlocking(() -> normalTabModel.getTabAt(1));
        TabGroupId groupId = tab2.getTabGroupId();
        assertNotNull(groupId);

        closeFirstTabGroupInTabSwitcher(cta);
        assertTrue(
                snackbarManager.getCurrentSnackbarForTesting().getController()
                        instanceof UndoBarController);
        verifyTabSwitcherCardCount(cta, 0);

        ThreadUtils.runOnUiThreadBlocking(() -> snackbarManager.dismissAllSnackbars());
    }

    @Test
    @MediumTest
    public void testHairlineVisibility() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        Journeys.createTabsFast(
                mNtp,
                Collections.nCopies(9, UrlConstantResolver.getOriginalNativeNtpUrl()),
                /* isIncognito= */ false,
                RegularNewTabPageStation::newNativeNtpBuilder);
        enterTabSwitcher(cta);

        // Scroll to make hairline visible.
        onView(tabSwitcherViewMatcher()).perform(RecyclerViewActions.scrollToPosition(9));
        onView(withId(R.id.pane_hairline)).check(matches(withEffectiveVisibility(VISIBLE)));

        // Scroll back to top to make hairline gone.
        onView(tabSwitcherViewMatcher()).perform(RecyclerViewActions.scrollToPosition(0));
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        onView(withId(R.id.pane_hairline))
                                .check(matches(withEffectiveVisibility(GONE)));
                        return true;
                    } catch (Throwable e) {
                        return false;
                    }
                });
    }

    private void enterTabListEditor(TabSwitcherStation tabSwitcher) {
        tabSwitcher.openAppMenu().clickSelectTabs();
    }

    private void simulateJpegHasCachedWithAspectRatio(double aspectRatio) throws IOException {
        TabModel currentModel = mActivityTestRule.getActivity().getCurrentTabModel();
        int jpegWidth = 125;
        int jpegHeight = (int) (jpegWidth * 1.0 / aspectRatio);
        for (int i = 0; i < mActivityTestRule.tabsCount(currentModel.isIncognito()); i++) {
            int j = i;
            Tab tab = ThreadUtils.runOnUiThreadBlocking(() -> currentModel.getTabAt(j));
            Bitmap bitmap = Bitmap.createBitmap(jpegWidth, jpegHeight, Config.ARGB_8888);
            encodeJpeg(tab, bitmap);
        }
    }

    private void simulateJpegHasCachedWithDefaultAspectRatio() throws IOException {
        simulateJpegHasCachedWithAspectRatio(
                TabCardThemeUtil.getTabThumbnailAspectRatio(
                        mActivityTestRule.getActivity(),
                        mActivityTestRule.getActivity().getBrowserControlsManager()));
    }

    private void encodeJpeg(Tab tab, Bitmap bitmap) throws IOException {
        FileOutputStream outputStream =
                new FileOutputStream(TabContentManager.getTabThumbnailFileJpeg(tab.getId()));
        bitmap.compress(Bitmap.CompressFormat.JPEG, 50, outputStream);
        outputStream.close();
    }

    private Matcher<View> tabSwitcherViewMatcher() {
        return allOf(
                isDescendantOfA(
                        withId(
                                TabUiTestHelper.getTabSwitcherAncestorId(
                                        mActivityTestRule.getActivity()))),
                withId(R.id.tab_list_recycler_view));
    }

    private void waitForTabSwitcherCardCount(ChromeTabbedActivity cta, int expectedCount) {
        CriteriaHelper.pollUiThread(
                () -> {
                    View ancestor = cta.findViewById(TabUiTestHelper.getTabSwitcherAncestorId(cta));
                    Criteria.checkThat(ancestor, Matchers.notNullValue());
                    RecyclerView recyclerView = ancestor.findViewById(R.id.tab_list_recycler_view);
                    Criteria.checkThat(recyclerView, Matchers.notNullValue());
                    Criteria.checkThat(recyclerView.isComputingLayout(), Matchers.is(false));
                    Criteria.checkThat(recyclerView.isAnimating(), Matchers.is(false));
                    RecyclerView.Adapter<?> adapter = recyclerView.getAdapter();
                    Criteria.checkThat(adapter, Matchers.notNullValue());
                    Criteria.checkThat(adapter.getItemCount(), Matchers.is(expectedCount));
                });
        verifyTabSwitcherCardCount(cta, expectedCount);
    }

    private void mergeNormalTabsToGroupWithDialog(TabSwitcherStation tabSwitcher, int tabCount) {
        TabListEditorTestingRobot robot = new TabListEditorTestingRobot();
        enterTabListEditor(tabSwitcher);
        robot.resultRobot.verifyTabListEditorIsVisible();

        for (int i = 0; i < tabCount; i++) {
            robot.actionRobot.clickItemAtAdapterPosition(i);
        }
        robot.actionRobot
                .clickToolbarMenuButton()
                .clickToolbarMenuItem(
                        tabCount == 1 ? "Add tab to new group" : "Add tabs to new group");
        robot.resultRobot.verifyTabListEditorIsHidden();
    }

    private void verifyGroupVisualDataDialogOpenedAndDismiss(ChromeTabbedActivity cta) {
        // Verify that the modal dialog is now showing.
        verifyModalDialogShowingAnimationCompleteInTabSwitcher();
        // Verify the visual data dialog exists.
        waitForView(withId(R.id.visual_data_dialog_layout));
        // Wait until the keyboard is showing.
        KeyboardVisibilityDelegate delegate = cta.getWindowAndroid().getKeyboardDelegate();
        CriteriaHelper.pollUiThread(
                () -> delegate.isKeyboardObscuring(cta.getCompositorViewHolderForTesting()));
        // Dismiss the tab group visual data dialog.
        dismissAllModalDialogs();
        // Verify that the modal dialog is now hidden.
        verifyModalDialogHidingAnimationCompleteInTabSwitcher();
    }

    private void editGroupVisualDataDialogTitle(ChromeTabbedActivity cta, String title) {
        onView(withId(R.id.title_input_text))
                .perform(click())
                .perform(replaceText(title))
                .perform(pressImeActionButton());
        // Wait until the keyboard is hidden to make sure the edit has taken effect.
        KeyboardVisibilityDelegate delegate = cta.getWindowAndroid().getKeyboardDelegate();
        CriteriaHelper.pollUiThread(
                () -> !delegate.isKeyboardObscuring(cta.getCompositorViewHolderForTesting()));
    }

    private void verifyFirstCardTitle(String title) {
        onView(
                        allOf(
                                isDescendantOfA(
                                        withId(
                                                TabUiTestHelper.getTabSwitcherAncestorId(
                                                        mActivityTestRule.getActivity()))),
                                withId(R.id.tab_list_recycler_view)))
                .check(
                        (v, noMatchException) -> {
                            if (noMatchException != null) throw noMatchException;

                            RecyclerView recyclerView = (RecyclerView) v;
                            TextView firstCardTitleTextView =
                                    recyclerView
                                            .findViewHolderForAdapterPosition(0)
                                            .itemView
                                            .findViewById(R.id.tab_title);
                            assertEquals(title, firstCardTitleTextView.getText().toString());
                        });
    }

    private void verifyFirstCardColor(@TabGroupColorId int color) {
        onView(allOf(withId(R.id.tab_favicon), withParent(withId(R.id.card_view))))
                .check(
                        (v, noMatchException) -> {
                            if (noMatchException != null) throw noMatchException;

                            ImageView imageView = (ImageView) v;
                            LayerDrawable layerDrawable = (LayerDrawable) imageView.getDrawable();
                            GradientDrawable drawable =
                                    (GradientDrawable) layerDrawable.getDrawable(1);

                            assertEquals(
                                    ColorStateList.valueOf(
                                            TabGroupColorPickerUtils
                                                    .getTabGroupColorPickerItemColor(
                                                            mActivityTestRule.getActivity(),
                                                            color,
                                                            false)),
                                    drawable.getColor());
                        });
    }

    @Test
    @MediumTest
    public void testPinnedTabGroupUngroupRepro() throws Exception {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        Journeys.createTabsFast(
                mNtp,
                Collections.nCopies(2, UrlConstantResolver.getOriginalNativeNtpUrl()),
                /* isIncognito= */ false,
                RegularNewTabPageStation::newNativeNtpBuilder);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        TabModel tabModel = cta.getTabModelSelector().getCurrentModel();
        Tab tab0 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(0));
        Tab tab1 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));
        Tab tab2 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(2));

        // Pin all 3 tabs
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabModel.pinTab(tab0.getId(), false);
                    tabModel.pinTab(tab1.getId(), false);
                    tabModel.pinTab(tab2.getId(), false);
                });

        int ancestorId = TabUiTestHelper.getTabSwitcherAncestorId(cta);

        // Group Tab 2 (tab1)
        ThreadUtils.runOnUiThreadBlocking(() -> tabModel.createSingleTabGroup(tab1));

        // Verify Tab 2 (tab1) moved to index 2 (slot 3 outside pinned range) in TabModel
        assertEquals(
                tab1.getId(),
                (int) ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(2).getId()));

        // Click 3rd card (index 2) in Tab Switcher (opens tab group dialog)
        TabUiTestHelper.clickNthCardFromTabSwitcher(cta, 2);
        TabUiTestHelper.clickFirstTabInDialog(cta);

        // Tab 2 (tab1) should be selected and active
        assertEquals(
                tab1.getId(),
                (int)
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> tabModel.getTabAt(tabModel.index()).getId()));
    }

    private void verifyModalDialogShowingAnimationCompleteInTabSwitcher() {
        CriteriaHelper.pollUiThread(
                () -> {
                    ModalDialogManager modalDialogManager = mModalDialogManagerSupplier.get();
                    Criteria.checkThat(modalDialogManager, Matchers.notNullValue());
                    Criteria.checkThat(modalDialogManager.isShowing(), Matchers.is(true));
                });
    }

    private void verifyModalDialogHidingAnimationCompleteInTabSwitcher() {
        CriteriaHelper.pollUiThread(
                () -> {
                    ModalDialogManager modalDialogManager = mModalDialogManagerSupplier.get();
                    Criteria.checkThat(modalDialogManager, Matchers.notNullValue());
                    Criteria.checkThat(modalDialogManager.isShowing(), Matchers.is(false));
                });
    }

    private void dismissAllModalDialogs() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ModalDialogManager modalDialogManager = mModalDialogManagerSupplier.get();
                    if (modalDialogManager == null) return;

                    modalDialogManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN);
                });
    }

    private void verifyItemSelectedAtPosition(int position) {
        onView(withId(R.id.tab_list_recycler_view))
                .perform(RecyclerViewActions.scrollToPosition(position))
                .check(
                        matches(
                                RecyclerViewMatcherUtils.atPosition(
                                        position,
                                        new BoundedMatcher<>(TabGridView.class) {

                                            @Override
                                            protected boolean matchesSafely(
                                                    TabGridView selectableTabGridView) {

                                                return TabUiTestHelper.isTabViewSelected(
                                                        selectableTabGridView);
                                            }

                                            @Override
                                            public void describeTo(Description description) {
                                                description.appendText(
                                                        "has selected view at position "
                                                                + position);
                                            }
                                        })));
    }

    private List<Tab> getTabsAtIndices(int... indices) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel currentModel = mActivityTestRule.getActivity().getCurrentTabModel();
                    List<Tab> tabs = new ArrayList<>();
                    for (int index : indices) {
                        tabs.add(currentModel.getTabAt(index));
                    }
                    return tabs;
                });
    }

    private @TabGroupColorId int getNextSuggestedColorId(TabModel tabModel) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> TabGroupColorUtils.getNextSuggestedColorId(tabModel));
    }

    private @TabGroupColorId int getTabGroupColorForTabAt(int index) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel tabModel = getCurrentModel();
                    return tabModel.getTabGroupColor(tabModel.getTabAt(index).getTabGroupId());
                });
    }

    private TabModel getCurrentModel() {
        return mActivityTestRule
                .getActivity()
                .getTabModelSelectorSupplier()
                .get()
                .getCurrentModel();
    }
}
