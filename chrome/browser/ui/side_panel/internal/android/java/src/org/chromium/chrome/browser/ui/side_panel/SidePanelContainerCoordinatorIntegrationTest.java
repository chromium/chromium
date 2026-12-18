// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.side_panel;

import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.drawable.ColorDrawable;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.core.view.ViewCompat;
import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;
import androidx.window.layout.WindowMetricsCalculator;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.transit.ViewFinder;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.ui.side_panel.test.SidePanelContainerCoordinatorIntegrationTestSupport;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.hub.UndoSnackbarFacility;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.widget.RecyclerViewTestUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.ui.util.ColorUtils;

import java.util.concurrent.atomic.AtomicReference;

/** Tests {@link SidePanelContainerCoordinatorImpl}'s integration with {@code ChromeActivity}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Need to reset theme for consistent render test results")
@EnableFeatures({
    ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
    ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE + ":scope/tab",
    ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_LOGS
})
@Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
@NullMarked
public class SidePanelContainerCoordinatorIntegrationTest {
    private static final String RESPONSIVE_WEB_PAGE_URL =
            "/chrome/browser/ui/side_panel/test/data/responsive_page.html";

    /** Tolerance for rounding errors when converting widths between dp and px. */
    private static final int WIDTH_TOLERANCE_DP = 2;

    private WebPageStation mResponsivePageStation;

    @Rule
    public final FreshCtaTransitTestRule mFreshCtaTransitTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public RenderTestRule mRenderTestRule =
            RenderTestRule.Builder.withPublicCorpus()
                    .setRevision(5)
                    .setDescription("Dev feature header shows an icon")
                    .setBugComponent(RenderTestRule.Component.UI_BROWSER_TOP_CHROME_SIDE_PANEL)
                    .build();

    @Before
    public void setUp() {
        String responsivePageUrl =
                mFreshCtaTransitTestRule.getTestServer().getURL(RESPONSIVE_WEB_PAGE_URL);
        mResponsivePageStation = mFreshCtaTransitTestRule.startOnUrl(responsivePageUrl);

        Profile profile = mResponsivePageStation.getTab().getProfile();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SidePanelContainerCoordinatorIntegrationTestSupport
                                .clearPersistedPanelWidths(profile));
    }

    @Test
    @MediumTest
    public void showPanel_addsContentView() {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();

        // Act.
        showDevPanel(mResponsivePageStation.getTab());
        ViewGroup containerView = waitForContainerViewOpen(coordinator);

        // Assert.
        ViewGroup contentContainer = containerView.findViewById(R.id.side_panel_content_container);
        assertNotNull(contentContainer);
        assertEquals(1, contentContainer.getChildCount());
        assertNotNull(contentContainer.getChildAt(0));

        TextView titleView = containerView.findViewById(R.id.side_panel_title);
        assertNotNull(titleView);
        assertEquals("Developer Panel", titleView.getText().toString());
        assertEquals(
                View.VISIBLE, containerView.findViewById(R.id.side_panel_icon).getVisibility());
    }

    @Test
    @MediumTest
    public void replacePanelContent_replacesContentView() {
        // Arrange: Show the side panel for the current active tab.
        var coordinator = getSidePanelContainerCoordinator();
        var tab1 = mResponsivePageStation.getTab();
        showDevPanel(tab1);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);
        ViewGroup contentContainer = containerView.findViewById(R.id.side_panel_content_container);
        assertNotNull(contentContainer);
        assertEquals(1, contentContainer.getChildCount());
        View contentView1 = contentContainer.getChildAt(0);

        // Arrange: Show the side panel for a new tab.
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var tab2 = newTabPageStation.getTab();
        showDevPanel(tab2);
        waitForContainerViewOpen(coordinator);
        assertEquals(1, contentContainer.getChildCount());
        View contentView2 = contentContainer.getChildAt(0);
        assertNotEquals(contentView1, contentView2);

        // Act: Switch back to the first tab.
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        waitForContainerViewOpen(coordinator);

        // Assert.
        assertEquals(1, contentContainer.getChildCount());
        assertEquals(contentView1, contentContainer.getChildAt(0));
    }

    @Test
    @MediumTest
    public void showPanel_setsAccessibilityPaneTitle() {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();
        var tab1 = mResponsivePageStation.getTab();

        // Act.
        showDevPanel(tab1);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);

        // Assert.
        // We verify that the default dev feature sets the title correctly.
        CriteriaHelper.pollUiThread(
                () -> "Developer Panel".equals(ViewCompat.getAccessibilityPaneTitle(containerView)),
                "Accessibility pane title was not set correctly on open.");
    }

    @Test
    @MediumTest
    public void replacePanelContent_setsAccessibilityPaneTitle() {
        // Arrange: Show the side panel for the current active tab.
        var coordinator = getSidePanelContainerCoordinator();
        var tab1 = mResponsivePageStation.getTab();
        showDevPanel(tab1);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);

        // Arrange: Show the side panel for a new tab.
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var tab2 = newTabPageStation.getTab();
        showDevPanel(tab2);
        waitForContainerViewOpen(coordinator);

        // Force set a title on the view so we can test that replacing the panel natively updates it
        ThreadUtils.runOnUiThreadBlocking(
                () -> ViewCompat.setAccessibilityPaneTitle(containerView, "Test Custom Title"));

        // Act: Switch back to the first tab, natively replacing the panel content.
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        waitForContainerViewOpen(coordinator);

        // Assert: The accessibility title matches the native testing feature's title.
        CriteriaHelper.pollUiThread(
                () -> "Developer Panel".equals(ViewCompat.getAccessibilityPaneTitle(containerView)),
                "Accessibility pane title was not updated correctly on replace.");
    }

    @Test
    @MediumTest
    public void closePanel_clearsAccessibilityPaneTitle() {
        // Arrange: Open the panel
        var coordinator = getSidePanelContainerCoordinator();
        var tab1 = mResponsivePageStation.getTab();
        showDevPanel(tab1);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);

        // Force set a title on the view so we can test that close clears it
        ThreadUtils.runOnUiThreadBlocking(
                () -> ViewCompat.setAccessibilityPaneTitle(containerView, "Test Custom Title"));

        // Act: Close the side panel.
        closePanel(tab1);
        waitForContainerViewClose(coordinator);

        // Assert: The accessibility title should be cleared.
        CriteriaHelper.pollUiThread(
                () -> ViewCompat.getAccessibilityPaneTitle(containerView) == null,
                "Accessibility pane title was not cleared on close.");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void showPanel_renderContainer() throws Exception {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();

        // Act.
        showDevPanel(mResponsivePageStation.getTab());
        ViewGroup containerView = waitForContainerViewOpen(coordinator);

        // Assert.
        mRenderTestRule.render(containerView, "side_panel_container");
    }

    @Test
    @MediumTest
    public void clickCloseButtonOutsideIcon_closesPanel() {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(mResponsivePageStation.getTab());
        ViewGroup containerView = waitForContainerViewOpen(coordinator);
        View headerView = containerView.findViewById(R.id.side_panel_header);
        View closeButton = containerView.findViewById(R.id.side_panel_close_button);

        // The button fills the header's height and is wider than its 24dp icon, for a larger
        // touch target.
        Activity activity = mFreshCtaTransitTestRule.getActivity();
        assertEquals(ViewUtils.dpToPx(activity, 48), closeButton.getWidth(), /* delta= */ 1);
        assertEquals(headerView.getHeight(), closeButton.getHeight());

        // Act: Click near the button's top-start corner, outside its icon.
        int offsetPx = ViewUtils.dpToPx(activity, 2);
        TouchCommon.singleClickView(closeButton, offsetPx, offsetPx);

        // Assert.
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    public void closePanel_removesContentView() {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();
        var tab = mResponsivePageStation.getTab();
        showDevPanel(tab);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);

        // Act.
        closePanel(tab);
        waitForContainerViewClose(coordinator);

        // Assert.
        ViewGroup contentContainer = containerView.findViewById(R.id.side_panel_content_container);
        assertNotNull(contentContainer);
        assertEquals(0, contentContainer.getChildCount());
    }

    @Test
    @MediumTest
    public void openAndClosePanel_resizeWebContents() {
        // Arrange: Get WebContents.
        var tab = mResponsivePageStation.getTab();
        var webContents = tab.getWebContents();
        assertNotNull(webContents);
        int originalWebContentsWidth = ThreadUtils.runOnUiThreadBlocking(webContents::getWidth);

        // Act: Open the side panel.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);

        // Assert: The WebContents width should become smaller.
        //
        // Note: we choose not to assert the exact width of the WebContents as the
        // exact width is hard to obtain due to rounding errors during "dp<->px" conversion on
        // different bots (WebContents#getWidth() returns a value in dp).
        CriteriaHelper.pollUiThread(
                () -> webContents.getWidth() < originalWebContentsWidth,
                "WebContents width did not decrease.");
        int webContentsWidthAfterSidePanelOpen =
                ThreadUtils.runOnUiThreadBlocking(webContents::getWidth);

        // Act: Close the side panel.
        closePanel(tab);
        waitForContainerViewClose(coordinator);

        // Assert: The WebContents width should become larger.
        //
        // Similarly, we don't assert "webContents.getWidth() == originalWebContentsWidth" to avoid
        // rounding errors in "dp<->px" conversion.
        CriteriaHelper.pollUiThread(
                () -> webContents.getWidth() > webContentsWidthAfterSidePanelOpen,
                "WebContents width did not increase.");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void openAndClosePanel_tabThumbnailHasCorrectWidth() throws Exception {
        // Arrange: Get the tab showing the responsive page.
        var tab = mResponsivePageStation.getTab();

        // Arrange: Open the side panel.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);

        // Act: Open the grid tab switcher.
        // Wait for the toolbar to settle before clicking the GTS button (crbug.com/562893806).
        waitForBrowserControlContainerWidth(coordinator);
        var regularTabSwitcherStation = mResponsivePageStation.openRegularTabSwitcher();
        var tabCardFacility = regularTabSwitcherStation.expectTabCard(tab.getId(), tab.getTitle());
        View tabCardView = tabCardFacility.cardViewElement.value();

        // Assert.
        mRenderTestRule.render(tabCardView, "tab_card_after_opening_side_panel");

        // Arrange: Close the tab switcher by selecting the tab.
        // Note that the side panel should still be shown.
        mResponsivePageStation = tabCardFacility.clickCard(WebPageStation.newBuilder());
        waitForContainerViewOpen(coordinator);

        // Arrange: Close the side panel.
        closePanel(tab);
        waitForContainerViewClose(coordinator);

        // Act: Open the grid tab switcher again.
        regularTabSwitcherStation = mResponsivePageStation.openRegularTabSwitcher();
        tabCardFacility = regularTabSwitcherStation.expectTabCard(tab.getId(), tab.getTitle());
        tabCardView = tabCardFacility.cardViewElement.value();

        // Assert.
        mRenderTestRule.render(tabCardView, "tab_card_after_closing_side_panel");
    }

    @Test
    @MediumTest
    public void changeTheme_retainsOpenPanel() {
        // Arrange:
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(mResponsivePageStation.getTab());
        waitForContainerViewOpen(coordinator);

        // Act: Change the theme.
        ChromeTabbedActivity activityInNewTheme = changeTheme(mResponsivePageStation.getActivity());

        // Assert:
        // (1) Wait for the SidePanelContainerCoordinator in the new Activity to be initialized,
        // then
        // (2) Verify the side panel is still open.
        var newCoordinator = waitForSidePanelContainerCoordinator(activityInNewTheme);
        waitForContainerViewOpen(newCoordinator);
    }

    @Test
    @MediumTest
    public void changeTheme_retainsBrowserControlContainerWidth() {
        // Arrange:
        ChromeTabbedActivity activity = mResponsivePageStation.getActivity();
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(mResponsivePageStation.getTab());
        waitForContainerViewOpen(coordinator);
        waitForBrowserControlContainerWidth(coordinator);

        // Act: Change the theme.
        ChromeTabbedActivity activityInNewTheme = changeTheme(activity);

        // Assert:
        // (1) Wait for the SidePanelContainerCoordinator in the new Activity to be initialized,
        // then
        // (2) Verify the browser control container in the new Activity is resized to accommodate
        // the side panel.
        var newCoordinator = waitForSidePanelContainerCoordinator(activityInNewTheme);
        waitForContainerViewOpen(newCoordinator);
        waitForBrowserControlContainerWidth(newCoordinator);
    }

    @Test
    @MediumTest
    public void changeTheme_retainsWebContentsWidth() {
        // Arrange:
        ChromeTabbedActivity activity = mResponsivePageStation.getActivity();
        var tab = mResponsivePageStation.getTab();
        var webContents = tab.getWebContents();
        assertNotNull(webContents);
        int originalWebContentsWidth = ThreadUtils.runOnUiThreadBlocking(webContents::getWidth);

        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);

        // WebContents#getWidth() returns a value in dp, whereas View#getWidth() and
        // getWindowWidth() return px; compare against originalWebContentsWidth in dp.
        CriteriaHelper.pollUiThread(
                () -> webContents.getWidth() < originalWebContentsWidth,
                "WebContents isn't resized to accommodate side panel.");

        // Act: Change the theme.
        ChromeTabbedActivity activityInNewTheme = changeTheme(activity);

        // Assert:
        // (1) Wait for the SidePanelContainerCoordinator in the new Activity to be initialized,
        // then
        // (2) Verify the WebContents's width in the new Activity remains narrowed for the side
        // panel.
        var newCoordinator = waitForSidePanelContainerCoordinator(activityInNewTheme);
        waitForContainerViewOpen(newCoordinator);
        CriteriaHelper.pollUiThread(
                () -> {
                    var newTab = activityInNewTheme.getActivityTabProvider().get();
                    if (newTab == null) {
                        return false;
                    }

                    var newWebContents = newTab.getWebContents();
                    if (newWebContents == null) {
                        return false;
                    }

                    return newWebContents.getWidth() < originalWebContentsWidth;
                },
                "WebContents isn't resized to accommodate side panel.");
    }

    @Test
    @MediumTest
    public void changeTheme_retainsNativePageWidth() {
        // Arrange: Open a native page (Bookmarks).
        ChromeTabbedActivity activity = mResponsivePageStation.getActivity();
        var bookmarksNativePageStation =
                mResponsivePageStation.loadPageProgrammatically(
                        UrlConstantResolver.getOriginalBookmarksUrl(),
                        WebPageStation.newBuilder().withExpectedUrlSubstring("bookmarks"));
        var tab = bookmarksNativePageStation.getTab();
        View nativePageView = tab.getView();
        assertNotNull(nativePageView);

        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(tab);
        int sidePanelWidth = waitForContainerViewOpen(coordinator).getWidth();
        CriteriaHelper.pollUiThread(
                () -> nativePageView.getWidth() + sidePanelWidth <= getWindowWidth(activity),
                "Native page isn't resized to accommodate side panel.");

        // Act: Change the theme.
        ChromeTabbedActivity activityInNewTheme = changeTheme(activity);

        // Assert:
        // (1) Wait for the SidePanelContainerCoordinator in the new Activity to be initialized,
        // then
        // (2) Verify the native page view's width in the new Activity matches the width before
        // theme change.
        var newCoordinator = waitForSidePanelContainerCoordinator(activityInNewTheme);
        int newSidePanelWidth = waitForContainerViewOpen(newCoordinator).getWidth();
        CriteriaHelper.pollUiThread(
                () -> {
                    var newTab = activityInNewTheme.getActivityTabProvider().get();
                    if (newTab == null) {
                        return false;
                    }

                    View newNativePageView = newTab.getView();
                    if (newNativePageView == null) {
                        return false;
                    }

                    return newNativePageView.getWidth() + newSidePanelWidth
                            <= getWindowWidth(activityInNewTheme);
                },
                "Native page isn't resized to accommodate side panel.");
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE + ":scope/tab")
    public void closeAllTabsInGridTabSwitcher_closesTabScopedSidePanel() {
        // Arrange: Open 2 tabs.
        var tab1 = mResponsivePageStation.getTab();
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var tab2 = newTabPageStation.getTab();

        // Arrange: Open the side panel for each tab.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(tab2);
        waitForContainerViewOpen(coordinator);
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        showDevPanel(tab1);
        waitForContainerViewOpen(coordinator);

        // Act: Go to the grid tab switcher (GTS), and use the three-dot menu to close all tabs.
        // Wait for the toolbar to settle before clicking the GTS button (crbug.com/562893806).
        waitForBrowserControlContainerWidth(coordinator);
        var tabSwitcherStation = mResponsivePageStation.openRegularTabSwitcher();
        var dialogFacility = tabSwitcherStation.openAppMenu().clickCloseAllTabs();
        dialogFacility.positiveButtonElement.clickTo().exitFacility();

        // Act: Stay in GTS, use the "+" button to create a new tab.
        tabSwitcherStation.openNewTab();

        // Assert: The side panel is not shown.
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE + ":scope/window")
    public void closeAllTabsInGridTabSwitcher_closesWindowScopedSidePanel() {
        // Arrange: Open a second tab.
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var newTab = newTabPageStation.getTab();

        // Arrange: Open the window-scoped side panel.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(newTab);
        waitForContainerViewOpen(coordinator);

        // Act: Go to the grid tab switcher (GTS), and use the three-dot menu to close all tabs.
        // Wait for the toolbar to settle before clicking the GTS button (crbug.com/562893806).
        waitForBrowserControlContainerWidth(coordinator);
        var tabSwitcherStation = newTabPageStation.openRegularTabSwitcher();
        var dialogFacility = tabSwitcherStation.openAppMenu().clickCloseAllTabs();
        dialogFacility.positiveButtonElement.clickTo().exitFacility();

        // Act: Stay in GTS, use the "+" button to create a new tab.
        tabSwitcherStation.openNewTab();

        // Assert: The side panel is not shown.
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE + ":scope/tab")
    public void closeAllTabsInGridTabSwitcher_undo_restoresTabScopedSidePanel() {
        // Arrange: Open 2 tabs.
        var tab1 = mResponsivePageStation.getTab();
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var tab2 = newTabPageStation.getTab();

        // Arrange: Open the side panel for each tab.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(tab2);
        waitForContainerViewOpen(coordinator);
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        showDevPanel(tab1);
        waitForContainerViewOpen(coordinator);

        // Act: Go to the grid tab switcher (GTS), and use the three-dot menu to close all tabs.
        // Wait for the toolbar to settle before clicking the GTS button (crbug.com/562893806).
        waitForBrowserControlContainerWidth(coordinator);
        var tabSwitcherStation = mResponsivePageStation.openRegularTabSwitcher();
        var dialogFacility = tabSwitcherStation.openAppMenu().clickCloseAllTabs();
        var undoSnackbar =
                dialogFacility
                        .positiveButtonElement
                        .clickTo()
                        .replaceFacility(new UndoSnackbarFacility<>("tabs closed"));

        // Assert: The side panel is closed in the 0-tab GTS state.
        waitForContainerViewClose(coordinator);

        // Act: Undo the tab closure using the undo snackbar.
        undoSnackbar.pressUndo();
        RecyclerViewTestUtils.waitForView(tabSwitcherStation.recyclerViewElement.value(), 0);
        RecyclerViewTestUtils.waitForView(tabSwitcherStation.recyclerViewElement.value(), 1);

        // Act: Select the restored tab 1.
        mResponsivePageStation =
                tabSwitcherStation.selectTabAtIndex(0, WebPageStation.newBuilder());

        // Assert: The side panel for tab 1 is automatically restored and reopened.
        waitForContainerViewOpen(coordinator);

        // Act: Select the restored tab 2.
        mResponsivePageStation.selectTabFast(tab2, RegularNewTabPageStation.newBuilder());

        // Assert: The side panel for tab 2 is automatically restored and reopened.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/595570553")
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    // BypassOutdatedSurfaceActivation avoids a Viz race that stalls the compositor for ~5s when
    // switching to an evicted tab with the side panel open. See crbug.com/562893806.
    @EnableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE + ":scope/window",
        "BypassOutdatedSurfaceActivation"
    })
    public void closeAllTabsInGridTabSwitcher_undo_restoresWindowScopedSidePanel() {
        // Arrange: Open a second tab.
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var newTab = newTabPageStation.getTab();

        // Arrange: Open the window-scoped side panel.
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(newTab);
        waitForContainerViewOpen(coordinator);

        // Act: Go to the grid tab switcher (GTS), and use the three-dot menu to close all tabs.
        // Wait for the toolbar to settle before clicking the GTS button (crbug.com/562893806).
        waitForBrowserControlContainerWidth(coordinator);
        var tabSwitcherStation = newTabPageStation.openRegularTabSwitcher();
        var dialogFacility = tabSwitcherStation.openAppMenu().clickCloseAllTabs();
        var undoSnackbar =
                dialogFacility
                        .positiveButtonElement
                        .clickTo()
                        .replaceFacility(new UndoSnackbarFacility<>("tabs closed"));

        // Assert: The side panel is closed in the 0-tab GTS state.
        waitForContainerViewClose(coordinator);

        // Act: Undo the tab closure using the undo snackbar.
        undoSnackbar.pressUndo();
        RecyclerViewTestUtils.waitForView(tabSwitcherStation.recyclerViewElement.value(), 0);
        RecyclerViewTestUtils.waitForView(tabSwitcherStation.recyclerViewElement.value(), 1);

        // Act: Select the restored tab 1.
        mResponsivePageStation =
                tabSwitcherStation.selectTabAtIndex(0, WebPageStation.newBuilder());

        // Assert: The side panel is automatically restored and reopened.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE + ":scope/tab")
    public void closeTab_undo_restoresTabScopedSidePanel() {
        // Arrange: Open a second tab and show the side panel on it.
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var newTab = newTabPageStation.getTab();
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(newTab);
        waitForContainerViewOpen(coordinator);

        // Act: Close the new (active) tab.
        var undoSnackbar =
                ChromeTriggers.invokeCustomMenuActionTo(
                                org.chromium.chrome.R.id.close_tab, newTabPageStation)
                        .arriveAtAnd(
                                WebPageStation.newBuilder()
                                        .initFrom(newTabPageStation)
                                        .withIsSelectingTabs(1)
                                        .build())
                        .enterFacility(new UndoSnackbarFacility<>("Closed"));

        // Assert: The side panel is closed because the first tab doesn't have an open side panel.
        waitForContainerViewClose(coordinator);

        // Act: Undo the tab closure.
        undoSnackbar
                .pressUndoTo()
                .arriveAt(RegularNewTabPageStation.newBuilder().initSelectingExistingTab().build());

        // Assert: The side panel for the second tab is automatically restored and reopened.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    public void closePanel_switchTabMidAnimation_staysClosedWhenReturningToTab() {
        // Arrange: Open 2 tabs and show the side panel on tab1.
        Tab tab1 = mResponsivePageStation.getTab();
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        Tab tab2 = newTabPageStation.getTab();

        SidePanelContainerCoordinatorImpl coordinator = getSidePanelContainerCoordinator();
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        showDevPanel(tab1);
        waitForContainerViewOpen(coordinator);

        // Start animated close on tab1.
        closePanel(tab1, /* suppressAnimations= */ false);

        // Switch to tab2 mid-animation.
        newTabPageStation =
                mResponsivePageStation.selectTabFast(tab2, RegularNewTabPageStation.newBuilder());

        // Wait for the closing animation to complete.
        waitForContainerViewClose(coordinator);

        // Act 3: Switch back to tab1.
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());

        // Assert: The panel remains closed on tab1 and does not reopen.
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_initialProfileIsRegular_switchToIncognito_openAndClosePanelInIncognitoPane() {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();
        var incognitoTabStation = mResponsivePageStation.openNewIncognitoTabFast();
        var incognitoTab = incognitoTabStation.getTab();

        // Act & Assert.
        showDevPanel(incognitoTab);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);
        assertEquals(
                ChromeColors.getDefaultBgColor(
                        mFreshCtaTransitTestRule.getActivity(), /* isIncognito= */ true),
                ((ColorDrawable) containerView.getBackground()).getColor());
        closePanel(incognitoTab);
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_initialProfileIsIncognito_switchToRegular_openAndClosePanelInRegularPane() {
        // Arrange: Start the activity in incognito mode, then switch to the regular pane.
        mFreshCtaTransitTestRule.closeAllWindowsAndDeleteInstanceAndTabState();
        var incognitoPageStation = mFreshCtaTransitTestRule.startOnIncognitoBlankPage();
        var regularTabStation = incognitoPageStation.openNewTabFast();
        var regularTab = regularTabStation.getTab();
        var coordinator = getSidePanelContainerCoordinator();

        // Act & Assert.
        showDevPanel(regularTab);
        ViewGroup containerView = waitForContainerViewOpen(coordinator);
        assertEquals(
                ChromeColors.getDefaultBgColor(
                        mFreshCtaTransitTestRule.getActivity(), /* isIncognito= */ false),
                ((ColorDrawable) containerView.getBackground()).getColor());
        closePanel(regularTab);
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testMixedProfileMode_openPanelInRegularPane_switchToIncognitoPane_closesPanel() {
        // Arrange: Open the side panel in the regular pane.
        var coordinator = getSidePanelContainerCoordinator();
        var regularTab = mResponsivePageStation.getTab();
        showDevPanel(regularTab);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the incognito pane.
        mResponsivePageStation.openNewIncognitoTabFast();

        // Assert:
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testMixedProfileMode_openPanelInIncognitoPane_switchToRegularPane_closesPanel() {
        // Arrange: Open the side panel in the incognito pane.
        var coordinator = getSidePanelContainerCoordinator();
        var regularTab = mResponsivePageStation.getTab();
        var incognitoTabPageStation = mResponsivePageStation.openNewIncognitoTabFast();
        var incognitoTab = incognitoTabPageStation.getTab();
        showDevPanel(incognitoTab);
        waitForContainerViewOpen(coordinator);

        // Act: Switch back to the regular pane.
        incognitoTabPageStation.selectTabFast(regularTab, WebPageStation.newBuilder());

        // Assert:
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_openPanelInRegularPane_switchToIncognitoPaneThenBack_restoresPanel() {
        // Arrange: Open the side panel in the regular pane.
        var coordinator = getSidePanelContainerCoordinator();
        var regularTab = mResponsivePageStation.getTab();
        showDevPanel(regularTab);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the incognito pane.
        var incognitoTabPageStation = mResponsivePageStation.openNewIncognitoTabFast();
        waitForContainerViewClose(coordinator);

        // Act: Switch back to the regular pane.
        mResponsivePageStation =
                incognitoTabPageStation.selectTabFast(regularTab, WebPageStation.newBuilder());

        // Assert: The side panel is restored.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_openPanelInIncognitoPane_switchToRegularPaneThenBack_restoresPanel() {
        // Arrange: Open the side panel in the incognito pane.
        mFreshCtaTransitTestRule.closeAllWindowsAndDeleteInstanceAndTabState();
        var incognitoPageStation = mFreshCtaTransitTestRule.startOnIncognitoBlankPage();
        var incognitoTab = incognitoPageStation.getTab();
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(incognitoTab);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the regular pane.
        var regularTabStation = incognitoPageStation.openNewTabFast();
        waitForContainerViewClose(coordinator);

        // Act: Switch back to the incognito pane.
        regularTabStation.selectTabFast(incognitoTab, WebPageStation.newBuilder());

        // Assert: The side panel is restored.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_openPanelInRegularPane_switchToIncognitoPaneThenBackToDifferentTab_doesNotRestorePanel() {
        // Arrange: Open 2 tabs in the regular pane and show the side panel on tab1.
        var coordinator = getSidePanelContainerCoordinator();
        var tab1 = mResponsivePageStation.getTab();
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var tab2 = newTabPageStation.getTab();
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        showDevPanel(tab1);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the incognito pane.
        var incognitoTabPageStation = mResponsivePageStation.openNewIncognitoTabFast();
        waitForContainerViewClose(coordinator);

        // Act: Switch back to the regular pane, selecting tab2.
        incognitoTabPageStation.selectTabFast(tab2, RegularNewTabPageStation.newBuilder());

        // Assert: The side panel is not restored.
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_openPanelInIncognitoPane_switchToRegularPaneThenBackToDifferentTab_doesNotRestorePanel() {
        // Arrange: Open 2 tabs in the incognito pane and show the side panel on tab1.
        mFreshCtaTransitTestRule.closeAllWindowsAndDeleteInstanceAndTabState();
        var incognitoPageStation1 = mFreshCtaTransitTestRule.startOnIncognitoBlankPage();
        var incognitoTab1 = incognitoPageStation1.getTab();
        var incognitoPageStation2 = incognitoPageStation1.openNewIncognitoTabFast();
        var incognitoTab2 = incognitoPageStation2.getTab();
        incognitoPageStation1 =
                incognitoPageStation2.selectTabFast(incognitoTab1, WebPageStation.newBuilder());
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(incognitoTab1);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the regular pane.
        var regularTabStation = incognitoPageStation1.openNewTabFast();
        waitForContainerViewClose(coordinator);

        // Act: Switch back to the incognito pane, selecting tab2.
        regularTabStation.selectTabFast(incognitoTab2, IncognitoNewTabPageStation.newBuilder());

        // Assert: The side panel is not restored.
        waitForContainerViewClose(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_openPanelInRegularPane_switchToIncognitoPaneThenBackToDifferentTab_switchToOriginalTab_restoresPanel() {
        // Arrange: Open 2 tabs in the regular pane and show the side panel on tab1.
        var coordinator = getSidePanelContainerCoordinator();
        var tab1 = mResponsivePageStation.getTab();
        var newTabPageStation = mResponsivePageStation.openNewTabFast();
        var tab2 = newTabPageStation.getTab();
        mResponsivePageStation = newTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());
        showDevPanel(tab1);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the incognito pane.
        var incognitoTabPageStation = mResponsivePageStation.openNewIncognitoTabFast();
        waitForContainerViewClose(coordinator);

        // Act: Switch back to the regular pane, selecting tab2.
        var regularNewTabPageStation =
                incognitoTabPageStation.selectTabFast(tab2, RegularNewTabPageStation.newBuilder());
        waitForContainerViewClose(coordinator);

        // Act: Switch back to tab1.
        mResponsivePageStation =
                regularNewTabPageStation.selectTabFast(tab1, WebPageStation.newBuilder());

        // Assert: The side panel is restored.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_openPanelInIncognitoPane_switchToRegularPaneThenBackToDifferentTab_switchToOriginalTab_restoresPanel() {
        // Arrange: Open 2 tabs in the incognito pane and show the side panel on tab1.
        mFreshCtaTransitTestRule.closeAllWindowsAndDeleteInstanceAndTabState();
        var incognitoPageStation1 = mFreshCtaTransitTestRule.startOnIncognitoBlankPage();
        var incognitoTab1 = incognitoPageStation1.getTab();
        var incognitoPageStation2 = incognitoPageStation1.openNewIncognitoTabFast();
        var incognitoTab2 = incognitoPageStation2.getTab();
        incognitoPageStation1 =
                incognitoPageStation2.selectTabFast(incognitoTab1, WebPageStation.newBuilder());
        var coordinator = getSidePanelContainerCoordinator();
        showDevPanel(incognitoTab1);
        waitForContainerViewOpen(coordinator);

        // Act: Switch to the regular pane.
        var regularTabStation = incognitoPageStation1.openNewTabFast();
        waitForContainerViewClose(coordinator);

        // Act: Switch back to the incognito pane, selecting tab2.
        incognitoPageStation2 =
                regularTabStation.selectTabFast(
                        incognitoTab2, IncognitoNewTabPageStation.newBuilder());
        waitForContainerViewClose(coordinator);

        // Act: Switch back to tab1.
        incognitoPageStation2.selectTabFast(incognitoTab1, WebPageStation.newBuilder());

        // Assert: The side panel is restored.
        waitForContainerViewOpen(coordinator);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void
            testMixedProfileMode_bothRegularPaneAndIncognitoPaneHaveSidePanel_switchBetweenPanes_keepsPanelOpen() {
        // Arrange: Open the side panel in both the regular pane and the incognito pane.
        var coordinator = getSidePanelContainerCoordinator();
        var regularTab = mResponsivePageStation.getTab();
        showDevPanel(regularTab);
        waitForContainerViewOpen(coordinator);
        String regularPanelTitle = getTabTitleInContentView(coordinator);

        var incognitoTabPageStation = mResponsivePageStation.openNewIncognitoTabFast();
        var incognitoTab = incognitoTabPageStation.getTab();
        waitForContainerViewClose(coordinator);
        showDevPanel(incognitoTab);
        waitForContainerViewOpen(coordinator);
        String incognitoPanelTitle = getTabTitleInContentView(coordinator);
        assertNotEquals(regularPanelTitle, incognitoPanelTitle);

        // Act: Switch to the regular pane.
        mResponsivePageStation =
                incognitoTabPageStation.selectTabFast(regularTab, WebPageStation.newBuilder());

        // Assert: The side panel remains open.
        waitForContainerViewOpen(coordinator);
        assertEquals(regularPanelTitle, getTabTitleInContentView(coordinator));

        // Act: Switch back to the incognito pane.
        mResponsivePageStation.selectTabFast(incognitoTab, IncognitoNewTabPageStation.newBuilder());

        // Assert: The side panel remains open.
        waitForContainerViewOpen(coordinator);
        assertEquals(incognitoPanelTitle, getTabTitleInContentView(coordinator));
    }

    @Test
    @MediumTest
    public void resizePanel_restoresPersistedWidthWhenReopened() {
        // Arrange: Show the side panel, and resize it.
        var coordinator = getSidePanelContainerCoordinator();
        Tab tab = mResponsivePageStation.getTab();
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);
        int resizedWidthDp = getContainerWidthDp(coordinator) - 10;
        resizePanel(coordinator, resizedWidthDp);

        // Act: Close and reopen the side panel.
        closePanel(tab);
        waitForContainerViewClose(coordinator);
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);

        // Assert: The side panel restores the width it was resized to.
        waitForContainerWidth(coordinator, resizedWidthDp);
    }

    @Test
    @MediumTest
    public void replacePanelContent_restoresEachEntrysPersistedWidth() {
        // Arrange: Show the side panel for the dev entry, and resize it.
        var coordinator = getSidePanelContainerCoordinator();
        Tab tab = mResponsivePageStation.getTab();
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);
        int automaticWidthDp = getContainerWidthDp(coordinator);
        int devEntryResizedWidthDp = automaticWidthDp - 10;
        int testEntryResizedWidthDp = automaticWidthDp - 20;
        resizePanel(coordinator, devEntryResizedWidthDp);

        // Act & Assert: Show a different entry while the side panel is open, which replaces its
        // content. The test entry has no persisted width, so it uses the automatic width.
        showTestEntryPanel(tab);
        waitForContainerWidth(coordinator, automaticWidthDp);

        // Arrange: Resize the side panel for the test entry.
        resizePanel(coordinator, testEntryResizedWidthDp);

        // Act & Assert: Switching between the entries, without closing the side panel, restores
        // each entry's own persisted width.
        showDevPanel(tab);
        waitForContainerWidth(coordinator, devEntryResizedWidthDp);
        showTestEntryPanel(tab);
        waitForContainerWidth(coordinator, testEntryResizedWidthDp);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL_MANUAL_RESIZING)
    public void showPanel_manualResizingDisabled_ignoresPersistedWidth() {
        // Arrange: Show and close the side panel to find its automatic width, then persist a
        // different width.
        var coordinator = getSidePanelContainerCoordinator();
        Tab tab = mResponsivePageStation.getTab();
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);
        int automaticWidthDp = getContainerWidthDp(coordinator);
        int persistedWidthDp = automaticWidthDp - 10;
        closePanel(tab);
        waitForContainerViewClose(coordinator);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SidePanelContainerCoordinatorIntegrationTestSupport
                                .setPersistedDevPanelWidth(tab.getProfile(), persistedWidthDp));

        // Act.
        showDevPanel(tab);
        waitForContainerViewOpen(coordinator);

        // Assert: The side panel ignores the persisted width, and uses its automatic width.
        waitForContainerWidth(coordinator, automaticWidthDp);
    }

    @Test
    @MediumTest
    public void backPress_routesToContentThatHandlesBack() {
        // Arrange.
        var coordinator = getSidePanelContainerCoordinator();
        ChromeTabbedActivity activity = mFreshCtaTransitTestRule.getActivity();
        Tab tab = mResponsivePageStation.getTab();
        // Suppliers can't be created on the instrumentation thread.
        SettableNonNullObservableSupplier<Boolean> backPressStateSupplier =
                ThreadUtils.runOnUiThreadBlocking(() -> ObservableSuppliers.createNonNull(false));
        TestBackPressDelegate delegate = new TestBackPressDelegate(backPressStateSupplier);
        SidePanelContainerCoordinatorIntegrationTestSupport.setTestEntryBackPressDelegate(delegate);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertTrue(
                                activity.getBackPressManagerForTesting()
                                        .has(BackPressHandler.Type.SIDE_PANEL));
                        // No content yet.
                        assertFalse(coordinator.getHandleBackPressChangedSupplier().get());
                        assertEquals(BackPressResult.FAILURE, coordinator.handleBackPress());
                    });

            // Act: Show content that handles back.
            showTestEntryPanel(tab);
            waitForContainerViewOpen(coordinator);

            // Assert: The container follows the content and BackPressManager dispatches to it.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertFalse(coordinator.getHandleBackPressChangedSupplier().get());
                        backPressStateSupplier.set(true);
                        assertTrue(coordinator.getHandleBackPressChangedSupplier().get());
                        activity.getOnBackPressedDispatcher().onBackPressed();
                        assertEquals(1, delegate.mBackPressCount);

                        // If the content turns out not to handle back, the rest of the browser
                        // handles it.
                        delegate.mHandlesBack = false;
                        assertEquals(BackPressResult.FAILURE, coordinator.handleBackPress());
                        assertEquals(2, delegate.mBackPressCount);
                    });

            // Replacing the content with content that doesn't handle back stops following it.
            showDevPanel(tab);
            CriteriaHelper.pollUiThread(
                    () -> !coordinator.getHandleBackPressChangedSupplier().get(),
                    "The container should stop following the replaced content.");
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        backPressStateSupplier.set(false);
                        backPressStateSupplier.set(true);
                        assertFalse(coordinator.getHandleBackPressChangedSupplier().get());
                    });

            // Re-showing the test entry while its supplier is true, then closing the panel,
            // stops intercepting back and detaches the observer.
            showTestEntryPanel(tab);
            CriteriaHelper.pollUiThread(
                    () -> coordinator.getHandleBackPressChangedSupplier().get(),
                    "The container should follow the re-shown content.");
            closePanel(tab);
            waitForContainerViewClose(coordinator);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertFalse(coordinator.getHandleBackPressChangedSupplier().get());
                        backPressStateSupplier.set(false);
                        backPressStateSupplier.set(true);
                        assertFalse(coordinator.getHandleBackPressChangedSupplier().get());
                    });
        } finally {
            SidePanelContainerCoordinatorIntegrationTestSupport.setTestEntryBackPressDelegate(null);
        }
    }

    /** Side panel content back handling for tests. Only used on the UI thread. */
    private static class TestBackPressDelegate implements SidePanelContent.BackPressDelegate {
        private final NonNullObservableSupplier<Boolean> mBackPressStateSupplier;
        private boolean mHandlesBack = true;
        private int mBackPressCount;

        TestBackPressDelegate(NonNullObservableSupplier<Boolean> backPressStateSupplier) {
            mBackPressStateSupplier = backPressStateSupplier;
        }

        @Override
        public NonNullObservableSupplier<Boolean> getBackPressStateSupplier() {
            return mBackPressStateSupplier;
        }

        @Override
        public boolean onBackPressed() {
            mBackPressCount++;
            return mHandlesBack;
        }
    }

    private SidePanelContainerCoordinatorImpl getSidePanelContainerCoordinator() {
        var sidePanelContainerCoordinator =
                getSidePanelContainerCoordinator(mFreshCtaTransitTestRule.getActivity());
        assertNotNull(sidePanelContainerCoordinator);
        return sidePanelContainerCoordinator;
    }

    private @Nullable SidePanelContainerCoordinatorImpl getSidePanelContainerCoordinator(
            ChromeTabbedActivity activity) {
        var rootUiCoordinator = (TabbedRootUiCoordinator) activity.getRootUiCoordinatorForTesting();
        if (rootUiCoordinator == null) {
            return null;
        }

        var sidePanelContainerCoordinator =
                rootUiCoordinator.getSidePanelContainerCoordinatorForTesting();
        return (SidePanelContainerCoordinatorImpl) sidePanelContainerCoordinator;
    }

    private SidePanelContainerCoordinatorImpl waitForSidePanelContainerCoordinator(
            ChromeTabbedActivity activity) {
        var coordinatorRef = new AtomicReference<SidePanelContainerCoordinatorImpl>();
        CriteriaHelper.pollUiThread(
                () -> {
                    var coordinator = getSidePanelContainerCoordinator(activity);
                    if (coordinator != null) {
                        coordinatorRef.set(coordinator);
                    }
                    return coordinator != null;
                },
                "SidePanelContainerCoordinator isn't initialized for the Activity.");
        SidePanelContainerCoordinatorImpl coordinator = coordinatorRef.get();
        assertNotNull(coordinator);
        return coordinator;
    }

    private static void showDevPanel(Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SidePanelContainerCoordinatorIntegrationTestSupport.showDevSidePanel(
                                tab, /* suppressAnimations= */ true));
    }

    private static void closePanel(Tab tab) {
        closePanel(tab, /* suppressAnimations= */ true);
    }

    private static void closePanel(Tab tab, boolean suppressAnimations) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SidePanelContainerCoordinatorIntegrationTestSupport.closeSidePanel(
                                tab, suppressAnimations));
    }

    private static void showTestEntryPanel(Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SidePanelContainerCoordinatorIntegrationTestSupport.showTestEntrySidePanel(
                                tab, /* suppressAnimations= */ true));
    }

    /**
     * Drags the side panel's resize handle with touch events until the container View is {@code
     * widthDp} wide, and waits for the container View to have that width.
     *
     * <p>The automatic width depends on the window, e.g. the side panel fills the available width
     * in a narrow window, so tests should pass a width relative to it. Resizing narrower keeps the
     * width within bounds.
     */
    private static void resizePanel(SidePanelContainerCoordinatorImpl coordinator, int widthDp) {
        // Each side has its own resize handle, so also match the side panel's content description.
        View handleView =
                ViewFinder.waitForView(
                                withId(R.id.side_ui_resize_handle_strip),
                                withContentDescription(
                                        R.string.accessibility_side_panel_resize_handle))
                        .getView();
        float[] dragSpec =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            int[] location = new int[2];
                            handleView.getLocationOnScreen(location);
                            float startRawX = location[0] + handleView.getWidth() / 2f;
                            float startRawY = location[1] + handleView.getHeight() / 2f;
                            // The side panel is anchored to the right of the window, so dragging
                            // its inner (left) edge to the right narrows it.
                            View containerView = coordinator.getView();
                            float deltaX =
                                    containerView.getWidth()
                                            - ViewUtils.dpToPx(containerView.getContext(), widthDp);
                            return new float[] {startRawX, startRawY, deltaX};
                        });
        float startRawX = dragSpec[0];
        float rawY = dragSpec[1];
        float deltaX = dragSpec[2];

        int dragSteps = 10;
        long downTime = SystemClock.uptimeMillis();
        dispatchTouchEvent(handleView, downTime, MotionEvent.ACTION_DOWN, startRawX, rawY);
        for (int i = 1; i <= dragSteps; i++) {
            float rawX = startRawX + deltaX * i / dragSteps;
            dispatchTouchEvent(handleView, downTime, MotionEvent.ACTION_MOVE, rawX, rawY);
        }
        dispatchTouchEvent(handleView, downTime, MotionEvent.ACTION_UP, startRawX + deltaX, rawY);

        waitForContainerWidth(coordinator, widthDp);
    }

    /** Dispatches a touch event at the given screen coordinates to {@code view}. */
    private static void dispatchTouchEvent(
            View view, long downTime, int action, float rawX, float rawY) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MotionEvent event =
                            MotionEvent.obtain(
                                    downTime,
                                    SystemClock.uptimeMillis(),
                                    action,
                                    rawX,
                                    rawY,
                                    /* metaState= */ 0);
                    view.dispatchTouchEvent(event);
                    event.recycle();
                });
    }

    /** Returns the width (in dp) of the View of {@link SidePanelContainerCoordinator}. */
    private static int getContainerWidthDp(SidePanelContainerCoordinatorImpl coordinator) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View containerView = coordinator.getView();
                    return ViewUtils.pxToDp(containerView.getContext(), containerView.getWidth());
                });
    }

    /**
     * Waits for the View of {@link SidePanelContainerCoordinator} to be {@code widthDp} wide,
     * allowing for rounding errors.
     */
    private static void waitForContainerWidth(
            SidePanelContainerCoordinatorImpl coordinator, int widthDp) {
        CriteriaHelper.pollUiThread(
                () -> {
                    View containerView = coordinator.getView();
                    int actualWidthDp =
                            ViewUtils.pxToDp(containerView.getContext(), containerView.getWidth());
                    return Math.abs(actualWidthDp - widthDp) <= WIDTH_TOLERANCE_DP;
                },
                "The container View should be " + widthDp + "dp wide.");
    }

    /**
     * Changes the theme for the {@code currentActivity}.
     *
     * @param currentActivity The current {@link ChromeTabbedActivity}.
     * @return A {@link ChromeTabbedActivity} with the new theme.
     */
    private static ChromeTabbedActivity changeTheme(ChromeTabbedActivity currentActivity) {
        boolean isNightMode = ColorUtils.inNightMode(currentActivity);
        ChromeTabbedActivity activityInNewTheme =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.RESUMED,
                        () ->
                                ChromeNightModeTestUtils.setUpNightModeForChromeActivity(
                                        !isNightMode));
        assertNotEquals(isNightMode, ColorUtils.inNightMode(activityInNewTheme));
        return activityInNewTheme;
    }

    /**
     * Waits for the View of {@link SidePanelContainerCoordinator} to have non-zero width.
     *
     * @return The View as returned by {@link SidePanelContainerCoordinatorImpl#getView()}.
     */
    private static ViewGroup waitForContainerViewOpen(
            SidePanelContainerCoordinatorImpl coordinator) {
        View containerView = ThreadUtils.runOnUiThreadBlocking(coordinator::getView);
        assertTrue(containerView instanceof ViewGroup);

        CriteriaHelper.pollUiThread(
                () -> containerView.isShown() && containerView.getWidth() > 0,
                "The container View should have been attached and laid out.");
        return (ViewGroup) containerView;
    }

    /** Waits for the View of {@link SidePanelContainerCoordinator} to be detached. */
    private static void waitForContainerViewClose(SidePanelContainerCoordinatorImpl coordinator) {
        View containerView = ThreadUtils.runOnUiThreadBlocking(coordinator::getView);

        CriteriaHelper.pollUiThread(
                () -> containerView.getParent() == null,
                "The container View should have been detached.");
    }

    /**
     * Waits for the browser control container to be resized to accommodate the open side panel,
     * i.e. for the two to fit within the window width.
     *
     * <p>Without animations, the side panel container is laid out synchronously when the side panel
     * opens, but the browser control container is only re-laid out in a later layout pass.
     * Interacting with the toolbar before that pass can race with the relayout, e.g. turning a tap
     * on the tab switcher button into a long press. See crbug.com/562893806.
     */
    private static void waitForBrowserControlContainerWidth(
            SidePanelContainerCoordinatorImpl coordinator) {
        Activity activity =
                ThreadUtils.runOnUiThreadBlocking(() -> getActivity(coordinator.getView()));
        @Px
        int sidePanelWidth =
                ThreadUtils.runOnUiThreadBlocking(() -> coordinator.getView().getWidth());
        CriteriaHelper.pollUiThread(
                () -> {
                    int controlContainerWidth = getBrowserControlContainer(activity).getWidth();
                    return controlContainerWidth > 0
                            && controlContainerWidth + sidePanelWidth <= getWindowWidth(activity);
                },
                "Browser control container isn't resized to accommodate side panel.");
    }

    private static Activity getActivity(View view) {
        Activity activity = ContextUtils.activityFromContext(view.getContext());
        assertNotNull(activity);
        return activity;
    }

    private static String getTabTitleInContentView(SidePanelContainerCoordinatorImpl coordinator) {
        View containerView = ThreadUtils.runOnUiThreadBlocking(coordinator::getContentView);
        TextView titleView = containerView.findViewById(R.id.tab_title);
        return titleView.getText().toString();
    }

    private static View getBrowserControlContainer(Activity activity) {
        View browserControlContainer =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> activity.findViewById(org.chromium.chrome.R.id.control_container));
        assertNotNull(browserControlContainer);
        return browserControlContainer;
    }

    private static @Px int getWindowWidth(Activity activity) {
        return WindowMetricsCalculator.getOrCreate()
                .computeCurrentWindowMetrics(activity)
                .getBounds()
                .width();
    }
}
