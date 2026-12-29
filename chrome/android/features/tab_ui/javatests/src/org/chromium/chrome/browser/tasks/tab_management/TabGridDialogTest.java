// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static android.view.View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.pressImeActionButton;
import static androidx.test.espresso.action.ViewActions.replaceText;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.intent.Intents.intended;
import static androidx.test.espresso.intent.Intents.intending;
import static androidx.test.espresso.intent.matcher.BundleMatchers.hasEntry;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasAction;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasExtras;
import static androidx.test.espresso.intent.matcher.IntentMatchers.hasType;
import static androidx.test.espresso.matcher.RootMatchers.withDecorView;
import static androidx.test.espresso.matcher.ViewMatchers.isClickable;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayingAtLeast;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.anyOf;
import static org.hamcrest.Matchers.instanceOf;
import static org.hamcrest.Matchers.not;
import static org.hamcrest.Matchers.notNullValue;
import static org.hamcrest.Matchers.nullValue;
import static org.hamcrest.core.IsEqual.equalTo;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.Triggers.noopTo;
import static org.chromium.base.test.transit.ViewElement.displayingAtLeastOption;
import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.R.plurals.bottom_tab_grid_title_placeholder;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.DATA_SHARING;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.DATA_SHARING_JOIN_ONLY;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.addBlankTabs;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.clickFirstCardFromTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.clickFirstTabInDialog;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.clickNthTabInDialog;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.closeFirstTabInDialog;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.closeNthTabInDialog;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.createTabGroup;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.createTabs;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.enterTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.finishActivity;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.getSwipeToDismissAction;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.getTabSwitcherAncestorId;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.leaveTabSwitcher;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.mergeAllNormalTabsToAGroup;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.verifyAllTabsHaveThumbnail;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.verifyTabStripFaviconCount;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.verifyTabSwitcherCardCount;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.waitForThumbnailsToFetch;

import android.app.Activity;
import android.app.Instrumentation.ActivityResult;
import android.content.Intent;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Color;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.ListView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.Nullable;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.espresso.Espresso;
import androidx.test.espresso.UiController;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.espresso.intent.Intents;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.runner.lifecycle.ActivityLifecycleMonitor;
import androidx.test.runner.lifecycle.ActivityLifecycleMonitorRegistry;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.MathUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.TrafficControl;
import org.chromium.base.test.transit.ViewElementMatchesCondition;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.TestAnimations.EnableAnimations;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.homepage.HomepagePolicyManager;
import org.chromium.chrome.browser.hub.HubContainerView;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerContainer;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.hub.IncognitoTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherTabCardFacility;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.transit.SoftKeyboardCondition;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** End-to-end tests for TabGridDialog component. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@EnableFeatures({DATA_SHARING, DATA_SHARING_JOIN_ONLY})
@DisableFeatures({
    TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS,
    ChromeFeatureList.ANDROID_BOTTOM_BAR
})
@Batch(Batch.PER_CLASS)
public class TabGridDialogTest {
    private static final String CUSTOMIZED_TITLE1 = "wfh tips";
    private static final String CUSTOMIZED_TITLE2 = "wfh funs";
    private static final String TEST_PAGE = "/chrome/test/data/android/about.html";
    private static final String PAGE_WITH_HTTPS_CANONICAL_URL =
            "/chrome/test/data/android/share/link_share_https_canonical.html";
    private static final String PAGE_WITH_HTTP_CANONICAL_URL =
            "/chrome/test/data/android/share/link_share_http_canonical.html";

    private static final ActivityLifecycleMonitor sMonitor =
            ActivityLifecycleMonitorRegistry.getInstance();

    private final TabListEditorTestingRobot mSelectionEditorRobot = new TabListEditorTestingRobot();
    private ModalDialogManager mModalDialogManager;
    private PrefService mPrefService;

    // Must force tab re-creation to ensure tab group names make sense.
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(
                            ChromeRenderTestRule.Component.UI_BROWSER_MOBILE_TAB_SWITCHER_GRID)
                    .setRevision(18)
                    .setDescription("Update dialog background color.")
                    .build();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private HomepagePolicyManager mHomepagePolicyManager;
    private WebPageStation mPage;

    @BeforeClass
    public static void setUpBeforeActivityLaunched() {
        ChromeNightModeTestUtils.setUpNightModeBeforeChromeActivityLaunched();
    }

    @ParameterAnnotations.UseMethodParameterBefore(NightModeTestUtils.NightModeParams.class)
    public void setupNightMode(boolean nightModeEnabled) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeNightModeTestUtils.setUpNightModeForChromeActivity(nightModeEnabled);
                });
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
        final ChromeTabbedActivity ctaNightMode =
                ActivityTestUtils.waitForActivity(
                        InstrumentationRegistry.getInstrumentation(), ChromeTabbedActivity.class);
        mActivityTestRule.getActivityTestRule().setActivity(ctaNightMode);
        CriteriaHelper.pollUiThread(
                mActivityTestRule.getActivity().getTabModelSelector()::isTabStateInitialized);
    }

    @Before
    public void setUp() {
        Intents.init();
        // Keep ACTION_CHOOSER from launching the real system share sheet, which would background
        // Chrome and leave the rest of the test (and tearDown) running against a non-resumed
        // Activity. Tests still verify the Intent with intended().
        intending(hasAction(Intent.ACTION_CHOOSER))
                .respondWith(new ActivityResult(Activity.RESULT_OK, null));
        // Some of the tests may finish the activity using moveTaskToBack.
        ChromeTabbedActivity.interceptMoveTaskToBackForTesting();
        mPage = mActivityTestRule.startOnBlankPage();
        CriteriaHelper.pollUiThread(
                mActivityTestRule.getActivity().getTabModelSelector()::isTabStateInitialized);
        mModalDialogManager =
                ThreadUtils.runOnUiThreadBlocking(
                        mActivityTestRule.getActivity()::getModalDialogManager);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile profile =
                            mActivityTestRule
                                    .getActivity()
                                    .getProfileProviderSupplier()
                                    .get()
                                    .getOriginalProfile();
                    mPrefService = UserPrefs.get(profile);
                    ActionConfirmationManager.clearStopShowingPrefsForTesting(mPrefService);
                });
    }

    @After
    public void tearDown() throws Exception {
        try {
            Intents.release();
        } catch (NullPointerException e) {
            // This will fail if the ChromeTabbedActivity is already finished.
            // IntentsTestRule was created to avoid this, but it is deprecated and hard to integrate
            // with batched tests.
        }
        ActivityTestUtils.clearActivityOrientation(mActivityTestRule.getActivity());
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        if (cta == null) return;

        boolean isDestroyed =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return sMonitor.getLifecycleStageOf(cta) == Stage.DESTROYED;
                        });
        if (isDestroyed) return;

        View dialogView = cta.findViewById(R.id.dialog_container_view);
        if (dialogView != null) {
            if (isDialogFullyVisible(cta)) {
                clickScrimToExitDialog(cta);
            }
            waitForDialogHidingAnimation(cta);
        }

        dismissAllModalDialogs();

        if (cta.getLayoutManager().isLayoutVisible(LayoutType.HUB)
                && !cta.getLayoutManager().isLayoutStartingToHide(LayoutType.HUB)) {
            int tabCount =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> cta.getTabModelSelectorSupplier().get().getTotalTabCount());
            if (tabCount == 0) {
                addBlankTabs(cta, false, 1);
            }
        } else {
            LayoutTestUtils.waitForBrowsingLayout(cta);
        }
    }

    @Test
    @MediumTest
    public void testBackPressCloseDialog() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        // Open dialog from tab switcher and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Press back and dialog should be hidden.
        Espresso.pressBack();
        waitForDialogHidingAnimationInTabSwitcher(cta);

        verifyTabSwitcherCardCount(cta, 1);

        // Enter first tab page.
        assertTrue(cta.getLayoutManager().isLayoutVisible(LayoutType.HUB));
        clickFirstCardFromTabSwitcher(cta);
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);

        if (isPhone()) {
            // Open dialog from tab strip and verify dialog is showing correct content.
            openDialogFromStripAndVerify(cta, 2, null);

            // Press back and dialog should be hidden.
            Espresso.pressBack();
            waitForDialogHidingAnimation(cta);
        }
    }

    @Test
    @MediumTest
    public void testBackPressCloseDialogViaGroupStrip() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    public void testClickScrimCloseDialog() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        // Open dialog from tab switcher and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Click scrim view and dialog should be hidden.
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);

        verifyTabSwitcherCardCount(cta, 1);

        // Enter first tab page.
        assertTrue(cta.getLayoutManager().isLayoutVisible(LayoutType.HUB));
        clickFirstCardFromTabSwitcher(cta);
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);

        if (isPhone()) {
            // Open dialog from tab strip and verify dialog is showing correct content.
            openDialogFromStripAndVerify(cta, 2, null);

            // Click scrim view and dialog should be hidden.
            clickScrimToExitDialog(cta);
            waitForDialogHidingAnimation(cta);
        }

        // Checkout the scrim view observer is correctly setup by closing dialog in tab switcher
        // again.
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
    }

    @Test
    @MediumTest
    public void testAddTabHidesDialog() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        // Open dialog from tab switcher and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Add a tab to hide the group. Any foreground launch type will also hide the tab switcher
        // so use a background one to make testing easier.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab parentTab = cta.getTabModelSelector().getModel(false).getTabAt(0);
                    cta.getCurrentTabCreator()
                            .createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    "About title",
                                    TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP,
                                    parentTab,
                                    TabModel.INVALID_TAB_INDEX);
                });
        waitForDialogHidingAnimationInTabSwitcher(cta);

        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @RequiresRestart("Group creation modal dialog is sometimes persistent after dismissing")
    public void testTabGroupDialogUi() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Verify TabGroupsContinuation related functionality is exposed.
        verifyTabGroupDialogUi(cta);
    }

    @Test
    @MediumTest
    public void testUndoClosureInDialog_DialogUndoBar() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Verify close and undo in dialog from tab switcher.
        closeFirstTabInDialog();
        verifyShowingDialog(cta, 1, null);
        verifyDialogUndoBarAndClick();
        verifyShowingDialog(cta, 2, null);

        if (isPhone()) {
            // Verify close and undo in dialog from tab strip.
            clickFirstTabInDialog(cta);
            openDialogFromStripAndVerify(cta, 2, null);
            closeFirstTabInDialog();
            verifyShowingDialog(cta, 1, null);
            verifyDialogUndoBarAndClick();
            verifyShowingDialog(cta, 2, null);
            clickScrimToExitDialog(cta);
            verifyTabStripFaviconCount(cta, 2);
        }
    }

    @Test
    @MediumTest
    public void testTabGroupDialogRemainsOpenOnSyncUpdate() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);
        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        leaveTabSwitcher(cta);

        TabModel model = cta.getTabModelSelector().getModel(false);
        addBlankTabs(cta, false, 3);
        enterTabSwitcher(cta);
        List<Tab> tabs =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> List.of(model.getTabAt(3), model.getTabAt(4), model.getTabAt(5)));
        createTabGroup(cta, false, tabs);

        // Open dialog and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 3, null);

        Callback<Integer> closeTabAt =
                (index) -> {
                    model.getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(model.getTabAt(index)).build(),
                                    /* allowDialog= */ false);
                };
        // Close two tabs in the current group
        ThreadUtils.runOnUiThreadBlocking(closeTabAt.bind(0));
        verifyShowingDialog(cta, 2, null);
        ThreadUtils.runOnUiThreadBlocking(closeTabAt.bind(0));
        verifyShowingDialog(cta, 1, null);

        // Close two tabs in the GTS background group, dialog should still show.
        ThreadUtils.runOnUiThreadBlocking(closeTabAt.bind(1));
        verifyShowingDialog(cta, 1, null);
        ThreadUtils.runOnUiThreadBlocking(closeTabAt.bind(1));
        verifyShowingDialog(cta, 1, null);
        ThreadUtils.runOnUiThreadBlocking(closeTabAt.bind(1));
        verifyShowingDialog(cta, 1, null);
    }

    @Test
    @MediumTest
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    public void testColorPickerOnIconClick() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();

        String blueColor = cta.getString(R.string.tab_group_color_blue);
        String blueColorContentDescription = blueColor;

        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Expect the color icon to be clicked.
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                "Android.TabGroupParity.TabGroupColorChangeActionType", 0, 3)
                        .build();

        // Open dialog and click the color icon to show the color picker.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        onView(withId(R.id.tab_group_color_icon)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(matches(isDisplayed()));

        // Select a non default color and assert the pop up closes.
        onView(withContentDescription(blueColorContentDescription)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(doesNotExist());

        // Back press should close the color picker pop up.
        onView(withId(R.id.tab_group_color_icon)).perform(click());
        Espresso.pressBack();
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(doesNotExist());

        // Clicking ScrimView should close the color picker pop up.
        onView(withId(R.id.tab_group_color_icon)).perform(click());
        clickScrimToExitDialog(cta);
        histograms.assertExpected();
    }

    @Test
    @MediumTest
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    public void testColorPickerOnToolbarMenuItemClick() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();

        String blueColor = cta.getString(R.string.tab_group_color_blue);
        String blueColorContentDescription = blueColor;

        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Expect the edit color menu item to be clicked.
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabGroupParity.TabGroupColorChangeActionType", 1);

        // Open dialog and click the toolbar menu item to show the color picker.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openDialogToolbarMenuAndVerify(cta);
        selectTabGridDialogToolbarMenuItem(cta, "Edit group color");
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(matches(isDisplayed()));

        // Select a non default color and assert the pop up closes.
        onView(withContentDescription(blueColorContentDescription)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(doesNotExist());
        clickScrimToExitDialog(cta);
        watcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSelectionEditorShowHide() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and open selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        // Click navigation button should close selection editor but not tab grid dialog.
        mSelectionEditorRobot.actionRobot.clickToolbarNavigationButton();
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        assertTrue(isDialogFullyVisible(cta));

        // Back press should close both theselectioneditor.
        openSelectionEditorAndVerify(cta, 2);
        Espresso.pressBack();
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        assertTrue(isDialogFullyVisible(cta));

        // Back press again to exit.
        Espresso.pressBack();
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Clicking ScrimView should close both the dialog and selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);
        clickScrimToExitDialog(cta);
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    public void testDialogToolbarSelectionEditor() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and open selection editor and confirm the share action isn't visible.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openDialogToolbarMenuAndVerify(cta);
        onView(withText("Share group"))
                .inRoot(withDecorView(not(cta.getWindow().getDecorView())))
                .check(doesNotExist());
        Espresso.pressBack();
        openSelectionEditorAndVerify(cta, 2);

        // Click navigation button should close selection editor but not tab grid dialog.
        mSelectionEditorRobot.actionRobot.clickToolbarNavigationButton();
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        assertTrue(isDialogFullyVisible(cta));

        // Back press should close only the selection editor.
        openSelectionEditorAndVerify(cta, 2);
        Espresso.pressBack();
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        assertTrue(isDialogFullyVisible(cta));

        // Clicking ScrimView should close both the dialog and selection editor.
        openSelectionEditorAndVerify(cta, 2);
        clickScrimToExitDialog(cta);
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO}) // crbug.com/391655333
    public void testDialogSelectionEditor_BookmarkSingleTabView() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = cta.getSnackbarManager();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        ThreadUtils.runOnUiThreadBlocking(() -> snackbarManager.dismissAllSnackbars());
        verifyTabSwitcherCardCount(cta, 1);

        // Open the selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        // Bookmark one tab and verify edit snackbar.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Bookmark tab");

        waitForView(withId(R.id.snackbar_button), isDescendantOfA(withId(R.id.selectable_list)));
        onView(allOf(withId(R.id.snackbar), isDescendantOfA(withId(R.id.bottom_container))))
                .check(doesNotExist());
        onView(
                        allOf(
                                withId(R.id.snackbar_button),
                                isDescendantOfA(withId(R.id.selectable_list)),
                                isDisplayed()))
                .perform(click());

        finishBookmarkEditActivityAndVerifyTabListEditor(cta);
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO}) // crbug.com/391655333
    public void testDialogSelectionEditor_BookmarkTabsView() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        SnackbarManager snackbarManager = cta.getSnackbarManager();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        ThreadUtils.runOnUiThreadBlocking(() -> snackbarManager.dismissAllSnackbars());
        verifyTabSwitcherCardCount(cta, 1);

        // Open the selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        // Bookmark two tabs and verify edit snackbar.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(1)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Bookmark tabs");

        waitForView(withId(R.id.snackbar_button), isDescendantOfA(withId(R.id.selectable_list)));
        onView(allOf(withId(R.id.snackbar), isDescendantOfA(withId(R.id.bottom_container))))
                .check(doesNotExist());
        onView(
                        allOf(
                                withId(R.id.snackbar_button),
                                isDescendantOfA(withId(R.id.selectable_list)),
                                isDisplayed()))
                .perform(click());

        finishBookmarkEditActivityAndVerifyTabListEditor(cta);
    }

    private void finishBookmarkEditActivityAndVerifyTabListEditor(ChromeTabbedActivity cta) {
        BookmarkTestUtil.waitForEditActivity().finish();

        // Look in the ChromeTabbedActivity's windows, not the focused one, which may still be
        // the finishing BookmarkEditActivity.
        waitForView(TabListEditorLayout.class, cta, withId(R.id.selectable_list));
    }

    @Test
    @MediumTest
    @RequiresRestart("Share sheet is sometimes persistent when calling pressBack to retract")
    public void testDialogSelectionEditor_ShareActionView() throws TimeoutException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);

        final String httpsCanonicalUrl =
                mActivityTestRule.getTestServer().getURL(PAGE_WITH_HTTPS_CANONICAL_URL);
        mActivityTestRule.loadUrl(httpsCanonicalUrl);

        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        CallbackHelper callbackHelper = new CallbackHelper();
        TabListEditorShareAction.setIntentCallbackForTesting(
                intent -> {
                    callbackHelper.notifyCalled();
                });
        // Share tabs
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(1)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Share tab");

        callbackHelper.waitForOnly();

        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                "Share sheet was not shown.",
                                mActivityTestRule
                                        .getActivity()
                                        .getRootUiCoordinatorForTesting()
                                        .getBottomSheetController(),
                                notNullValue()));

        intended(
                allOf(
                        hasAction(equalTo(Intent.ACTION_CHOOSER)),
                        hasExtras(
                                hasEntry(
                                        equalTo(Intent.EXTRA_INTENT),
                                        allOf(
                                                hasAction(equalTo(Intent.ACTION_SEND)),
                                                hasType("text/plain"))))));
    }

    @Test
    @MediumTest
    @RequiresRestart("Share sheet is sometimes persistent when calling pressBack to retract")
    public void testDialogSelectionEditor_ShareActionTabs() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();

        final String httpsCanonicalUrl =
                mActivityTestRule.getTestServer().getURL(PAGE_WITH_HTTPS_CANONICAL_URL);
        mActivityTestRule.loadUrlInNewTab(httpsCanonicalUrl);

        final String httpCanonicalUrl =
                mActivityTestRule.getTestServer().getURL(PAGE_WITH_HTTP_CANONICAL_URL);
        mActivityTestRule.loadUrlInNewTab(httpCanonicalUrl);

        ArrayList<String> urls = new ArrayList<>();
        urls.add(httpsCanonicalUrl);
        urls.add(httpCanonicalUrl);

        for (int i = 0; i < urls.size(); i++) {
            urls.set(i, (i + 1) + ". " + urls.get(i));
        }
        urls.add("");

        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 3, null);
        openSelectionEditorAndVerify(cta, 3);

        TabListEditorShareAction.setIntentCallbackForTesting(
                result -> {
                    assertEquals(Intent.ACTION_SEND, result.getAction());
                    assertEquals(String.join("\n", urls), result.getStringExtra(Intent.EXTRA_TEXT));
                    assertEquals("text/plain", result.getType());
                    assertEquals("2 links from Chrome", result.getStringExtra(Intent.EXTRA_TITLE));
                });

        // Share tabs
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(1)
                .clickItemAtAdapterPosition(2)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Share tabs");
    }

    @Test
    @MediumTest
    public void testDialogSelectionEditor_ShareActionAllFilterableTabs() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);

        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(1)
                .clickToolbarMenuButton();

        // Check share tabs disabled
        onView(withText("Share tabs")).check(matches(not(isClickable())));
    }

    @Test
    @MediumTest
    public void testDialogSelectionEditor_UndoClose() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 4);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 4);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open the selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 4, null);
        openSelectionEditorAndVerify(cta, 4);

        // Close two tabs and undo.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(2)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Close tabs");
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        verifyShowingDialog(cta, 2, null);
        verifyDialogUndoBarAndClick();
        verifyShowingDialog(cta, 4, null);

        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    public void testDialogSelectionEditor_CloseFromPeripherals_NoUndo() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 4);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 4);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open the selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 4, null);
        openSelectionEditorAndVerify(cta, 4);

        // Close two tabs.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(2)
                .clickToolbarMenuButton()
                .mouseClickToolbarMenuItem("Close tabs");
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        // Verify that the undo bar is not shown.
        onView(
                        allOf(
                                withId(R.id.snackbar_button),
                                isDescendantOfA(withId(R.id.dialog_snack_bar_container_view))))
                .check(doesNotExist());

        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    public void testDialogSelectionEditor_UndoCloseAll() {
        // This test relies on the undo bar, which is only present when the confirmation dialog is
        // not shown.
        ThreadUtils.runOnUiThreadBlocking(
                () -> ActionConfirmationManager.setAllStopShowingPrefsForTesting(mPrefService));

        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 4);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 4);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open the selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 4, null);
        openSelectionEditorAndVerify(cta, 4);

        // Close two tabs and undo.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(1)
                .clickItemAtAdapterPosition(2)
                .clickItemAtAdapterPosition(3)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Close tabs");

        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 0);

        verifyGlobalUndoBarAndClick();
        verifyTabSwitcherCardCount(cta, 1);
    }

    @Test
    @MediumTest
    @RequiresRestart("crbug.com/344674734")
    public void testDialogSelectionEditor_UngroupAll() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 4);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 4);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open the selection editor.
        openDialogFromTabSwitcherAndVerify(cta, 4, null);
        openSelectionEditorAndVerify(cta, 4);

        // Ungroup all four tabs.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(1)
                .clickItemAtAdapterPosition(2)
                .clickItemAtAdapterPosition(3)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Ungroup tabs");

        clickThroughConfirmationDialog();

        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 4);
    }

    @Test
    @MediumTest
    public void testSwipeToDismiss_Dialog() {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        // Create 2 tabs and merge them into one group.
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Swipe to dismiss two tabs in dialog.
        onView(
                        allOf(
                                withId(R.id.tab_list_recycler_view),
                                withParent(withId(R.id.tab_grid_dialog_recycler_view_container))))
                .perform(
                        RecyclerViewActions.actionOnItemAtPosition(
                                1, getSwipeToDismissAction(true)));
        verifyShowingDialog(cta, 1, null);
        onView(
                        allOf(
                                withId(R.id.tab_list_recycler_view),
                                withParent(withId(R.id.tab_grid_dialog_recycler_view_container))))
                .perform(
                        RecyclerViewActions.actionOnItemAtPosition(
                                0, getSwipeToDismissAction(false)));

        clickThroughConfirmationDialog();

        waitForDialogHidingAnimation(cta);
        verifyTabSwitcherCardCount(cta, 0);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testSelectionEditorPosition() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();

        // Position in portrait mode.
        ActivityTestUtils.rotateActivityToOrientation(cta, Configuration.ORIENTATION_PORTRAIT);

        View parentView = cta.getCompositorViewHolderForTesting();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Verify the size and position of TabGridDialog in portrait mode.
        openDialogFromTabSwitcherAndVerify(cta, 3, null);
        checkPosition(cta, true, true);

        // Verify the size and position of TabListEditor in portrait mode.
        openSelectionEditorAndVerify(cta, 3);
        checkPosition(cta, false, true);

        // Verify the size and position of TabListEditor in landscape mode.
        ActivityTestUtils.rotateActivityToOrientation(cta, Configuration.ORIENTATION_LANDSCAPE);
        CriteriaHelper.pollUiThread(() -> parentView.getHeight() < parentView.getWidth());
        checkPosition(cta, false, false);

        // Verify the size and position of TabGridDialog in landscape mode.
        mSelectionEditorRobot.actionRobot.clickToolbarNavigationButton();
        mSelectionEditorRobot.resultRobot.verifyTabListEditorIsHidden();
        assertTrue(isDialogFullyVisible(cta));
        checkPosition(cta, true, false);

        // Verify the positioning in multi-window mode. Adjusting the height of the root view to
        // mock entering/exiting multi-window mode.
        ActivityTestUtils.rotateActivityToOrientation(cta, Configuration.ORIENTATION_PORTRAIT);
        CriteriaHelper.pollUiThread(() -> parentView.getHeight() > parentView.getWidth());
        View rootView = cta.findViewById(R.id.coordinator);
        int rootViewHeight = rootView.getHeight();
        resizeRootViewAndWait(rootView, rootViewHeight / 2);
        checkPosition(cta, true, true);
        openSelectionEditorAndVerify(cta, 3);
        checkPosition(cta, false, true);

        resizeRootViewAndWait(rootView, rootViewHeight);
        checkPosition(cta, false, true);
        checkPosition(cta, true, true);
    }

    @Test
    @LargeTest
    public void testTabGroupNaming() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and modify group title.
        openDialogFromTabSwitcherAndVerify(
                cta,
                2,
                cta.getResources()
                        .getQuantityString(R.plurals.bottom_tab_grid_title_placeholder, 2, 2));
        editDialogTitle(cta, CUSTOMIZED_TITLE1);

        // Verify the title is updated in both tab switcher and dialog.
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyFirstCardTitle(CUSTOMIZED_TITLE1);
        openDialogFromTabSwitcherAndVerify(cta, 2, CUSTOMIZED_TITLE1);

        if (isPhone()) {
            // Modify title in dialog from tab strip.
            clickFirstTabInDialog(cta);
            waitForDialogHidingAnimation(cta);
            openDialogFromStripAndVerify(cta, 2, CUSTOMIZED_TITLE1);
            editDialogTitle(cta, CUSTOMIZED_TITLE2);

            clickScrimToExitDialog(cta);
            waitForDialogHidingAnimation(cta);
            enterTabSwitcher(cta);
            verifyFirstCardTitle(CUSTOMIZED_TITLE2);
        }
    }

    @Test
    @LargeTest
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    // Desktop assumes a hardware keyboard, so the soft keyboard is never shown.
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testTabGroupNaming_KeyboardVisibility() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(
                cta,
                2,
                cta.getResources()
                        .getQuantityString(R.plurals.bottom_tab_grid_title_placeholder, 2, 2));

        // Test title text focus in dialog in tab switcher.
        testTitleTextFocus(cta);

        // Test title text focus in dialog from tab strip.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);
        if (isPhone()) {
            openDialogFromStripAndVerify(cta, 2, null);
            testTitleTextFocus(cta);
        }
    }

    // Regression test for https://crbug.com/40895368
    @Test
    @MediumTest
    public void testTabGroupNaming_afterFocusNoTitleSaved() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(
                cta,
                3,
                cta.getResources()
                        .getQuantityString(R.plurals.bottom_tab_grid_title_placeholder, 3, 3));

        // Click on the title this should not save the title.
        clickTitleTextToFocus(cta);
        verifyTitleTextFocus(cta, true);
        // On desktop, back closes the dialog instead of hiding a soft keyboard.
        if (!DeviceInfo.isDesktop()) {
            Espresso.pressBack();
            verifyTitleTextFocus(cta, false);
            verifyShowingDialog(cta, 3, null);
        }

        // Close a tab and exit dialog.
        closeFirstTabInDialog();
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimation(cta);

        // Verify the default title updated.
        verifyTabSwitcherCardCount(cta, 1);
        String twoTabsString =
                cta.getResources()
                        .getQuantityString(R.plurals.bottom_tab_grid_title_placeholder, 2, 2);
        verifyFirstCardTitle(twoTabsString);
        openDialogFromTabSwitcherAndVerify(cta, 2, twoTabsString);

        // Click on the title. On desktop, back closes the dialog.
        if (!DeviceInfo.isDesktop()) {
            clickTitleTextToFocus(cta);
            verifyTitleTextFocus(cta, true);
            Espresso.pressBack();
            verifyTitleTextFocus(cta, false);
            verifyShowingDialog(cta, 2, null);
        }

        // Confirm actually changing the title works.
        editDialogTitle(cta, CUSTOMIZED_TITLE1);

        // Verify the title is updated in both tab switcher and dialog.
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimation(cta);
        verifyFirstCardTitle(CUSTOMIZED_TITLE1);
        openDialogFromTabSwitcherAndVerify(cta, 2, CUSTOMIZED_TITLE1);
    }

    @Test
    @MediumTest
    @RequiresRestart("Finishes the activity which can have cascading effects.")
    @Restriction(DeviceFormFactor.PHONE)
    public void testDialogInitialShowFromStrip() throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mPage =
                Journeys.prepareTabsWithThumbnails(
                        mPage, 2, 0, "about:blank", WebPageStation::newBuilder);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Restart the activity and open the dialog from strip to check the initial setup of dialog.
        finishActivity(cta);
        mActivityTestRule.restartMainActivityFromLauncher();
        final ChromeTabbedActivity restartedCta = mActivityTestRule.getActivity();
        CriteriaHelper.pollUiThread(restartedCta.getTabModelSelector()::isTabStateInitialized);
        openDialogFromStripAndVerify(restartedCta, 2, null);
        closeNthTabInDialog(0);
        verifyShowingDialog(restartedCta, 1, null);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisableFeatures({DATA_SHARING, DATA_SHARING_JOIN_ONLY}) // Needs new goldens post-launch.
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testRenderDialog_3Tabs_Portrait(boolean nightModeEnabled) throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mPage =
                Journeys.prepareTabsWithThumbnails(
                        mPage, 3, 0, "about:blank", WebPageStation::newBuilder);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);
        waitForThumbnailsToFetch(getRecyclerView(cta));
        verifyAllTabsHaveThumbnail(cta.getCurrentTabModel());

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 3, null);

        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        waitForThumbnailsToFetch(
                (RecyclerView) dialogView.findViewById(R.id.tab_list_recycler_view));
        mRenderTestRule.render(dialogView, "3_tabs_portrait");
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    @DisableFeatures({DATA_SHARING, DATA_SHARING_JOIN_ONLY}) // Needs new goldens post-launch.
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testRenderDialog_3Tabs_Landscape_NewAspectRatio(boolean nightModeEnabled)
            throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mPage =
                Journeys.prepareTabsWithThumbnails(
                        mPage, 3, 0, "about:blank", WebPageStation::newBuilder);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);
        waitForThumbnailsToFetch(getRecyclerView(cta));
        verifyAllTabsHaveThumbnail(cta.getCurrentTabModel());

        // Rotate to landscape mode and create a tab group.
        rotateToLandscapeAndWaitForLayout(cta);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 3, null);

        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        waitForThumbnailsToFetch(
                (RecyclerView) dialogView.findViewById(R.id.tab_list_recycler_view));
        mRenderTestRule.render(dialogView, "3_tabs_landscape_new_aspect_ratio");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisableFeatures({DATA_SHARING, DATA_SHARING_JOIN_ONLY}) // Needs new goldens post-launch.
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testRenderDialog_5Tabs_InitialScroll(boolean nightModeEnabled) throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mPage =
                Journeys.prepareTabsWithThumbnails(
                        mPage, 5, 0, "about:blank", WebPageStation::newBuilder);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 5);
        waitForThumbnailsToFetch(getRecyclerView(cta));
        verifyAllTabsHaveThumbnail(cta.getCurrentTabModel());

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 5, null);

        // Select the last tab and reopen the dialog. Verify that the dialog has scrolled to the
        // correct position.
        clickNthTabInDialog(cta, 4);
        enterTabSwitcher(cta);
        openDialogFromTabSwitcherAndVerify(cta, 5, null);

        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        waitForThumbnailsToFetch(
                (RecyclerView) dialogView.findViewById(R.id.tab_list_recycler_view));
        mRenderTestRule.render(dialogView, "5_tabs_select_last");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisableFeatures({DATA_SHARING, DATA_SHARING_JOIN_ONLY}) // Needs new goldens post-launch.
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testRenderDialog_TabGroupColorChange(boolean nightModeEnabled) throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();

        String blueColor = cta.getString(R.string.tab_group_color_blue);
        String redColor = cta.getString(R.string.tab_group_color_red);

        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Open dialog and click the color icon to show the color picker.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        onView(withId(R.id.tab_group_color_icon)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(matches(isDisplayed()));

        // Select a non default color and assert the pop up closes.
        onView(withContentDescription(blueColor)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(doesNotExist());

        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        waitForThumbnailsToFetch(getRecyclerView(cta));
        // Take the GTS first snapshot, which should have the second color (blue) shown.
        mRenderTestRule.render(getRecyclerView(cta), "GTS_tab_group_color_initial");

        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        // The dialog view is only attached while the dialog is showing.
        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        waitForThumbnailsToFetch(
                (RecyclerView) dialogView.findViewById(R.id.tab_list_recycler_view));
        // Take the dialog first snapshot, which should have the second color (blue) shown.
        mRenderTestRule.render(dialogView, "dialog_tab_group_color_initial");

        onView(withId(R.id.tab_group_color_icon)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(matches(isDisplayed()));

        // Select a non default color and assert the pop up closes.
        onView(withContentDescription(redColor)).perform(click());
        onView(
                        allOf(
                                instanceOf(TabGroupColorPickerContainer.class),
                                withId(R.id.color_picker_container)))
                .check(doesNotExist());

        waitForThumbnailsToFetch(
                (RecyclerView) dialogView.findViewById(R.id.tab_list_recycler_view));
        // Take the dialog second snapshot, which should have the third color (red) shown.
        mRenderTestRule.render(dialogView, "dialog_tab_group_color_changed");

        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        waitForThumbnailsToFetch(getRecyclerView(cta));
        // Take the GTS second snapshot, which should have the third color (red) shown.
        mRenderTestRule.render(getRecyclerView(cta), "GTS_tab_group_color_changed");
    }

    @Test
    @MediumTest
    public void testAdjustBackGroundViewAccessibilityImportance() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Verify accessibility importance adjustment when opening dialog from tab switcher.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        verifyBackgroundViewAccessibilityImportanceInSwitcher(cta, true);
        Espresso.pressBack();
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyBackgroundViewAccessibilityImportanceInSwitcher(cta, false);

        // Verify accessibility importance adjustment when opening dialog from tab strip.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);
        if (isPhone()) {
            openDialogFromStripAndVerify(cta, 2, null);
            verifyBackgroundViewAccessibilityImportance(cta, true);
            Espresso.pressBack();
            waitForDialogHidingAnimation(cta);
        }
        verifyBackgroundViewAccessibilityImportance(cta, false);
    }

    @Test
    @MediumTest
    public void testAccessibilityString() throws ExecutionException {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 3);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Verify the initial group card content description.
        // Grouping replaces the first card, so lay it out before reading its view.
        onView(
                        allOf(
                                isDescendantOfA(withId(getTabSwitcherAncestorId(cta))),
                                withId(R.id.tab_list_recycler_view)))
                .perform(RecyclerViewActions.scrollToPosition(0));
        RecyclerView recyclerView = getRecyclerView(cta);
        assertNotNull(recyclerView);
        View firstItem = recyclerView.findViewHolderForAdapterPosition(0).itemView;
        String expandTargetString = "Expand tab group with 3 tabs, color Grey.";
        assertEquals(expandTargetString, firstItem.getContentDescription());

        // Back button content description should update with group title.
        String collapseTargetString = "Collapse tab group with 3 tabs.";
        openDialogFromTabSwitcherAndVerify(cta, 3, null);
        verifyDialogBackButtonContentDescription(cta, collapseTargetString);

        // Set title programmatically as doing this through the UI is flaky due to the keyboard
        // state not being particularly reliable.
        TabModelSelector selector = cta.getTabModelSelector();
        TabModel tabModel = selector.getModel(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId tabGroupId = tabModel.getTabAt(0).getTabGroupId();
                    tabModel.setTabGroupTitle(tabGroupId, CUSTOMIZED_TITLE1);
                });
        collapseTargetString = "Collapse " + CUSTOMIZED_TITLE1 + " tab group with 3 tabs.";
        verifyDialogBackButtonContentDescription(cta, collapseTargetString);

        // Group card content description should update with group title.
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        verifyFirstCardTitle(CUSTOMIZED_TITLE1);
        expandTargetString = "Expand " + CUSTOMIZED_TITLE1 + " tab group with 3 tabs, color Grey.";
        assertEquals(expandTargetString, firstItem.getContentDescription());

        // Verify the TabSwitcher group card action button content description should update with
        // group title.
        View actionButton = firstItem.findViewById(R.id.action_button);
        String actionButtonTargetString =
                "Open the tab group action menu for tab group "
                        + CUSTOMIZED_TITLE1
                        + ", color Grey.";
        assertEquals(actionButtonTargetString, actionButton.getContentDescription());

        // Back button content description should update with group count change.
        openDialogFromTabSwitcherAndVerify(cta, 3, CUSTOMIZED_TITLE1);
        closeFirstTabInDialog();
        verifyShowingDialog(cta, 2, CUSTOMIZED_TITLE1);
        collapseTargetString = "Collapse " + CUSTOMIZED_TITLE1 + " tab group with 2 tabs.";
        verifyDialogBackButtonContentDescription(cta, collapseTargetString);

        // Group card content description should update with group count change.
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        expandTargetString = "Expand " + CUSTOMIZED_TITLE1 + " tab group with 2 tabs, color Grey.";
        assertEquals(expandTargetString, firstItem.getContentDescription());

        // Back button content description should restore when the group loses customized title.
        openDialogFromTabSwitcherAndVerify(cta, 2, CUSTOMIZED_TITLE1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId tabGroupId = tabModel.getTabAt(0).getTabGroupId();
                    tabModel.deleteTabGroupTitle(tabGroupId);
                });
        verifyShowingDialog(cta, 2, null);
        collapseTargetString = "Collapse tab group with 2 tabs.";
        verifyDialogBackButtonContentDescription(cta, collapseTargetString);

        // Back button content description should update when the group becomes a single tab.
        closeFirstTabInDialog();
        verifyShowingDialog(cta, 1, "1 tab");
        collapseTargetString = "Collapse 1 tab.";
        verifyDialogBackButtonContentDescription(cta, collapseTargetString);

        // Group card content description should restore when the group becomes a single tab.
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimationInTabSwitcher(cta);
        assertEquals("Expand tab group with 1 tab, color Grey.", firstItem.getContentDescription());

        // Programmatically ungroup. The group card at position 0 is rebound asynchronously as a
        // single tab card.
        RegularTabSwitcherStation tabSwitcher =
                TrafficControl.hopOnAt(cta, new RegularTabSwitcherStation());
        Tab tab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(0));
        String tabTitle = ChromeTabUtils.getTitleOnUiThread(tab);
        TabSwitcherTabCardFacility card =
                tabSwitcher
                        .runOnUiThreadTo(
                                () ->
                                        tabModel.getTabUngrouper()
                                                .ungroupTabs(
                                                        List.of(tab),
                                                        /* trailing= */ true,
                                                        /* allowDialog= */ false))
                        .enterFacility(
                                new TabSwitcherTabCardFacility(
                                        /* cardIndex= */ 0, tab.getId(), tabTitle));

        // Single tab cards have no group description, and the Close button content description
        // should restore. These are bound separately from the title, so wait for them too.
        card.noopTo()
                .waitFor(
                        new ViewElementMatchesCondition(
                                card.cardViewElement,
                                withContentDescription(
                                        anyOf(nullValue(String.class), equalTo("")))),
                        new ViewElementMatchesCondition(
                                card.closeButtonElement,
                                withContentDescription("Close " + tabTitle + " tab")));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testStripDialog_TabListEditorCloseAll_NoCustomHomepage() {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        // Create a tab group with 2 tabs.
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Enter tab switcher and select first tab.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);

        // Make sure tab strip is showing.
        CriteriaHelper.pollUiThread(
                () ->
                        mActivityTestRule
                                        .getActivity()
                                        .getBrowserControlsManager()
                                        .getBottomControlOffset()
                                == 0);
        waitForView(withId(R.id.toolbar_show_group_dialog_button), displayingAtLeastOption(100));

        // Test opening dialog from strip and from tab switcher.
        openDialogFromStripAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        // Close two tabs.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(1)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Close tabs");

        clickThroughConfirmationDialog();

        // Rather than destroying the activity the GTS should be showing.
        LayoutTestUtils.waitForHubLayout(cta);
        verifyTabSwitcherCardCount(cta, 0);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testStripDialog_TabListEditorCloseAll_CustomHomepage() {
        GURL url =
                new GURL(
                        mActivityTestRule
                                .getEmbeddedTestServerRule()
                                .getServer()
                                .getURL("/chrome/test/data/android/google.html"));
        when(mHomepagePolicyManager.isHomepageLocationPolicyManaged()).thenReturn(true);
        when(mHomepagePolicyManager.getHomepageLocationPolicyUrl()).thenReturn(url);

        HomepagePolicyManager.setInstanceForTests(mHomepagePolicyManager);
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        // Create a tab group with 2 tabs.
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);

        // Enter tab switcher and select first tab.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);

        // Make sure tab strip is showing.
        CriteriaHelper.pollUiThread(
                () ->
                        mActivityTestRule
                                        .getActivity()
                                        .getBrowserControlsManager()
                                        .getBottomControlOffset()
                                == 0);
        waitForView(withId(R.id.toolbar_show_group_dialog_button), displayingAtLeastOption(100));

        // Test opening dialog from strip and from tab switcher.
        openDialogFromStripAndVerify(cta, 2, null);
        openSelectionEditorAndVerify(cta, 2);

        // Close two tabs.
        mSelectionEditorRobot
                .actionRobot
                .clickItemAtAdapterPosition(0)
                .clickItemAtAdapterPosition(1)
                .clickToolbarMenuButton()
                .clickToolbarMenuItem("Close tabs");

        clickThroughConfirmationDialog();

        // With a custom homepage exit the app.
        CriteriaHelper.pollUiThread(() -> cta.isDestroyed());
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @RequiresRestart
    public void testDialogSetup_WithRestart() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPrefService.setBoolean(Pref.DID_SYNC_TAB_GROUPS_IN_LAST_SESSION, false);
                    TabModelSelector selector =
                            mActivityTestRule.getActivity().getTabModelSelector();
                    TabModel model = selector.getCurrentModel();
                    Tab tab = model.getTabAt(0);
                    model.createSingleTabGroup(tab);
                });

        // Create a tab group with 2 tabs.
        finishActivity(mActivityTestRule.getActivity());

        // Restart Chrome and make sure tab strip is showing.
        mActivityTestRule.restartMainActivityFromLauncher();
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        CriteriaHelper.pollUiThread(cta.getTabModelSelector()::isTabStateInitialized);
        CriteriaHelper.pollUiThread(
                () ->
                        mActivityTestRule
                                        .getActivity()
                                        .getBrowserControlsManager()
                                        .getBottomControlOffset()
                                == 0);
        waitForView(withId(R.id.toolbar_show_group_dialog_button), displayingAtLeastOption(100));

        // Test opening dialog from strip and from tab switcher.
        openDialogFromStripAndVerify(cta, 1, null);
        Espresso.pressBack();

        // Tab switcher is created, and a fake signal to hide dialog is sent. This line would
        // crash if the fake signal is not properly handled. See crbug.com/40700683.
        enterTabSwitcher(cta);
        onView(
                        allOf(
                                isDescendantOfA(
                                        withId(
                                                getTabSwitcherAncestorId(
                                                        mActivityTestRule.getActivity()))),
                                withId(R.id.tab_list_recycler_view)))
                .perform(RecyclerViewActions.actionOnItemAtPosition(0, click()));
        CriteriaHelper.pollUiThread(() -> isDialogFullyVisible(mActivityTestRule.getActivity()));
        verifyShowingDialog(cta, 1, null);
    }

    @Test
    @MediumTest
    public void testCreateTabInDialog() {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        createTabs(cta, false, 2);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 2);

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        // Open dialog from tab switcher and verify dialog is showing correct content.
        openDialogFromTabSwitcherAndVerify(cta, 2, null);

        // Create a tab by tapping "+" on the dialog.
        onView(
                        allOf(
                                withId(R.id.toolbar_new_tab_button),
                                isDescendantOfA(withId(R.id.tab_grid_dialog_toolbar_container))))
                .perform(click());
        waitForDialogHidingAnimation(cta);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 3, null);

        // Enter first tab page.
        clickFirstTabInDialog(cta);
        waitForDialogHidingAnimation(cta);

        if (isPhone()) {
            // Open dialog from tab strip and verify dialog is showing correct content.
            openDialogFromStripAndVerify(cta, 3, null);

            // Create a tab by tapping "+" on the dialog.
            onView(
                            allOf(
                                    withId(R.id.toolbar_new_tab_button),
                                    isDescendantOfA(
                                            withId(R.id.tab_grid_dialog_toolbar_container))))
                    .perform(click());
            waitForDialogHidingAnimation(cta);
            LayoutTestUtils.waitForBrowsingLayout(cta);

            openDialogFromStripAndVerify(cta, 4, null);
        }
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @RequiresRestart("Group creation modal dialog is sometimes persistent when dismissing")
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testRenderDialog_TwoRows_Portrait(boolean nightModeEnabled) throws Exception {
        final ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        mPage =
                Journeys.prepareTabsWithThumbnails(
                        mPage, 3, 0, "about:blank", WebPageStation::newBuilder);
        enterTabSwitcher(cta);
        verifyTabSwitcherCardCount(cta, 3);
        waitForThumbnailsToFetch(getRecyclerView(cta));
        verifyAllTabsHaveThumbnail(cta.getCurrentTabModel());

        // Create a tab group.
        mergeAllNormalTabsToAGroup(cta);
        verifyTabSwitcherCardCount(cta, 1);
        openDialogFromTabSwitcherAndVerify(cta, 3, null);

        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        waitForThumbnailsToFetch(
                (RecyclerView) dialogView.findViewById(R.id.tab_list_recycler_view));
        mRenderTestRule.render(dialogView, "3_tabs_portrait_2_row_toolbar_share_button");

        // Open and close the share flow; the dialog should stay open.
        onView(allOf(isDescendantOfA(withId(R.id.dialog_parent_view)), withId(R.id.share_button)))
                .perform(click());
        waitForView(withText(R.string.collaboration_signin_bottom_sheet_description));
        Espresso.pressBack();
        waitForView(withId(R.id.share_button), isDescendantOfA(withId(R.id.dialog_parent_view)));
    }

    /**
     * Regression test for crbug.com/354745444, which crashed on an assert the second time an
     * incognito tab group was opened in the dialog.
     *
     * <p>Closing the last incognito tab makes the incognito tab switcher go away while the dialog
     * is still animating out. The dialog's binding token wasn't reset in that case, so opening the
     * dialog for the next incognito group failed. Animations are enabled so the hide animation is
     * still running when the tab switcher goes away.
     */
    @Test
    @MediumTest
    @EnableAnimations
    public void testCreateIncognitoGroupAndCloseAllTabsInDialogTwice_Bug354745444() {
        // The first round leaves the dialog torn down mid-animation.
        CtaPageStation page = createIncognitoGroupAndCloseAllTabsInDialog(mPage);
        // The second round opens the dialog again; it crashed here before the fix.
        createIncognitoGroupAndCloseAllTabsInDialog(page);
    }

    /**
     * Opens two incognito tabs, groups them, and closes both from the tab group dialog.
     *
     * @param regularPage The regular tab page to open the incognito tabs from.
     * @return The regular tab page that is showing afterwards.
     */
    private CtaPageStation createIncognitoGroupAndCloseAllTabsInDialog(CtaPageStation regularPage) {
        // On large screens, incognito tabs open in a new incognito window instead of in the
        // current window. This decides what happens after the last incognito tab is closed.
        boolean incognitoInNewWindow = IncognitoUtils.shouldOpenIncognitoAsWindow();

        // Open two incognito tabs (in the incognito window, if there is one) and group them from
        // the incognito tab switcher.
        String url = mActivityTestRule.getTestServer().getURL(TEST_PAGE);
        WebPageStation incognitoPage =
                Journeys.createIncognitoTabsWithWebPages(regularPage, List.of(url, url));
        IncognitoTabSwitcherStation tabSwitcher = incognitoPage.openIncognitoTabSwitcher();

        // Click the group card to open the tab group dialog.
        Journeys.mergeAllTabsToNewGroup(tabSwitcher).clickCard();

        // Close the first tab. One incognito tab is left, so the dialog stays open.
        closeFirstTabInDialog();

        // Close the last incognito tab from the dialog.
        if (incognitoInNewWindow) {
            // Closing the last tab of the incognito window closes the window, which destroys the
            // dialog with it. The regular window and its page are left as they were.
            tabSwitcher.runTo(TabUiTestHelper::closeFirstTabInDialog).reachLastStop();
            return regularPage;
        } else {
            // Closing the last incognito tab makes the tab switcher switch itself to the regular
            // tabs while the dialog is animating out, as in the original bug. Then press back to
            // return to the regular page for the next round.
            return tabSwitcher
                    .runTo(TabUiTestHelper::closeFirstTabInDialog)
                    .arriveAt(new RegularTabSwitcherStation())
                    .leaveHubToPreviousTabViaBack(WebPageStation.newBuilder());
        }
    }

    private void openDialogFromTabSwitcherAndVerify(
            ChromeTabbedActivity cta, int tabCount, String customizedTitle) {
        waitForTabSwitcherLayout(cta);
        clickFirstCardFromTabSwitcher(cta);
        CriteriaHelper.pollUiThread(
                () -> isDialogFullyVisible(cta),
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        verifyShowingDialog(cta, tabCount, customizedTitle);
    }

    private void rotateToLandscapeAndWaitForLayout(ChromeTabbedActivity cta) {
        ActivityTestUtils.rotateActivityToOrientation(cta, Configuration.ORIENTATION_LANDSCAPE);
        CriteriaHelper.pollUiThread(
                () -> {
                    View decorView = cta.getWindow().getDecorView();
                    Criteria.checkThat(
                            cta.getResources().getConfiguration().orientation,
                            Matchers.is(Configuration.ORIENTATION_LANDSCAPE));
                    Criteria.checkThat(decorView.hasWindowFocus(), Matchers.is(true));
                    Criteria.checkThat(decorView.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(decorView.getHeight(), Matchers.greaterThan(0));
                    Criteria.checkThat(
                            decorView.getWidth() > decorView.getHeight(), Matchers.is(true));
                    Criteria.checkThat(decorView.isLayoutRequested(), Matchers.is(false));
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        waitForTabSwitcherLayout(cta);
    }

    private void waitForTabSwitcherLayout(ChromeTabbedActivity cta) {
        CriteriaHelper.pollUiThread(
                () -> {
                    RecyclerView recyclerView = getRecyclerView(cta);
                    Criteria.checkThat(recyclerView, notNullValue());
                    Criteria.checkThat(recyclerView.isLaidOut(), Matchers.is(true));
                    Criteria.checkThat(recyclerView.isComputingLayout(), Matchers.is(false));
                    Criteria.checkThat(recyclerView.isLayoutRequested(), Matchers.is(false));
                    Criteria.checkThat(recyclerView.hasPendingAdapterUpdates(), Matchers.is(false));
                    Criteria.checkThat(recyclerView.isAnimating(), Matchers.is(false));
                    if (recyclerView instanceof TabListRecyclerView tabListRecyclerView) {
                        Criteria.checkThat(
                                tabListRecyclerView.isTouchInputBlockedForTesting(),
                                Matchers.is(false));
                    }
                    RecyclerView.ViewHolder holder =
                            recyclerView.findViewHolderForAdapterPosition(0);
                    Criteria.checkThat(holder, notNullValue());
                    Criteria.checkThat(holder.itemView.isAttachedToWindow(), Matchers.is(true));
                    Criteria.checkThat(holder.itemView.isShown(), Matchers.is(true));
                    Criteria.checkThat(holder.itemView.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(holder.itemView.getHeight(), Matchers.greaterThan(0));
                    Criteria.checkThat(holder.itemView.isLaidOut(), Matchers.is(true));
                    Criteria.checkThat(holder.itemView.isLayoutRequested(), Matchers.is(false));
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private void openDialogFromStripAndVerify(
            ChromeTabbedActivity cta, int tabCount, String customizedTitle) {
        showDialogFromStrip(cta);
        CriteriaHelper.pollUiThread(() -> isDialogFullyVisible(cta));
        verifyShowingDialog(cta, tabCount, customizedTitle);
    }

    private void verifyShowingDialog(
            ChromeTabbedActivity cta, int tabCount, String customizedTitle) {
        onView(
                        allOf(
                                withId(R.id.tab_list_recycler_view),
                                withParent(withId(R.id.tab_grid_dialog_recycler_view_container))))
                .check(matches(isDisplayed()))
                .check(TabUiTestHelper.ChildrenCountAssertion.havingTabCount(tabCount));

        CriteriaHelper.pollUiThread(
                () -> {
                    View container = cta.findViewById(R.id.tab_grid_dialog_recycler_view_container);
                    RecyclerView recyclerView = container.findViewById(R.id.tab_list_recycler_view);
                    Criteria.checkThat(recyclerView.isAnimating(), Matchers.is(false));
                });

        // Check contents within dialog.
        onView(allOf(isDescendantOfA(withId(R.id.main_content)), withId(R.id.title)))
                .check(
                        (v, noMatchException) -> {
                            if (noMatchException != null) throw noMatchException;

                            Assert.assertTrue(v instanceof EditText);
                            EditText titleText = (EditText) v;
                            Resources res = cta.getResources();
                            int resId = bottom_tab_grid_title_placeholder;
                            String title =
                                    customizedTitle == null
                                            ? res.getQuantityString(resId, tabCount, tabCount)
                                            : customizedTitle;
                            Assert.assertEquals(title, titleText.getText().toString());
                            assertFalse(v.isFocused());
                        });

        // Check views used for animations are not visible.
        onView(allOf(withParent(withId(R.id.dialog_parent_view)), withId(R.id.dialog_frame)))
                .check((v, e) -> assertEquals(0f, v.getAlpha(), 0.0));
        onView(
                        allOf(
                                isDescendantOfA(withId(R.id.dialog_parent_view)),
                                withId(R.id.dialog_animation_card_view)))
                .check((v, e) -> assertEquals(0f, v.getAlpha(), 0.0));

        // For devices with version higher or equal to O_MR1 and use light color navigation bar,
        // make sure that the color of navigation bar is changed by dialog scrim.
        // Skip if Chrome is drawing edge to edge as navigation bar will stay transparent.
        Resources resources = cta.getResources();
        if (!resources.getBoolean(R.bool.window_light_navigation_bar)
                || isTablet(cta)
                || cta.getTabModelSelectorSupplier().get().isIncognitoBrandedModelSelected()) {
            return;
        }

        if ((cta.getEdgeToEdgeSupplier().get() != null
                        && cta.getEdgeToEdgeSupplier().get().isDrawingToEdge())
                || EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled()) {
            assertEquals(
                    "Expected navigation bar color to be transparent",
                    Color.TRANSPARENT,
                    cta.getWindow().getNavigationBarColor());
        } else {
            @ColorInt int scrimDefaultColor = cta.getColor(R.color.default_scrim_color);
            @ColorInt int navigationBarColor = SemanticColorUtils.getBottomSystemNavColor(cta);
            @ColorInt
            int navigationBarColorWithScrimOverlay =
                    ColorUtils.overlayColor(navigationBarColor, scrimDefaultColor);
            assertEquals(
                    "Expected navigation bar color to include scrim overlay color",
                    navigationBarColorWithScrimOverlay,
                    cta.getWindow().getNavigationBarColor());
            assertNotEquals(
                    "Expected the scrim overlay color to cause the navigation bar color to change",
                    navigationBarColor,
                    navigationBarColorWithScrimOverlay);
        }
    }

    private boolean isPhone() {
        return !isTablet(mActivityTestRule.getActivity());
    }

    private boolean isDialogFullyVisible(ChromeTabbedActivity cta) {
        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        View dialogContainerView = cta.findViewById(R.id.dialog_container_view);
        if (dialogView == null || dialogContainerView == null) return false;
        return dialogView.getVisibility() == View.VISIBLE && dialogContainerView.getAlpha() == 1f;
    }

    private boolean isDialogHidden(ChromeTabbedActivity cta) {
        View dialogView = cta.findViewById(R.id.dialog_parent_view);
        return dialogView == null || dialogView.getVisibility() == View.GONE;
    }

    private void showDialogFromStrip(ChromeTabbedActivity cta) {
        assertFalse(cta.getLayoutManager().isLayoutVisible(LayoutType.HUB));
        waitForView(
                allOf(
                        withId(R.id.tab_list_recycler_view),
                        isDescendantOfA(withId(R.id.tab_group_ui_container))),
                displayingAtLeastOption(100));
        waitForView(
                        withId(R.id.toolbar_show_group_dialog_button),
                        isDescendantOfA(withId(R.id.tab_group_ui_container)))
                .click();
    }

    private static ViewAction relaxedClick() {
        final ViewAction clickAction = click();
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return isDisplayingAtLeast(51);
            }

            @Override
            public String getDescription() {
                return clickAction.getDescription();
            }

            @Override
            public void perform(UiController uiController, View view) {
                clickAction.perform(uiController, view);
            }
        };
    }

    private void verifyTabGroupDialogUi(ChromeTabbedActivity cta) {

        // Verify the menu button exists.
        onView(withId(R.id.toolbar_menu_button)).check(matches(isDisplayed()));

        // Verify the color icon exists.
        onView(withId(R.id.tab_group_color_icon)).check(matches(isDisplayed()));

        // Try to grab focus of the title text field by clicking on it.
        onView(allOf(isDescendantOfA(withId(R.id.main_content)), withId(R.id.title)))
                .perform(click());
        onView(allOf(isDescendantOfA(withId(R.id.main_content)), withId(R.id.title)))
                .check(
                        (v, noMatchException) -> {
                            if (noMatchException != null) throw noMatchException;

                            // Verify if we can grab focus on the editText or not.
                            assertTrue(v.isFocused());
                        });
        // Verify the soft keyboard shows, unless a hardware keyboard is used instead.
        noopTo().waitFor(new SoftKeyboardCondition(() -> cta, /* expectShowing= */ true));
    }

    private void openDialogToolbarMenuAndVerify(ChromeTabbedActivity cta) {
        onView(withId(R.id.toolbar_menu_button)).perform(relaxedClick());
        onView(withId(R.id.tab_group_action_menu_list))
                .inRoot(withDecorView(not(cta.getWindow().getDecorView())))
                .check(
                        (v, noMatchException) -> {
                            if (noMatchException != null) throw noMatchException;
                            Assert.assertTrue(v instanceof ListView);
                            ListView listView = (ListView) v;
                            verifyTabGridDialogToolbarMenuItem(
                                    listView, 0, cta.getString(R.string.menu_select_tabs));
                            verifyTabGridDialogToolbarMenuItem(
                                    listView,
                                    1,
                                    cta.getString(
                                            R.string.tab_grid_dialog_toolbar_edit_group_name));
                            verifyTabGridDialogToolbarMenuItem(
                                    listView,
                                    2,
                                    cta.getString(
                                            R.string.tab_grid_dialog_toolbar_edit_group_color));
                            verifyTabGridDialogToolbarMenuItem(
                                    listView,
                                    3,
                                    cta.getString(R.string.tab_grid_dialog_toolbar_close_group));
                            int itemCount = 4;
                            boolean shouldShowDelete = isTabGroupSyncEnabled(cta);
                            if (shouldShowDelete) {
                                verifyTabGridDialogToolbarMenuItem(
                                        listView,
                                        4,
                                        cta.getString(
                                                R.string.tab_grid_dialog_toolbar_delete_group));
                                itemCount++;
                            }
                            assertEquals(itemCount, listView.getCount());
                        });
    }

    private boolean isTabGroupSyncEnabled(ChromeTabbedActivity cta) {
        Profile profile = cta.getTabModelSelectorSupplier().get().getCurrentModel().getProfile();
        if (profile.isOffTheRecord()) return false;
        return TabGroupSyncFeatures.isTabGroupSyncEnabled(profile);
    }

    private void verifyTabGridDialogToolbarMenuItem(ListView listView, int index, String text) {
        View menuItemView = listView.getChildAt(index);
        TextView menuItemText = menuItemView.findViewById(R.id.menu_item_text);
        assertEquals(text, menuItemText.getText());
    }

    private void selectTabGridDialogToolbarMenuItem(ChromeTabbedActivity cta, String buttonText) {
        onView(withText(buttonText))
                .inRoot(withDecorView(not(cta.getWindow().getDecorView())))
                .perform(click());
    }

    private void waitForDialogHidingAnimation(ChromeTabbedActivity cta) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(isDialogHidden(cta), Matchers.is(true));
                });
    }

    private void waitForDialogHidingAnimationInTabSwitcher(ChromeTabbedActivity cta) {
        waitForDialogHidingAnimation(cta);
        // Animation source card becomes alpha = 0f when dialog is showing and animates back to 1f
        // when dialog hides. Make sure the source card has restored its alpha change.
        CriteriaHelper.pollUiThread(
                () -> {
                    RecyclerView recyclerView = getRecyclerView(cta);
                    if (recyclerView == null) return false;
                    RecyclerView.Adapter<?> adapter = recyclerView.getAdapter();
                    if (adapter == null) return false;
                    int itemCount = adapter.getItemCount();
                    if (itemCount > 0 && recyclerView.getChildCount() == 0) return false;
                    for (int i = 0; i < itemCount; i++) {
                        RecyclerView.ViewHolder viewHolder =
                                recyclerView.findViewHolderForAdapterPosition(i);
                        if (viewHolder == null) continue;
                        if (viewHolder.itemView.getAlpha() != 1f) return false;
                    }
                    return true;
                });
    }

    private void openSelectionEditorAndVerify(ChromeTabbedActivity cta, int count) {
        // Open tab selection editor by selecting the select tabs item in tab grid dialog menu.
        onView(withId(R.id.toolbar_menu_button)).perform(relaxedClick());
        onView(withText(cta.getString(R.string.menu_select_tabs)))
                .inRoot(withDecorView(not(cta.getWindow().getDecorView())))
                .perform(click());

        mSelectionEditorRobot
                .resultRobot
                .verifyTabListEditorIsVisible()
                .verifyToolbarSelectionTextWithResourceId(
                        R.string.tab_selection_editor_toolbar_select_items)
                .verifyAdapterHasItemCount(count);
    }

    private void dismissAllModalDialogs() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModalDialogManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN);
                });
    }

    private void resizeRootViewAndWait(View rootView, int targetHeight) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ViewGroup.LayoutParams params = rootView.getLayoutParams();
                    params.height = targetHeight;
                    rootView.setLayoutParams(params);
                });
        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(rootView.getHeight(), Matchers.is(targetHeight)));
    }

    private void checkPosition(ChromeTabbedActivity cta, boolean isDialog, boolean isPortrait) {
        // If isDialog is true, we are checking the position of TabGridDialog; otherwise we are
        // checking the position of TabListEditor.
        int contentViewId = isDialog ? R.id.dialog_container_view : R.id.selectable_list;
        int minMargin =
                cta.getResources().getDimensionPixelSize(R.dimen.tab_grid_dialog_min_margin);
        int maxMargin =
                cta.getResources().getDimensionPixelSize(R.dimen.tab_grid_dialog_max_margin);
        CriteriaHelper.pollUiThread(
                () -> {
                    View parentView = cta.getCompositorViewHolderForTesting();
                    Criteria.checkThat(parentView, Matchers.notNullValue());
                    Criteria.checkThat(parentView.isLayoutRequested(), Matchers.is(false));
                    View v = cta.findViewById(contentViewId);
                    Criteria.checkThat(v, Matchers.notNullValue());
                    Criteria.checkThat(v.isLayoutRequested(), Matchers.is(false));
                    if (!isDialog) {
                        View dialogContainer = cta.findViewById(R.id.dialog_container_view);
                        Criteria.checkThat(dialogContainer, Matchers.notNullValue());
                        Criteria.checkThat(dialogContainer.isLayoutRequested(), Matchers.is(false));
                    }
                    int[] parentLoc = new int[2];
                    int[] location = new int[2];
                    parentView.getLocationOnScreen(parentLoc);
                    v.getLocationOnScreen(location);
                    int side = location[0] - parentLoc[0];
                    int top = location[1] - parentLoc[1];
                    // Check the position.
                    if (isPortrait) {
                        int expectedTopMargin =
                                MathUtils.clamp(
                                        Math.round(parentView.getHeight() * 0.1f),
                                        minMargin,
                                        maxMargin);
                        Criteria.checkThat(side, Matchers.is(minMargin));
                        Criteria.checkThat(top, Matchers.is(expectedTopMargin));
                    } else {
                        int expectedSideMargin =
                                MathUtils.clamp(
                                        Math.round(parentView.getWidth() * 0.1f),
                                        minMargin,
                                        maxMargin);
                        Criteria.checkThat(side, Matchers.is(expectedSideMargin));
                        Criteria.checkThat(top, Matchers.is(minMargin));
                    }
                    // Check the size.
                    Criteria.checkThat(
                            v.getHeight(), Matchers.is(parentView.getHeight() - 2 * top));
                    Criteria.checkThat(v.getWidth(), Matchers.is(parentView.getWidth() - 2 * side));
                });
    }

    private void editDialogTitle(ChromeTabbedActivity cta, String title) {
        clickTitleTextToFocus(cta);
        verifyTitleTextFocus(cta, true);
        onView(allOf(isDescendantOfA(withId(R.id.main_content)), withId(R.id.title)))
                .check(
                        (v, e) -> {
                            // Verify all texts in the field are selected.
                            EditText titleView = (EditText) v;
                            assertEquals(
                                    titleView.getText().length(),
                                    titleView.getSelectionEnd() - titleView.getSelectionStart());
                        })
                .perform(replaceText(title));
        // On desktop, Done does nothing without a soft keyboard; the title is saved when the
        // dialog closes.
        if (DeviceInfo.isDesktop()) return;
        onView(allOf(isDescendantOfA(withId(R.id.main_content)), withId(R.id.title)))
                .perform(pressImeActionButton());
        verifyTitleTextFocus(cta, false);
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

    private void clickScrimToExitDialog(ChromeTabbedActivity cta) {
        CriteriaHelper.pollUiThread(() -> isDialogFullyVisible(cta));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    @Nullable View scrimView;
                    if (isTablet(cta)) {
                        TabGridDialogView dialogView = cta.findViewById(R.id.dialog_parent_view);
                        scrimView = dialogView.getScrimViewForTesting();
                    } else {
                        scrimView =
                                cta.getRootUiCoordinatorForTesting()
                                        .getScrimManager()
                                        .getViewForTesting();
                    }
                    assertNotNull(scrimView);
                    scrimView.performClick();
                });
    }

    private boolean isTablet(ChromeTabbedActivity cta) {
        return DeviceFormFactor.isNonMultiDisplayContextOnTablet(cta);
    }

    private void verifyBackgroundViewAccessibilityImportanceInSwitcher(
            ChromeTabbedActivity cta, boolean isDialogFullyVisible) {
        View toolbarAndPaneContainer =
                (View) cta.findViewById(R.id.hub_pane_host_container).getParent();
        assertEquals(
                isDialogFullyVisible,
                IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        == toolbarAndPaneContainer.getImportantForAccessibility());
    }

    private void verifyBackgroundViewAccessibilityImportance(
            ChromeTabbedActivity cta, boolean isDialogFullyVisible) {
        View controlContainer = cta.findViewById(R.id.control_container);
        assertEquals(
                isDialogFullyVisible,
                IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        == controlContainer.getImportantForAccessibility());
        View compositorViewHolder = cta.getCompositorViewHolderForTesting();
        assertEquals(
                isDialogFullyVisible,
                IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        == compositorViewHolder.getImportantForAccessibility());
        View bottomContainer = cta.findViewById(R.id.bottom_container);
        assertEquals(
                isDialogFullyVisible,
                IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        == bottomContainer.getImportantForAccessibility());
        if (isPhone()) {
            View bottomControls = cta.findViewById(R.id.tab_group_ui_container);
            assertEquals(
                    isDialogFullyVisible,
                    IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                            == bottomControls.getImportantForAccessibility());
        }
        if (isTablet(cta)) {
            View tabSwitcherViewHolder = cta.findViewById(R.id.tab_switcher_view_holder);
            assertEquals(
                    isDialogFullyVisible,
                    IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                            == tabSwitcherViewHolder.getImportantForAccessibility());
        }
    }

    private void verifyDialogUndoBarAndClick() {
        // Verify that the dialog undo bar is showing and the default undo bar is hidden.
        waitForView(
                withId(R.id.snackbar_button),
                isDescendantOfA(withId(R.id.dialog_snack_bar_container_view)));
        onView(allOf(withId(R.id.snackbar), isDescendantOfA(withId(R.id.bottom_container))))
                .check(doesNotExist());
        onView(
                        allOf(
                                withId(R.id.snackbar_button),
                                isDescendantOfA(withId(R.id.dialog_snack_bar_container_view)),
                                isDisplayed()))
                .perform(click());
    }

    private void verifyGlobalUndoBarAndClick() {
        // Verify that the dialog undo bar is showing and the default undo bar is hidden.
        Matcher<View> expectedAncestor = instanceOf(HubContainerView.class);
        waitForView(withId(R.id.snackbar), isDescendantOfA(expectedAncestor));
        onView(
                        allOf(
                                withId(R.id.snackbar_button),
                                isDescendantOfA(withId(R.id.dialog_snack_bar_container_view))))
                .check(doesNotExist());
        onView(
                        allOf(
                                withId(R.id.snackbar_button),
                                isDescendantOfA(expectedAncestor),
                                isDisplayed()))
                .perform(click());
    }

    private void verifyDialogBackButtonContentDescription(ChromeTabbedActivity cta, String s) {
        assertTrue(isDialogFullyVisible(cta));
        waitForView(
                        withId(R.id.toolbar_back_button),
                        isDescendantOfA(withId(R.id.tab_grid_dialog_toolbar_container)))
                .check((v, e) -> assertEquals(s, v.getContentDescription()));
    }

    private void clickTitleTextToFocus(ChromeTabbedActivity cta) {
        waitForView(isDescendantOfA(withId(R.id.main_content)), withId(R.id.title)).click();
    }

    private void testTitleTextFocus(ChromeTabbedActivity cta) throws ExecutionException {
        // Click the text field to grab focus and click back button to lose focus.
        clickTitleTextToFocus(cta);
        verifyTitleTextFocus(cta, true);
        Espresso.pressBack();
        verifyTitleTextFocus(cta, false);
        verifyShowingDialog(cta, 2, null);

        // Use toolbar menu to grab focus and click back button to lose focus.
        openDialogToolbarMenuAndVerify(cta);
        selectTabGridDialogToolbarMenuItem(cta, "Edit group name");
        verifyTitleTextFocus(cta, true);
        Espresso.pressBack();
        verifyTitleTextFocus(cta, false);
        verifyShowingDialog(cta, 2, null);

        // Click the text field to grab focus and click scrim to lose focus.
        clickTitleTextToFocus(cta);
        verifyTitleTextFocus(cta, true);
        clickScrimToExitDialog(cta);
        waitForDialogHidingAnimation(cta);
        verifyTitleTextFocus(cta, false);
    }

    private void verifyTitleTextFocus(ChromeTabbedActivity cta, boolean shouldFocus) {
        CriteriaHelper.pollUiThread(
                () -> {
                    View toolbarView = cta.findViewById(R.id.tab_group_toolbar);
                    View titleTextView =
                            toolbarView != null ? toolbarView.findViewById(R.id.title) : null;
                    if (isDialogFullyVisible(cta)) {
                        Criteria.checkThat(
                                "Title text view is null", titleTextView, notNullValue());
                    }
                    KeyboardVisibilityDelegate delegate =
                            cta.getWindowAndroid().getKeyboardDelegate();
                    boolean keyboardVisible =
                            delegate.isKeyboardObscuring(cta.getCompositorViewHolderForTesting());
                    boolean isFocused = titleTextView != null && titleTextView.isFocused();
                    Criteria.checkThat(
                            "Title text focus mismatch", isFocused, Matchers.is(shouldFocus));
                    // Desktop assumes a hardware keyboard, so the soft keyboard is never shown.
                    Criteria.checkThat(
                            "Keyboard visibility mismatch",
                            keyboardVisible,
                            Matchers.is(shouldFocus && !DeviceInfo.isDesktop()));
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private @Nullable RecyclerView getRecyclerView(ChromeTabbedActivity cta) {
        ViewGroup group = cta.findViewById(getTabSwitcherAncestorId(cta));
        return group != null ? group.findViewById(R.id.tab_list_recycler_view) : null;
    }

    private void clickThroughConfirmationDialog() {
        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(mModalDialogManager.isShowing(), Matchers.is(true)));
        waitForView(withText("Delete group")).click();
    }
}
