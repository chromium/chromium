// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.CoreMatchers.allOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.content.ComponentCallbacks;
import android.content.res.Configuration;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.activity.BackEventCompat;
import androidx.annotation.Nullable;
import androidx.test.annotation.UiThreadTest;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.back_press.BackPressMetrics.PredictiveGestureNavPhase;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarSceneLayer;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarSceneLayerJni;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.findinpage.FindToolbar;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManagerSupplier;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.toolbar.top.ToolbarPhone;
import org.chromium.chrome.browser.toolbar.top.tab_strip.TabStripTransitionCoordinator;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.MenuUtils;
import org.chromium.chrome.test.util.OmniboxTestUtils;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.net.NetworkChangeNotifier;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.test.util.DeviceRestriction;

/** Tests for toolbar manager behavior. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class ToolbarTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BookmarkBarSceneLayer.Natives mBookmarkBarSceneLayerJniMock;

    private static final String TEST_PAGE = "/chrome/test/data/android/test.html";
    private WebPageStation mPage;
    private ChromeTabbedActivity mActivity;

    @Before
    public void setUp() throws InterruptedException {
        BookmarkBarUtils.setBookmarkBarVisibleForTesting(true);
        BookmarkBarSceneLayerJni.setInstanceForTesting(mBookmarkBarSceneLayerJniMock);

        TabbedRootUiCoordinator.setDisableTopControlsAnimationsForTesting(true);
        mPage = mActivityTestRule.startOnBlankPage();
        mActivity = mActivityTestRule.getActivity();
    }

    @After
    public void tearDown() {
        setAccessibilityEnabled(false);
    }

    private void findInPageFromMenu() {
        MenuUtils.invokeCustomMenuActionSync(
                InstrumentationRegistry.getInstrumentation(), mActivity, R.id.find_in_page_id);

        waitForFindInPageVisibility(true);
    }

    private void waitForFindInPageVisibility(final boolean visible) {
        CriteriaHelper.pollUiThread(
                () -> {
                    FindToolbar findToolbar =
                            (FindToolbar) mActivity.findViewById(R.id.find_toolbar);
                    if (visible) {
                        Criteria.checkThat(findToolbar, Matchers.notNullValue());
                        Criteria.checkThat(findToolbar.isShown(), Matchers.is(true));
                    } else {
                        if (findToolbar == null) return;
                        Criteria.checkThat(findToolbar.isShown(), Matchers.is(false));
                    }
                    Criteria.checkThat(findToolbar.isAnimating(), Matchers.is(false));
                });
    }

    private boolean isErrorPage(final Tab tab) {
        final boolean[] isShowingError = new boolean[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    isShowingError[0] = tab.isShowingErrorPage();
                });
        return isShowingError[0];
    }

    @Test
    @MediumTest
    @UiThreadTest
    @Restriction({DeviceFormFactor.PHONE})
    @DisabledTest
    // TODO(crbug.com/447525636): Re-enable tests.
    public void testControlContainerTopMarginOnPhone() {
        testControlContainerTopMargin(/* expectBookmarkBar= */ false);
    }

    @Test
    @MediumTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testControlContainerTopMarginOnTablet() {
        // Enable the bookmark bar setting for the test.
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mActivity.getProfileProviderSupplier().get().getOriginalProfile(),
                true,
                /* fromKeyboardShortcut= */ false);
        testControlContainerTopMargin(/* expectBookmarkBar= */ true);
    }

    private void testControlContainerTopMargin(boolean expectBookmarkBar) {
        // Verify bookmark bar (in-)existence.
        final @Nullable var bookmarkBar = mActivity.findViewById(R.id.bookmark_bar);
        assertThat(bookmarkBar != null).isEqualTo(expectBookmarkBar);

        // Verify browser controls manager existence.
        final var browserControlsManager =
                BrowserControlsManagerSupplier.getValueOrNullFrom(mActivity.getWindowAndroid());
        assertNotNull(browserControlsManager);

        // Verify control container existence.
        final var toolbarManager = mActivity.getToolbarManager();
        assertNotNull(toolbarManager);
        final var controlContainer =
                (ToolbarControlContainer) toolbarManager.getContainerViewForTesting();
        assertNotNull(controlContainer);

        // Verify control container top margin.
        final int bookmarkBarHeight = bookmarkBar != null ? bookmarkBar.getHeight() : 0;
        final int controlContainerHeight = controlContainer.getHeight();
        final int hairlineHeight = controlContainer.getToolbarHairlineHeight();
        final int topControlsHeight = browserControlsManager.getTopControlsHeight();
        assertEquals(
                "Verify control container top margin.",
                topControlsHeight - (controlContainerHeight - hairlineHeight) - bookmarkBarHeight,
                ((MarginLayoutParams) controlContainer.getLayoutParams()).topMargin);
    }

    @Test
    @MediumTest
    public void testOmniboxScrim() {
        ToolbarManager toolbarManager = mActivity.getToolbarManager();
        ScrimManager scrimManager = mActivity.getRootUiCoordinatorForTesting().getScrimManager();
        scrimManager.disableAnimationForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(false);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);

        assertNull("The scrim should be null.", scrimManager.getViewForTesting());
        assertFalse(
                "All tabs should not currently be obscured.",
                mActivity.getTabObscuringHandler().isTabContentObscured());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        toolbarManager.beginFuseboxInput(
                                new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP)));

        assertNotNull("The scrim should not be null.", scrimManager.getViewForTesting());
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Criteria.checkThat(
                            "All tabs should currently be obscured.",
                            mActivity.getTabObscuringHandler().isTabContentObscured(),
                            Matchers.is(true));
                });

        ThreadUtils.runOnUiThreadBlocking(toolbarManager::endFuseboxInput);
        assertNull("The scrim should be null.", scrimManager.getViewForTesting());
        assertFalse(
                "All tabs should not currently be obscured.",
                mActivity.getTabObscuringHandler().isTabContentObscured());
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/40190191")
    public void testNtpNavigatesToErrorPageOnDisconnectedNetwork() {
        EmbeddedTestServer testServer =
                EmbeddedTestServer.createAndStartServer(
                        ApplicationProvider.getApplicationContext());
        String testUrl = testServer.getURL(TEST_PAGE);

        Tab tab = mActivityTestRule.getActivityTab();

        // Load new tab page.
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        assertEquals(getOriginalNativeNtpUrl(), ChromeTabUtils.getUrlStringOnUiThread(tab));
        assertFalse(isErrorPage(tab));

        // Stop the server and also disconnect the network.
        testServer.stopAndDestroyServer();
        ThreadUtils.runOnUiThreadBlocking(
                () -> NetworkChangeNotifier.forceConnectivityState(false));

        mActivityTestRule.loadUrl(testUrl);
        assertEquals(testUrl, ChromeTabUtils.getUrlStringOnUiThread(tab));
        assertTrue(isErrorPage(tab));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @Feature({"Omnibox"})
    public void testFindInPageDismissedOnOmniboxFocus() {
        OmniboxTestUtils omnibox = new OmniboxTestUtils(mActivity);
        omnibox.clearFocus();
        findInPageFromMenu();
        omnibox.requestFocus();
        waitForFindInPageVisibility(false);
        omnibox.clearFocus();
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @DisabledTest(message = "crbug.com/507245181")
    public void testNtpOmniboxFocusAndUnfocusWithHardwareKeyboardConnected() {
        // Simulate availability of a hardware keyboard.
        mActivity.getResources().getConfiguration().keyboard = Configuration.KEYBOARD_QWERTY;

        // If soft keyboard is requested while hardware keyboard is connected - do not prefocus the
        // Omnibox, as it will automatically call up software keyboard.
        boolean wantPrefocus = !KeyboardUtils.shouldShowImeWithHardwareKeyboard(mActivity);

        // Open a new tab.
        mPage.openNewTabFast();
        // Verify that the omnibox is focused when the NTP is loaded.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivity
                                    .getToolbarManager()
                                    .getLocationBar()
                                    .getOmniboxStub()
                                    .isUrlBarFocused(),
                            Matchers.is(wantPrefocus));
                });

        // Navigate away from the NTP.
        mActivityTestRule.loadUrl(UrlConstants.GOOGLE_URL);
        // Verify that the omnibox is unfocused on exit from the NTP.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivity
                                    .getToolbarManager()
                                    .getLocationBar()
                                    .getOmniboxStub()
                                    .isUrlBarFocused(),
                            Matchers.is(false));
                });
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @DisabledTest(message = "crbug.com/522971839")
    public void testMaybeShowUrlBarFocusIfHardwareKeyboardAvailable_newTabFromTabSwitcher() {
        // Simulate availability of a hardware keyboard.
        mActivity.getResources().getConfiguration().keyboard = Configuration.KEYBOARD_QWERTY;

        // If soft keyboard is requested while hardware keyboard is connected - do not prefocus the
        // Omnibox, as it will automatically call up software keyboard.
        boolean wantPrefocus = !KeyboardUtils.shouldShowImeWithHardwareKeyboard(mActivity);

        // Open a new tab from the tab switcher.
        mPage.openRegularTabSwitcher().openNewTab();

        // Verify that the omnibox is in the correct focus state when the NTP is loaded.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivity
                                    .getToolbarManager()
                                    .getLocationBar()
                                    .getOmniboxStub()
                                    .isUrlBarFocused(),
                            Matchers.is(wantPrefocus));
                });
    }

    @Test
    @MediumTest
    // Desktop windows hide the tab strip via fade transitions (covered by
    // AppHeaderCoordinatorBrowserTest) rather than collapsing strip height.
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    public void testToggleTabStripVisibility() {
        int tabStripHeightResource =
                mActivity.getResources().getDimensionPixelSize(R.dimen.tab_strip_height);
        int toolbarLayoutHeight =
                mActivity.getResources().getDimensionPixelSize(R.dimen.toolbar_height_no_shadow)
                        + mActivity
                                .getResources()
                                .getDimensionPixelSize(R.dimen.toolbar_hairline_height);
        checkTabStripHeightOnUiThread(tabStripHeightResource);
        ComponentCallbacks tabStripCallback =
                mActivity.getToolbarManager().getTabStripTransitionCoordinator();
        assertNotNull("Tab strip transition callback is null.", tabStripCallback);

        // Set the screen width bucket and trigger an configuration change to force toggle tab strip
        // visibility. This is an test only strategy, as we don't want to actually change the
        // configuration which might result in an activity restart.
        TabStripTransitionCoordinator.setHeightTransitionThresholdForTesting(10000);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabStripCallback.onConfigurationChanged(
                                mActivity.getResources().getConfiguration()));
        checkTabStripHeightOnUiThread(0);
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mActivity
                                        .getToolbarManager()
                                        .getContainerViewForTesting()
                                        .getHeight(),
                                Matchers.equalTo(toolbarLayoutHeight)));
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mActivity
                                        .getToolbarManager()
                                        .getStatusBarColorController()
                                        .getStatusBarColorWithoutStatusIndicator(),
                                Matchers.equalTo(mActivity.getToolbarManager().getPrimaryColor())));

        TabStripTransitionCoordinator.setHeightTransitionThresholdForTesting(1);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabStripCallback.onConfigurationChanged(
                                mActivity.getResources().getConfiguration()));
        checkTabStripHeightOnUiThread(tabStripHeightResource);
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mActivity
                                        .getToolbarManager()
                                        .getContainerViewForTesting()
                                        .getHeight(),
                                Matchers.equalTo(toolbarLayoutHeight + tabStripHeightResource)));
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mActivity
                                        .getToolbarManager()
                                        .getStatusBarColorController()
                                        .getStatusBarColorWithoutStatusIndicator(),
                                Matchers.equalTo(
                                        TabUiThemeUtil.getTabStripBackgroundColor(
                                                mActivity, /* isIncognito= */ false))));
    }

    private void checkTabStripHeightOnUiThread(int tabStripHeight) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivity.getToolbarManager(), Matchers.notNullValue());
                    Criteria.checkThat(
                            "Tab strip height is different",
                            mActivity.getToolbarManager().getTabStripHeightSupplier().get(),
                            Matchers.equalTo(tabStripHeight));
                });
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_TopControls() throws Exception {
        setAccessibilityEnabled(true);

        mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);

        final ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
        final View incognitoNtpView = mActivityTestRule.getActivityTab().getView();

        setControlsPosition(ControlsPosition.TOP);
        verifyTopControlsAccessibilityOrder(toolbarPhone, incognitoNtpView);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_BottomControls() throws Exception {
        setAccessibilityEnabled(true);

        mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);

        final ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
        final View incognitoNtpView = mActivityTestRule.getActivityTab().getView();

        setControlsPosition(ControlsPosition.BOTTOM);
        verifyBottomControlsAccessibilityOrder(toolbarPhone, incognitoNtpView);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testRegularNtpAccessibilityOrder_NoEffect() throws Exception {
        setAccessibilityEnabled(true);

        mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), false);

        final ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
        final View regularNtpView = mActivityTestRule.getActivityTab().getView();

        setControlsPosition(ControlsPosition.BOTTOM);
        verifyAccessibilityOrderIsReset(toolbarPhone, regularNtpView);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_OnNavigating() throws Exception {
        setAccessibilityEnabled(true);

        mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);

        final Tab incognitoNtpTab = mActivityTestRule.getActivityTab();
        ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();

        mActivityTestRule.loadUrl("about:blank");

        // Verify accessibility order is reset after navigating.
        verifyAccessibilityOrderIsReset(toolbarPhone, null);

        setControlsPosition(ControlsPosition.BOTTOM);

        ThreadUtils.runOnUiThreadBlocking(mActivity::onBackPressed);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivityTestRule.getActivityTab(), Matchers.is(incognitoNtpTab));
                });

        IncognitoNewTabPageStation incognitoNtp =
                IncognitoNewTabPageStation.newBuilder()
                        .withTabAlreadySelected(incognitoNtpTab)
                        .build();
        Outcome.hopOnAt(mActivity, incognitoNtp)
                .withoutDefaultChild(incognitoNtp.getDefaultToolbar())
                .await();

        verifyBottomControlsAccessibilityOrder(toolbarPhone, incognitoNtpTab.getView());
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_OnIncognitoTabsSwitch() throws Exception {
        setAccessibilityEnabled(true);

        final Tab incognitoNtpTab =
                mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);
        // Open the second incognito tab that will be active on load
        mActivityTestRule.loadUrlInNewTab("about:blank", true);

        setControlsPosition(ControlsPosition.BOTTOM);

        // Switch to the first tab
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel incognitoModel = mActivity.getTabModelSelector().getModel(true);
                    incognitoModel.setIndex(
                            incognitoModel.indexOf(incognitoNtpTab), TabSelectionType.FROM_USER);
                });
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivityTestRule.getActivityTab(), Matchers.is(incognitoNtpTab));
                });
        IncognitoNewTabPageStation incognitoNtp =
                IncognitoNewTabPageStation.newBuilder()
                        .withTabAlreadySelected(incognitoNtpTab)
                        .build();
        Outcome.hopOnAt(mActivity, incognitoNtp)
                .withoutDefaultChild(incognitoNtp.getDefaultToolbar())
                .await();

        ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
        View ntpView = incognitoNtpTab.getView();
        verifyBottomControlsAccessibilityOrder(toolbarPhone, ntpView);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_OnEnterAndExitTabSwitcher() throws Exception {
        setAccessibilityEnabled(true);

        // 1. Load an incognito NTP.
        final Tab incognitoNtpTab =
                mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);

        // 2. Change toolbar position to bottom to verify order is handled correctly.
        setControlsPosition(ControlsPosition.BOTTOM);

        // 3. Verify accessibility order is correct for bottom controls.
        ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
        View ntpView = incognitoNtpTab.getView();
        verifyBottomControlsAccessibilityOrder(toolbarPhone, ntpView);

        // 4. Enter the tab switcher.
        LayoutTestUtils.startShowingAndWaitForLayout(
                mActivity.getLayoutManager(), LayoutType.HUB, false);

        // 5. Verify accessibility order is reset upon entering tab switcher.
        verifyAccessibilityOrderIsReset(toolbarPhone, null);

        // 6. Exit the tab switcher.
        LayoutTestUtils.startShowingAndWaitForLayout(
                mActivity.getLayoutManager(), LayoutType.BROWSING, false);
        IncognitoNewTabPageStation incognitoNtp =
                IncognitoNewTabPageStation.newBuilder()
                        .withTabAlreadySelected(incognitoNtpTab)
                        .build();
        Outcome.hopOnAt(mActivity, incognitoNtp)
                .withoutDefaultChild(incognitoNtp.getDefaultToolbar())
                .await();

        // 7. Verify accessibility order is restored.
        verifyBottomControlsAccessibilityOrder(toolbarPhone, incognitoNtpTab.getView());
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_ResetOnOpenRegularTab() throws Exception {
        setAccessibilityEnabled(true);

        final Tab incognitoNtpTab =
                mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);

        setControlsPosition(ControlsPosition.BOTTOM);

        ToolbarPhone toolbarPhone =
                (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
        View ntpView = incognitoNtpTab.getView();
        verifyBottomControlsAccessibilityOrder(toolbarPhone, ntpView);

        mActivityTestRule.loadUrlInNewTab("about:blank", false);

        verifyAccessibilityOrderIsReset(toolbarPhone, null);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    public void testIncognitoNtpAccessibilityOrder_OnMultipleControlsPositionChanges()
            throws Exception {
        setAccessibilityEnabled(true);

        final Tab incognitoNtpTab =
                mActivityTestRule.loadUrlInNewTab(getOriginalNativeNtpUrl(), true);

        final BrowserControlsManager browserControlsManager =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                BrowserControlsManagerSupplier.getValueOrNullFrom(
                                        mActivity.getWindowAndroid()));
        assertNotNull(browserControlsManager);

        // Switch controls position (from top to bottom in loop) multiple times to ensure the
        // accessibility order is correctly updated on each change.
        for (int i = 0; i < 3; i++) {
            setControlsPosition(ControlsPosition.BOTTOM);
            ToolbarPhone toolbarPhone =
                    (ToolbarPhone) mActivity.getToolbarManager().getToolbarLayoutForTesting();
            View ntpView = incognitoNtpTab.getView();
            verifyBottomControlsAccessibilityOrder(toolbarPhone, ntpView);

            setControlsPosition(ControlsPosition.TOP);
            verifyTopControlsAccessibilityOrder(toolbarPhone, ntpView);
        }
    }

    @Test
    @LargeTest
    @EnableFeatures(
            ChromeFeatureList.HOME_BUTTON_REMOVAL
                    + ":set_default_to_false_on_homepage_on_desktop/false")
    @ImportantFormFactors(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testHomeButton_loadsNtpOnSameTab() {
        WebPageStation webPage = mPage;
        webPage.getToolbar().homeButtonElement.checkPresent();

        RegularNewTabPageStation ntp =
                webPage.getToolbar()
                        .homeButtonElement
                        .clickTo()
                        .arriveAt(RegularNewTabPageStation.newBuilder().initFrom(webPage).build());
        ntp.getToolbar().homeButtonElement.checkPresent();

        WebPageStation incognitoWebPage = ntp.openNewIncognitoTabOrWindowFast().loadAboutBlank();
        incognitoWebPage.getToolbar().homeButtonElement.checkPresent();

        IncognitoNewTabPageStation incognitoNtp =
                incognitoWebPage
                        .getToolbar()
                        .homeButtonElement
                        .clickTo()
                        .arriveAt(
                                IncognitoNewTabPageStation.newBuilder()
                                        .initFrom(incognitoWebPage)
                                        .build());
        incognitoNtp.getToolbar().homeButtonElement.checkPresent();
    }

    @Test
    @LargeTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    @EnableFeatures({ChromeFeatureList.HOME_BUTTON_REMOVAL + ":keep_home_button_on_ntp/true"})
    public void testHomeButtonVisibility_KeepOnNtp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeSharedPreferences.getInstance()
                            .writeBoolean(ChromePreferenceKeys.HOMEPAGE_ENABLED, true);
                });

        // Verify that the home button is NOT visible on a regular web page.
        onView(allOf(withId(R.id.home_button), isDescendantOfA(withId(R.id.toolbar))))
                .check(matches(Matchers.not(isDisplayed())));

        // Navigate to NTP.
        RegularNewTabPageStation ntp = mPage.openNewTabFast();

        // Verify that the home button IS visible on NTP.
        onView(allOf(withId(R.id.home_button), isDescendantOfA(withId(R.id.toolbar))))
                .check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    @EnableFeatures({
        ChromeFeatureList.HOME_BUTTON_REMOVAL
                + ":keep_home_button_on_ntp/true/set_default_to_false_on_homepage_on_desktop/false"
    })
    public void testHomeButtonVisibility_KeepOnNtp_Toggle() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    HomepageManager.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                            .setPrefHomepageEnabled(false);
                });

        onView(allOf(withId(R.id.home_button), isDescendantOfA(withId(R.id.toolbar))))
                .check(matches(Matchers.not(isDisplayed())));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    HomepageManager.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                            .setPrefHomepageEnabled(true);
                });

        onView(allOf(withId(R.id.home_button), isDescendantOfA(withId(R.id.toolbar))))
                .check(matches(Matchers.not(isDisplayed())));

        RegularNewTabPageStation ntp = mPage.openNewTabFast();

        onView(allOf(withId(R.id.home_button), isDescendantOfA(withId(R.id.toolbar))))
                .check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    @EnableFeatures({UiAndroidFeatures.MAXIMUM_WINDOW_FOR_GESTURE_NAV_DETECTION})
    // Predictive back gesture navigation requires Android U+ and is not used on desktop or
    // automotive devices.
    @MinAndroidSdkLevel(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Restriction({DeviceFormFactor.PHONE_OR_TABLET, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testBackPressCancelledOnTabNull() throws Exception {
        EmbeddedTestServer testServer =
                EmbeddedTestServer.createAndStartServer(
                        ApplicationProvider.getApplicationContext());
        String testUrl = testServer.getURL("/chrome/test/data/android/test.html");
        mPage = mPage.loadWebPageProgrammatically(testUrl);

        ToolbarManager toolbarManager = mActivity.getToolbarManager();
        assertNotNull(toolbarManager);

        // Start a gesture
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BackPressManager manager = mActivity.getBackPressManagerForTesting();
                    var backEvent = new BackEventCompat(0, 0, 0, BackEventCompat.EDGE_LEFT);
                    manager.getCallback().handleOnBackStarted(backEvent);
                });

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.PredictiveGestureNavigation",
                                PredictiveGestureNavPhase.CANCELLED)
                        .build();

        // Close all tabs to make current tab null
        ChromeTriggers.closeAllTabsProgrammatically(mPage);

        // Verify metric
        watcher.assertExpected();

        testServer.stopAndDestroyServer();
    }

    private void setAccessibilityEnabled(boolean enabled) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(enabled));
    }

    private void setControlsPosition(@ControlsPosition int position) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    final BrowserControlsManager browserControlsManager =
                            BrowserControlsManagerSupplier.getValueOrNullFrom(
                                    mActivity.getWindowAndroid());
                    assertNotNull(browserControlsManager);
                    if (browserControlsManager.getControlsPosition() == position) return;

                    final int controlsHeight;
                    final int controlsMinHeight;

                    if (position == ControlsPosition.BOTTOM) {
                        controlsHeight = browserControlsManager.getTopControlsHeight();
                        controlsMinHeight = browserControlsManager.getTopControlsMinHeight();
                        browserControlsManager.setControlsPosition(
                                ControlsPosition.BOTTOM,
                                0,
                                0,
                                0,
                                controlsHeight,
                                controlsMinHeight,
                                0);
                    } else {
                        controlsHeight = browserControlsManager.getBottomControlsHeight();
                        controlsMinHeight = browserControlsManager.getBottomControlsMinHeight();
                        browserControlsManager.setControlsPosition(
                                ControlsPosition.TOP,
                                controlsHeight,
                                controlsMinHeight,
                                0,
                                0,
                                0,
                                0);
                    }
                });
    }

    private void verifyTopControlsAccessibilityOrder(ToolbarPhone toolbar, View ntpView) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Toolbar should be first.",
                            toolbar.getAccessibilityTraversalAfter(),
                            Matchers.is(View.NO_ID));
                    Criteria.checkThat(
                            "NTP view should be after toolbar.",
                            ntpView.getAccessibilityTraversalAfter(),
                            Matchers.is(R.id.toolbar));
                });
    }

    private void verifyBottomControlsAccessibilityOrder(ToolbarPhone toolbar, View ntpView) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "NTP view should be first.",
                            ntpView.getAccessibilityTraversalAfter(),
                            Matchers.is(View.NO_ID));
                    Criteria.checkThat(
                            "Toolbar should be after NTP view.",
                            toolbar.getAccessibilityTraversalAfter(),
                            Matchers.is(ntpView.getId()));
                });
    }

    private void verifyAccessibilityOrderIsReset(ToolbarPhone toolbar, View ntpView) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Toolbar accessibility should be reset.",
                            toolbar.getAccessibilityTraversalAfter(),
                            Matchers.is(View.NO_ID));
                    if (ntpView != null) {
                        Criteria.checkThat(
                                "NTP view accessibility should be reset.",
                                ntpView.getAccessibilityTraversalAfter(),
                                Matchers.is(View.NO_ID));
                    }
                });
    }
}
