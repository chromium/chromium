// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.edge_to_edge;

import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.nullValue;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.content.res.Configuration;
import android.graphics.Color;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.WindowInsetsController;

import androidx.core.graphics.Insets;
import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.ExternalResource;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.layouts.Layout.Orientation;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.FullscreenManagerTestUtils;
import org.chromium.chrome.browser.hub.HubContainerView;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.status_indicator.StatusIndicatorCoordinator;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerImpl;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils.TopScalpPageLoadState;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabClosingCondition;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.chrome.test.util.browser.ThemeTestUtils;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.content_public.browser.test.util.UiUtils;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.UiSwitches;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.ui.test.util.RenderTestRule.Component;
import org.chromium.ui.test.util.RenderTestRule.Corpus;

import java.io.IOException;
import java.util.concurrent.atomic.AtomicReference;

@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Testing startup behavior")
@Restriction({DeviceFormFactor.PHONE, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
@MinAndroidSdkLevel(Build.VERSION_CODES.R)
@EnableFeatures(ChromeFeatureList.DRAW_CUTOUT_EDGE_TO_EDGE)
public class EdgeToEdgeInstrumentationTest {

    @Rule(order = 0)
    public final ExternalResource mOverrideNavBarRule =
            new ExternalResource() {
                @Override
                protected void before() {
                    // Must be set before mActivityTestRule launches ChromeTabbedActivity so
                    // startup eligibility histograms and EdgeToEdgeController creation observe
                    // gesture navigation even on 3-button-nav emulators (Android 11 & 12).
                    EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(false);
                }
            };

    @Rule(order = 1)
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule
    public final RenderTestRule renderTestRule =
            new RenderTestRule.Builder()
                    .setBugComponent(Component.UI_BROWSER_MOBILE_EDGE_TO_EDGE)
                    .setCorpus(Corpus.ANDROID_RENDER_TESTS_PUBLIC)
                    .setRevision(2)
                    .build();

    private static final String TEST_AUTO_PAGE =
            "/chrome/test/data/android/edge_to_edge/viewport-fit-auto.html";
    private static final String TEST_COVER_PAGE =
            "/chrome/test/data/android/edge_to_edge/viewport-fit-cover.html";
    private static final String TEST_COVER_DARK_THEME_LIGHT_BG_PAGE =
            "/chrome/test/data/android/edge_to_edge/viewport-fit-cover-dark-theme-light-bg.html";
    private static final String TEST_CONTAIN_PAGE =
            "/chrome/test/data/android/edge_to_edge/viewport-fit-contain.html";

    private EdgeToEdgeControllerImpl mEdgeToEdgeController;

    private EmbeddedTestServer mTestServer;
    private ChromeTabbedActivity mActivity;
    private WebPageStation mPage;

    // Declare the watcher before the app launches.
    HistogramWatcher mEligibleHistograms =
            HistogramWatcher.newBuilder()
                    .expectBooleanRecord("Android.EdgeToEdge.Eligible2.OnCreateController", true)
                    .expectNoRecords("Android.EdgeToEdge.IneligibilityReason2.OnCreateController")
                    .build();

    HistogramWatcher mTopEligibleHistograms =
            HistogramWatcher.newBuilder()
                    .expectBooleanRecord("Android.EdgeToEdge.Top.Eligible", true)
                    .expectNoRecords("Android.EdgeToEdge.Top.IneligibilityReason")
                    .build();

    @Before
    public void setUp() {
        mActivityTestRule.getEmbeddedTestServerRule().setServerPort(12345);
        mTestServer = mActivityTestRule.getTestServer();
        mPage = mActivityTestRule.startOnBlankPage();
        mActivity = mPage.getActivity();
        assertNotNull(mActivity);

        CriteriaHelper.pollUiThread(
                () -> {
                    mEdgeToEdgeController =
                            (EdgeToEdgeControllerImpl)
                                    mActivity.getEdgeToEdgeControllerSupplierForTesting().get();
                    return mEdgeToEdgeController != null;
                },
                "Couldn't get the EdgeToEdgeController during setUp!");
        assertFalse(
                "Setup error, all tests start not opted into edge-to-edge!",
                mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    @After
    public void tearDown() {
        ActivityTestUtils.clearActivityOrientation(mActivity);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NtpCustomizationConfigManager.getInstance().resetForTesting();
                });
    }

    /** Puts the screen ToEdge by loading a page that has the appropriate HTML. */
    void goToEdge() {
        mPage = mPage.loadWebPageProgrammatically(mTestServer.getURL(TEST_COVER_PAGE));
        waitUntilOptedIntoEdgeToEdge();
        assertTrue("Helper goToEdge failed to go ToEdge", mEdgeToEdgeController.isDrawingToEdge());
        assertTrue(
                "Helper goToEdge failed to opt into EdgeToEdge",
                mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    /** Puts the screen ToNormal by loading a page that has the appropriate HTML. */
    void optOutOfToEdge() {
        mPage = mPage.loadWebPageProgrammatically(mTestServer.getURL(TEST_AUTO_PAGE));
        waitUntilNotOptedIntoEdgeToEdge();
        assertFalse(
                "Helper optOutOfToEdge failed to stop opting into E2E",
                mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    void loadSafeAreaConstrainPage() {
        mPage = mPage.loadWebPageProgrammatically(mTestServer.getURL(TEST_CONTAIN_PAGE));
        waitUntilNotOptedIntoEdgeToEdge();
        assertFalse(
                "Helper loadSafeAreaConstrainPage failed to stop opting into E2E",
                mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
        assertTrue(
                "Safe area constraint should be set for contain pages.",
                mEdgeToEdgeController.getHasSafeAreaConstraintForTesting());
    }

    void waitUntilOptedIntoEdgeToEdge() {
        CriteriaHelper.pollUiThread(() -> mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    void waitUntilNotOptedIntoEdgeToEdge() {
        CriteriaHelper.pollUiThread(() -> !mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    /** Rotates the device to the given orientation. */
    void rotate(int targetOrientation) {
        ActivityTestUtils.rotateActivityToOrientation(mActivity, targetOrientation);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivity.getResources().getConfiguration().orientation,
                            is(targetOrientation));
                });
    }

    /** Activates the Edge To Edge ability to draw under System Bars. */
    void activateFeatureToEdge() {
        // Trigger lazy activation of the ability to draw under System Bars.
        goToEdge();
    }

    /** Tests a failure case when rotating while ToNormal after going ToEdge. */
    @Test
    @MediumTest
    // Bots <= VERSION_CODES.S use 3-button nav bar, which moves to the side in landscape and
    // leaves bottomInset == 0 (disallowing the bottom chin). See crbug.com/352402600.
    @MinAndroidSdkLevel(Build.VERSION_CODES.S_V2)
    public void testRotationToLandscape_WhileNotOptedIntoE2E() {
        // We must activate ToEdge to test the closure capturing the local toEdge value instead of
        // the updated private member and passing that to adjustEdges.
        activateFeatureToEdge();
        optOutOfToEdge();
        assertEquals(
                "This test should start in portrait orientation!",
                Orientation.PORTRAIT,
                mActivity.getResources().getConfiguration().orientation);

        int targetOrientation = Configuration.ORIENTATION_LANDSCAPE;
        rotate(targetOrientation);

        assertNotOptedIntoEdgeToEdge();
        assertDrawingToEdge();
    }

    @Test
    @MediumTest
    public void testRotationToLandscape_WhileOptedIntoE2E() {
        activateFeatureToEdge();
        assertEquals(
                "This test should start in portrait orientation!",
                Orientation.PORTRAIT,
                mActivity.getResources().getConfiguration().orientation);

        int targetOrientation = Configuration.ORIENTATION_LANDSCAPE;
        rotate(targetOrientation);

        assertOptedIntoEdgeToEdge();
        assertDrawingToEdge();
    }

    @Test
    @MediumTest
    public void testRotationToPortrait_WhileNotOptedIntoE2E() {
        activateFeatureToEdge();
        rotate(Configuration.ORIENTATION_LANDSCAPE);
        optOutOfToEdge();

        int targetOrientation = Configuration.ORIENTATION_PORTRAIT;
        rotate(targetOrientation);

        assertNotOptedIntoEdgeToEdge();
        assertDrawingToEdge();
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/455479243")
    public void testRotationToPortrait_WhileOptedIntoE2E() {
        activateFeatureToEdge();
        rotate(Configuration.ORIENTATION_LANDSCAPE);

        int targetOrientation = Configuration.ORIENTATION_PORTRAIT;
        rotate(targetOrientation);

        assertOptedIntoEdgeToEdge();
        assertDrawingToEdge();
    }

    @Test
    @MediumTest
    public void testFloatingSnackbar() throws InterruptedException {
        activateFeatureToEdge();
        optOutOfToEdge();
        var snackbarManager = mActivity.getSnackbarManager();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    snackbarManager.showSnackbar(
                            Snackbar.make(
                                    "Test",
                                    new SnackbarManager.SnackbarController() {},
                                    Snackbar.TYPE_PERSISTENT,
                                    Snackbar.UMA_TEST_SNACKBAR));
                });

        UiUtils.settleDownUI(InstrumentationRegistry.getInstrumentation());
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/41492043")
    public void testUnfold() {
        activateFeatureToEdge();
        assertEquals(
                "This test should start in portrait orientation!",
                Orientation.PORTRAIT,
                mActivity.getResources().getConfiguration().orientation);

        // Set 3-button mode to simulate switching to a tablet.
        // Using a mocked static EdgeToEdgeControllerFactory#isSupportedConfiguration would be
        // better but they are not supported on Android by Mockito.
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);

        // Use an orientation change to trigger new insets.
        int targetOrientation = Configuration.ORIENTATION_LANDSCAPE;
        rotate(targetOrientation);
        assertFalse(
                "Should exit ToEdge when device no longer supported",
                mEdgeToEdgeController.isDrawingToEdge());
    }

    @Test
    @MediumTest
    public void testEligibleHistogramRecord() {
        UserActionTester userActionTester = new UserActionTester();
        activateFeatureToEdge();

        Assert.assertTrue(
                "User action is not recorded",
                userActionTester.getActions().contains("MobilePageLoadedWithToEdge"));
        mEligibleHistograms.assertExpected("Incorrect histogram recordings");
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopEdgeToEdge_PageLoadMetrics() {
        mTopEligibleHistograms.assertExpected("Incorrect top eligibility histogram recordings");
        UserActionTester userActionTester = new UserActionTester();
        try {
            var watcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.EdgeToEdge.TopScalp.PageLoadState",
                            TopScalpPageLoadState.OPTED_IN_SCROLLABLE_SCALP);
            goToEdge();
            watcher.assertExpected();
            Assert.assertTrue(
                    "MobilePageLoadedWithTopToEdge should be recorded on viewport-fit=cover"
                            + " page load",
                    userActionTester.getActions().contains("MobilePageLoadedWithTopToEdge"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testNavigationBarColor() {
        optOutOfToEdge();

        goToEdge();
        assertEquals(
                "Navigation bar should be transparent in edge to edge.",
                Color.TRANSPARENT,
                mActivity.getWindow().getNavigationBarColor());

        optOutOfToEdge();
        assertEquals(
                "Navigation bar should stay transparent for the bottom chin even when not"
                        + "opted in.",
                Color.TRANSPARENT,
                mActivity.getWindow().getNavigationBarColor());
        assertNavigationBarColor(mActivityTestRule.getActivityTab().getBackgroundColor());

        RegularTabSwitcherStation tabSwitcher = mPage.openRegularTabSwitcher();
        assertEquals(
                "Should still be drawing toEdge in the Tab Switcher.",
                Color.TRANSPARENT,
                mActivity.getWindow().getNavigationBarColor());

        mPage = tabSwitcher.leaveHubToPreviousTabViaBack(WebPageStation.newBuilder());
        assertEquals(
                "Should stay toEdge upon leaving the Tab Switcher.",
                Color.TRANSPARENT,
                mActivity.getWindow().getNavigationBarColor());
        assertNavigationBarColor(mPage.getTab().getBackgroundColor());
    }

    @Test
    @MediumTest
    public void testSafeAreaConstraint() {
        loadSafeAreaConstrainPage();

        int bottomInsets = mEdgeToEdgeController.getBottomInsetPx();
        int bottomControlsMinHeight =
                mActivity
                        .getRootUiCoordinatorForTesting()
                        .getBottomControlsStackerForTesting()
                        .getTotalMinHeight();
        assertEquals(
                "Bottom controls min height should be set as the height of the bottom insets.",
                bottomInsets,
                bottomControlsMinHeight);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    // With Controls in Browser, the bottom chin is drawn by its Android view, so it would be in the
    // rendered view hierarchy and not match the golden.
    @DisableFeatures({ChromeFeatureList.HOME_BUTTON_REMOVAL, ChromeFeatureList.CONTROLS_IN_BROWSER})
    @CommandLineFlags.Add(UiSwitches.ENABLE_EDGE_TO_EDGE_DEBUG_LAYERS)
    public void testPadWithEdgeToEdgeLayout() throws IOException {
        testPadWithEdgeToEdgeLayoutImpl("e2e-everywhere-no-bottom-padding_v1");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR})
    @CommandLineFlags.Add(UiSwitches.ENABLE_EDGE_TO_EDGE_DEBUG_LAYERS)
    public void testPadWithEdgeToEdgeLayout_NoBottomBar() throws IOException {
        testPadWithEdgeToEdgeLayoutImpl("e2e-everywhere-no-bottom-padding-no-bottom-bar");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @EnableFeatures({ChromeFeatureList.HOME_BUTTON_REMOVAL + ":keep_home_button_on_ntp/true"})
    @DisableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR})
    @CommandLineFlags.Add(UiSwitches.ENABLE_EDGE_TO_EDGE_DEBUG_LAYERS)
    public void testPadWithEdgeToEdgeLayout_withHomeButtonRemovalKeepOnNtp() throws IOException {
        testPadWithEdgeToEdgeLayoutImpl(
                "e2e-everywhere-no-bottom-padding-with-home-button-removal_v1");
    }

    private void testPadWithEdgeToEdgeLayoutImpl(String goldenId) throws IOException {
        goToEdge();
        assertDrawingToEdge();

        Insets appliedPadding = mEdgeToEdgeController.getAppliedContentViewPaddingForTesting();
        assertEquals("Bottom padding is 0 when drawing to edge.", 0, appliedPadding.bottom);
        assertNotEquals(
                "Top padding is not 0, but should be handled with e2e layout.",
                0,
                appliedPadding.top);

        // Padding is verified by the debug layer for e2e layout in render golden's result.
        // Expect to see a magenta color block on top of the toolbar.
        renderTestRule.render(mActivity.findViewById(android.R.id.content), goldenId);
    }

    private void assertOptedIntoEdgeToEdge() {
        assertTrue(
                "Rotation did not preserve E2E opt-in setting",
                mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    private void assertNotOptedIntoEdgeToEdge() {
        assertFalse(
                "Rotation did not preserve E2E opt-out setting",
                mEdgeToEdgeController.isPageOptedIntoEdgeToEdge());
    }

    private void assertDrawingToEdge() {
        CriteriaHelper.pollUiThread(
                () -> mEdgeToEdgeController.isDrawingToEdge(),
                "Rotation did not preserve ToEdge setting. The device should still be drawing"
                        + " ToEdge for the bottom chin.");
    }

    private void assertNavigationBarColor(int color) {
        CriteriaHelper.pollUiThread(
                () ->
                        color
                                == mActivity
                                        .getEdgeToEdgeManager()
                                        .getEdgeToEdgeSystemBarColorHelper()
                                        .getNavigationBarColor());
    }

    /**
     * Verifies that when the edge-to-edge top scalp draws the status bar area, a scrim that affects
     * the status bar is not also blended into the status bar color. The scrim view already draws
     * over the scalp, so blending would darken it twice.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalp_statusBarScrimNotBlendedIntoStatusBarColor() {
        assertTrue(
                "Top edge-to-edge (top scalp) should be enabled for this test.",
                EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                        && EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity));
        optOutOfToEdge();

        RootUiCoordinator rootUiCoordinator = mActivity.getRootUiCoordinatorForTesting();
        StatusBarColorController statusBarColorController =
                rootUiCoordinator.getStatusBarColorController();
        ScrimManager scrimManager = rootUiCoordinator.getScrimManager();
        View anchorView = mActivity.findViewById(R.id.compositor_view_holder);

        int unscrimmedStatusBarColor =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mActivity
                                        .getEdgeToEdgeManager()
                                        .getEdgeToEdgeSystemBarColorHelper()
                                        .getStatusBarColor());

        PropertyModel scrimModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel model =
                                    new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                                            .with(ScrimProperties.ANCHOR_VIEW, anchorView)
                                            .with(
                                                    ScrimProperties.SHOW_IN_FRONT_OF_ANCHOR_VIEW,
                                                    true)
                                            .with(ScrimProperties.AFFECTS_STATUS_BAR, true)
                                            .build();
                            scrimManager.showScrim(model);
                            scrimManager.forceAnimationToFinish(model);
                            return model;
                        });

        try {
            CriteriaHelper.pollUiThread(
                    () -> {
                        Integer scrimStatusBarColor =
                                scrimManager.getStatusBarColorSupplier().get();
                        boolean isScrimStatusBarColorApplied =
                                scrimStatusBarColor != null
                                        && scrimStatusBarColor != Color.TRANSPARENT;
                        Criteria.checkThat(isScrimStatusBarColorApplied, is(true));
                        Criteria.checkThat(
                                statusBarColorController.getScrimColorForTesting(),
                                is(scrimStatusBarColor));
                    });

            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            assertEquals(
                                    "Scrim should not be blended into the status bar color when"
                                            + " the top scalp draws the status bar area.",
                                    unscrimmedStatusBarColor,
                                    mActivity
                                            .getEdgeToEdgeManager()
                                            .getEdgeToEdgeSystemBarColorHelper()
                                            .getStatusBarColor()));
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            scrimManager.hideScrim(
                                    scrimModel, /* animate= */ false, /* duration= */ 0));
        }
    }

    /**
     * Verifies that when EDGE_TO_EDGE_TOP_INSET is enabled, navigating from an NTP with a
     * customized background theme (where top edge-to-edge is active) to a standard web page
     * properly transitions isDrawingToTopEdge to false without displacing browser controls.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopEdgeToEdge_restoresAfterNtpNavigation() {
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        NtpCustomizationConfigManager.getInstance()
                                .setBackgroundTypeForTesting(NtpBackgroundType.CHROME_COLOR);
                    });
            mActivityTestRule.loadUrl("chrome-native://newtab/");
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    });

            mActivityTestRule.loadUrl(mTestServer.getURL(TEST_AUTO_PAGE));
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(false));
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        NtpCustomizationConfigManager.getInstance().resetForTesting();
                    });
        }
    }

    /**
     * Verifies that when top edge-to-edge is enabled, switching directly from a
     * customized-background NTP tab (where TOP_SCALP is hidden and control container topMargin is
     * 0) back to an already-loaded viewport-fit=cover tab (where TOP_SCALP is scrollable and
     * onControlsOffsetChanged does not fire) restores the control container's topMargin so the
     * toolbar does not overlap the status bar.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopEdgeToEdge_controlContainerTopMarginRestoredOnDirectTabSwitch() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NtpCustomizationConfigManager.getInstance()
                            .setBackgroundTypeForTesting(NtpBackgroundType.CHROME_COLOR);
                });

        // 1. Load an opted-in viewport-fit=cover web page in the initial tab.
        mPage = mPage.loadWebPageProgrammatically(mTestServer.getURL(TEST_COVER_PAGE));
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    Criteria.checkThat(
                            mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge(), is(false));
                });
        int systemTopInset =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mEdgeToEdgeController.getSystemTopInsetPx());
        assertTrue("Expected positive systemTopInset on phone", systemTopInset > 0);

        View controlContainer =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.findViewById(R.id.control_container));
        View toolbar =
                ThreadUtils.runOnUiThreadBlocking(() -> mActivity.findViewById(R.id.toolbar));
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            ((MarginLayoutParams) controlContainer.getLayoutParams()).topMargin,
                            is(systemTopInset));
                    Criteria.checkThat(toolbar.getPaddingTop(), is(0));
                });

        // 2. Open a new customized-background NTP tab on top; TOP_SCALP hides and topMargin
        // becomes 0 while internal toolbar padding handles the status bar inset.
        mPage.openNewTabFast();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge(), is(true));
                    Criteria.checkThat(
                            ((MarginLayoutParams) controlContainer.getLayoutParams()).topMargin,
                            is(0));
                    Criteria.checkThat(toolbar.getPaddingTop(), is(systemTopInset));
                });

        // 3. Close the customized NTP tab directly (without entering the Tab Switcher Hub) so the
        // already-loaded viewport-fit=cover tab becomes active without an offset delta.
        ChromeTriggers.closeCurrentTabTo(mActivity)
                .waitFor(new TabClosingCondition(mActivity::getCurrentTabModel));
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge(), is(false));
                    Criteria.checkThat(
                            ((MarginLayoutParams) controlContainer.getLayoutParams()).topMargin,
                            is(systemTopInset));
                    Criteria.checkThat(toolbar.getPaddingTop(), is(0));
                });
    }

    /**
     * Verifies that showing StatusIndicator on a customized-background NTP exits full top
     * edge-to-edge cleanly so StatusIndicator, TopControlsStacker, Toolbar, and NewTabPage top
     * insets stay synchronized and restore when hidden.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopEdgeToEdge_customNtpWithStatusIndicator() {
        TabbedRootUiCoordinator.setDisableTopControlsAnimationsForTesting(true);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        NtpCustomizationConfigManager.getInstance()
                                .onBackgroundDataChanged(
                                        new NtpBackgroundDataColor(
                                                PlatformType.ANDROID,
                                                NtpThemeColorId.NTP_COLORS_BLUE,
                                                /* isChromeColorDailyRefreshEnabled= */ false),
                                        /* shouldNotifySyncedThemeManager= */ false));

        Tab tab = mPage.loadNativeNtp().getTab();
        NewTabPage ntp = ThreadUtils.runOnUiThreadBlocking(() -> (NewTabPage) tab.getNativePage());

        int systemTopInset =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mEdgeToEdgeController.getSystemTopInsetPx());
        int toolbarHeightNoShadow =
                mActivity.getResources().getDimensionPixelSize(R.dimen.toolbar_height_no_shadow);
        int expectedBaseStartOffset =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.ntp_search_box_transition_start_offset);
        assertTrue("Expected positive status bar top inset on phone", systemTopInset > 0);

        View controlContainer = mActivity.findViewById(R.id.control_container);
        View toolbarView = mActivity.findViewById(R.id.toolbar);
        View ntpRootView = ntp.getView();
        View ntpContentLayout = ntpRootView.findViewById(R.id.ntp_content);
        StatusIndicatorCoordinator statusIndicatorCoordinator =
                ((TabbedRootUiCoordinator) mActivity.getRootUiCoordinatorForTesting())
                        .getStatusIndicatorCoordinatorForTesting();
        assertNotNull(statusIndicatorCoordinator);

        // 1. Initial customized NTP draws full top edge-to-edge.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    Criteria.checkThat(
                            mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge(), is(true));
                    Criteria.checkThat(toolbarView.getPaddingTop(), is(systemTopInset));
                    Criteria.checkThat(
                            ntpContentLayout.getPaddingTop(),
                            is(toolbarHeightNoShadow + systemTopInset));
                    Criteria.checkThat(
                            ntp.getNewTabPageCoordinator()
                                    .getCurrentNtpFakeSearchBoxTransitionStartOffset(),
                            is(expectedBaseStartOffset + systemTopInset));
                    Criteria.checkThat(
                            ((ViewGroup.MarginLayoutParams) controlContainer.getLayoutParams())
                                    .topMargin,
                            is(0));
                    Criteria.checkThat(
                            ((ViewGroup.MarginLayoutParams) ntpRootView.getLayoutParams())
                                    .topMargin,
                            is(0));
                });

        // 2. Showing StatusIndicator clears NTP/toolbar internal top padding while top scalp +
        // StatusIndicator offset controlContainer and NTP root view.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        statusIndicatorCoordinator.show(
                                "No connection", null, Color.BLACK, Color.WHITE, Color.WHITE));
        CriteriaHelper.pollUiThread(
                () -> {
                    View statusIndicator = mActivity.findViewById(R.id.status_indicator);
                    Criteria.checkThat(statusIndicator != null, is(true));
                    Criteria.checkThat(statusIndicator.getVisibility(), is(View.VISIBLE));
                    int indicatorHeight = statusIndicator.getHeight();
                    Criteria.checkThat(indicatorHeight > 0, is(true));
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(false));
                    Criteria.checkThat(
                            mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge(), is(false));
                    Criteria.checkThat(
                            Math.round(statusIndicator.getTranslationY()), is(systemTopInset));
                    Criteria.checkThat(
                            ((ViewGroup.MarginLayoutParams) controlContainer.getLayoutParams())
                                    .topMargin,
                            is(systemTopInset + indicatorHeight));
                    Criteria.checkThat(
                            ((ViewGroup.MarginLayoutParams) ntpRootView.getLayoutParams())
                                    .topMargin,
                            is(systemTopInset + indicatorHeight));
                    Criteria.checkThat(toolbarView.getPaddingTop(), is(0));
                    Criteria.checkThat(ntpContentLayout.getPaddingTop(), is(toolbarHeightNoShadow));
                    Criteria.checkThat(
                            ntp.getNewTabPageCoordinator()
                                    .getCurrentNtpFakeSearchBoxTransitionStartOffset(),
                            is(expectedBaseStartOffset));
                });

        // 3. Hiding StatusIndicator restores full top edge-to-edge on the NTP.
        ThreadUtils.runOnUiThreadBlocking(() -> statusIndicatorCoordinator.hide());
        CriteriaHelper.pollUiThread(
                () -> {
                    View statusIndicator = mActivity.findViewById(R.id.status_indicator);
                    Criteria.checkThat(statusIndicator != null, is(true));
                    Criteria.checkThat(statusIndicator.getVisibility(), is(View.GONE));
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    Criteria.checkThat(
                            mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge(), is(true));
                    Criteria.checkThat(
                            ((ViewGroup.MarginLayoutParams) controlContainer.getLayoutParams())
                                    .topMargin,
                            is(0));
                    Criteria.checkThat(
                            ((ViewGroup.MarginLayoutParams) ntpRootView.getLayoutParams())
                                    .topMargin,
                            is(0));
                    Criteria.checkThat(toolbarView.getPaddingTop(), is(systemTopInset));
                    Criteria.checkThat(
                            ntpContentLayout.getPaddingTop(),
                            is(toolbarHeightNoShadow + systemTopInset));
                    Criteria.checkThat(
                            ntp.getNewTabPageCoordinator()
                                    .getCurrentNtpFakeSearchBoxTransitionStartOffset(),
                            is(expectedBaseStartOffset + systemTopInset));
                });
    }

    /**
     * Verifies that exiting the Tab Switcher (Hub) into a customized-background NTP under the
     * refactor-only top inset configuration keeps HubContainerView's topMargin at 0 while the root
     * content view retains system top padding during the Hub hide transition, and applies top
     * edge-to-edge once Hub finishes hiding.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/false")
    public void testTopInset_hubToCustomNtpDoesNotDoublePadDuringHide() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        NtpCustomizationConfigManager.getInstance()
                                .onBackgroundDataChanged(
                                        new NtpBackgroundDataColor(
                                                PlatformType.ANDROID,
                                                NtpThemeColorId.NTP_COLORS_BLUE,
                                                /* isChromeColorDailyRefreshEnabled= */ false),
                                        /* shouldNotifySyncedThemeManager= */ false));

        RegularNewTabPageStation ntpPage = mPage.loadNativeNtp();
        int systemTopInset =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mEdgeToEdgeController.getSystemTopInsetPx());
        assertTrue("Expected positive status bar top inset on phone", systemTopInset > 0);

        View contentView = ThreadUtils.runOnUiThreadBlocking(() -> mActivity.getContentView());
        View toolbarView =
                ThreadUtils.runOnUiThreadBlocking(() -> mActivity.findViewById(R.id.toolbar));

        // 1. Customized NTP draws to top edge: root content view has no top padding, toolbar does.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    Criteria.checkThat(contentView.getPaddingTop(), is(0));
                    Criteria.checkThat(toolbarView.getPaddingTop(), is(systemTopInset));
                });

        // 2. Enter Hub: root content view restores top padding and HubContainerView has 0 margin.
        RegularTabSwitcherStation tabSwitcher = ntpPage.openRegularTabSwitcher();
        HubContainerView hubContainerView =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mActivity
                                        .getHubManagerSupplierForTesting()
                                        .get()
                                        .getHubController()
                                        .getContainerView());
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mActivity.getActivityTabProvider().get(), nullValue());
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(false));
                    Criteria.checkThat(contentView.getPaddingTop(), is(systemTopInset));
                    Criteria.checkThat(toolbarView.getPaddingTop(), is(0));
                    Criteria.checkThat(
                            ((MarginLayoutParams) hubContainerView.getLayoutParams()).topMargin,
                            is(0));
                });

        // 3. Verify Hub hide start keeps root top padding active and HubContainerView/toolbar
        // unpadded even after ActivityTabProvider switches to the NTP.
        AtomicReference<Runnable> verifyHideState = new AtomicReference<>();
        LayoutStateObserver observer =
                new LayoutStateObserver() {
                    @Override
                    public void onStartedHiding(@LayoutType int layoutType) {
                        if (layoutType != LayoutType.HUB) return;
                        boolean activeTabNonNull = mActivity.getActivityTabProvider().get() != null;
                        boolean drawingToTopEdge = mEdgeToEdgeController.isDrawingToTopEdge();
                        int hubTopMargin =
                                ((MarginLayoutParams) hubContainerView.getLayoutParams()).topMargin;
                        int contentPaddingTop = contentView.getPaddingTop();
                        int toolbarPaddingTop = toolbarView.getPaddingTop();
                        verifyHideState.set(
                                () -> {
                                    assertTrue(activeTabNonNull);
                                    assertFalse(drawingToTopEdge);
                                    assertEquals(0, hubTopMargin);
                                    assertEquals(systemTopInset, contentPaddingTop);
                                    assertEquals(0, toolbarPaddingTop);
                                });
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.getLayoutManager().addObserver(observer));
        try {
            tabSwitcher.selectTabAtIndex(0, RegularNewTabPageStation.newNativeNtpBuilder());
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mActivity.getLayoutManager().removeObserver(observer));
        }

        assertNotNull("Expected onStartedHiding(HUB) to fire.", verifyHideState.get());
        verifyHideState.get().run();

        // 4. After Hub finishes hiding, customized NTP draws to the top edge again.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    Criteria.checkThat(contentView.getPaddingTop(), is(0));
                    Criteria.checkThat(toolbarView.getPaddingTop(), is(systemTopInset));
                });
    }

    /**
     * Verifies that on a viewport-fit=cover page with a dark theme-color and light page background,
     * scrolling top browser controls and the top scalp off-screen updates status bar icon contrast
     * to dark icons without changing the top scalp fill color, and scrolling back restores light
     * icons.
     */
    @Test
    @MediumTest
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_MINIMUM_SHOW_DURATION)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    // TODO(crbug.com/489060623): Update when FullscreenManagerTestUtils supports scroll snap
    // animation.
    @DisableFeatures(ChromeFeatureList.BROWSER_CONTROLS_SCROLL_SNAP_ANIMATION)
    public void testTopScalp_viewportFitCover_statusBarIconContrastOnScrollOff() throws Exception {
        assertTrue(
                "Top edge-to-edge (top scalp) should be enabled for this test.",
                EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                        && EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity));
        ThreadUtils.runOnUiThreadBlocking(
                TabStateBrowserControlsVisibilityDelegate::disablePageLoadDelayForTests);
        FullscreenManagerTestUtils.disableBrowserOverrides();

        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL(TEST_COVER_DARK_THEME_LIGHT_BG_PAGE));
        Tab tab = mPage.getTab();

        ThemeTestUtils.waitForThemeColor(mActivity, Color.BLACK);
        EdgeToEdgeSystemBarColorHelper colorHelper =
                mActivity.getEdgeToEdgeManager().getEdgeToEdgeSystemBarColorHelper();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mEdgeToEdgeController.isDrawingToTopEdge(), is(true));
                    Criteria.checkThat(
                            TabBrowserControlsConstraintsHelper.getConstraints(tab),
                            is(BrowserControlsState.BOTH));
                    Criteria.checkThat(tab.getBackgroundColor(), is(Color.WHITE));
                    Criteria.checkThat(colorHelper.getStatusBarColor(), is(Color.BLACK));
                    checkLightStatusBarAppearance(/* expected= */ false);
                });

        // Scroll top controls and the top scalp completely off-screen: page background (#FFFFFF) is
        // exposed behind the status bar, so icons should flip to dark while scalp stays BLACK.
        FullscreenManagerTestUtils.waitForBrowserControlsToBeMoveable(
                mActivity, /* showControls= */ false);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(colorHelper.getStatusBarColor(), is(Color.BLACK));
                    checkLightStatusBarAppearance(/* expected= */ true);
                });

        // Scroll top controls and the top scalp back on-screen: light icons should be restored.
        FullscreenManagerTestUtils.scrollBrowserControls(mActivity, /* show= */ true);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(colorHelper.getStatusBarColor(), is(Color.BLACK));
                    checkLightStatusBarAppearance(/* expected= */ false);
                });
    }

    private void checkLightStatusBarAppearance(boolean expected) {
        WindowInsetsController controller =
                mActivity.getWindow().getDecorView().getWindowInsetsController();
        Criteria.checkThat(controller != null, is(true));
        Criteria.checkThat(
                (controller.getSystemBarsAppearance()
                                & WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS)
                        != 0,
                is(expected));
    }
}
