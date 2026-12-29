// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.system;

import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.content.res.Resources;
import android.graphics.Color;
import android.os.Build;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.core.content.ContextCompat;
import androidx.test.filters.LargeTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.logo.LogoUtils;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.toolbar.top.ToolbarLayout;
import org.chromium.chrome.browser.toolbar.top.ToolbarPhone;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.EdgeToEdgeTestUtils;
import org.chromium.chrome.test.util.OmniboxTestUtils;
import org.chromium.chrome.test.util.browser.ThemeTestUtils;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.content_public.browser.test.util.TestTouchUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.util.ColorUtils;

import java.util.function.Supplier;

/**
 * {@link StatusBarColorController} tests. There are additional status bar color tests in {@link
 * BrandColorTest}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class StatusBarColorControllerTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    private WebPageStation mPage;
    private @ColorInt int mScrimColor;
    private OmniboxTestUtils mOmniboxUtils;

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnBlankPage();
        mScrimColor = mPage.getActivity().getColor(R.color.default_scrim_color);
        mOmniboxUtils = new OmniboxTestUtils(mPage.getActivity());
    }

    /** Test that the status bar color is toggled when toggling incognito while in overview mode. */
    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    @DisabledTest(message = "crbug.com/353460498")
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testColorToggleIncognitoInTabSwitcher() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final @ColorInt int expectedOverviewStandardColor =
                ChromeColors.getPrimaryBackgroundColor(activity, false);
        final @ColorInt int expectedOverviewIncognitoColor =
                ChromeColors.getPrimaryBackgroundColor(activity, true);

        mActivityTestRule.loadUrlInNewTab(
                "about:blank", /* incognito= */ true, TabLaunchType.FROM_CHROME_UI);
        TabModelSelector tabModelSelector = activity.getTabModelSelector();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabModelSelector.selectModel(/* incognito= */ true);
                });
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.getLayoutManager().showLayout(LayoutType.HUB, /* animate= */ false);
                });

        waitForStatusBarColor(activity, expectedOverviewIncognitoColor);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabModelSelector.selectModel(/* incognito= */ false);
                });
        EdgeToEdgeTestUtils.assertStatusBarColor(activity, expectedOverviewStandardColor);
    }

    /**
     * Test that the default color (and not the active tab's brand color) is used in overview mode.
     */
    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testBrandColorIgnoredInTabSwitcher() throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final @ColorInt int expectedDefaultStandardColor =
                ChromeColors.getDefaultThemeColor(activity, false);

        String pageWithBrandColorUrl =
                mActivityTestRule
                        .getTestServer()
                        .getURL("/chrome/test/data/android/theme_color_test.html");
        mActivityTestRule.loadUrl(pageWithBrandColorUrl);
        ThemeTestUtils.waitForThemeColor(activity, Color.RED);
        waitForStatusBarColor(activity, Color.RED);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.getLayoutManager().showLayout(LayoutType.HUB, /* animate= */ false);
                });
        waitForStatusBarColor(activity, expectedDefaultStandardColor);
    }

    /** Test the color of status bar when used in NTP. */
    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    @DisabledTest(message = "https://issues.chromium.org/issues/341157444")
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testStatusBarColorNtp() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final @ColorInt int expectedColor =
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(activity);

        mPage.openNativeNtpInNewTabFast();

        // Scroll the toolbar up and let it pinned on top.
        scrollUpToolbarUntilPinnedAtTop(activity);
        waitForStatusBarColor(activity, expectedColor);
    }

    /** Test that the status indicator color is included in the color calculation correctly. */
    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testColorWithStatusIndicator() {
        final ChromeActivity activity = mActivityTestRule.getActivity();
        final StatusBarColorController statusBarColorController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getStatusBarColorController();
        final Supplier<Integer> statusBarColor = () -> getStatusBarColor(activity);
        final @ColorInt int initialColor = statusBarColor.get();

        // Initially, StatusBarColorController#getStatusBarColorWithoutStatusIndicator should return
        // the same color as the current status bar color.
        assertEquals(
                "Wrong initial value returned by #getStatusBarColorWithoutStatusIndicator().",
                initialColor,
                statusBarColorController.getStatusBarColorWithoutStatusIndicator());

        // Set a status indicator color.
        ThreadUtils.runOnUiThreadBlocking(
                () -> statusBarColorController.onStatusIndicatorColorChanged(Color.BLUE));

        assertEquals("Wrong status bar color.", Color.BLUE, statusBarColor.get().intValue());

        // StatusBarColorController#getStatusBarColorWithoutStatusIndicator should still return the
        // initial color.
        assertEquals(
                "Wrong value returned by #getStatusBarColorWithoutStatusIndicator().",
                initialColor,
                statusBarColorController.getStatusBarColorWithoutStatusIndicator());

        // Set scrim.
        updateCurrentScrimColor(statusBarColorController, .5f);

        // The resulting color should be a scrimmed version of the status bar color.
        assertEquals(
                "Wrong status bar color w/ scrim.",
                calculateScrimmedColor(Color.BLUE, .5f),
                statusBarColor.get().intValue());

        // Remove scrim.
        updateCurrentScrimColor(statusBarColorController, 0f);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Set the status indicator color to the default, i.e. transparent.
                    statusBarColorController.onStatusIndicatorColorChanged(Color.TRANSPARENT);
                });

        // Now, the status bar color should be back to the initial color.
        assertEquals(
                "Wrong status bar color after the status indicator color is set to default.",
                initialColor,
                statusBarColor.get().intValue());
    }

    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    public void testFocusAndScrollColors() {
        ChromeActivity activity = mActivityTestRule.getActivity();
        mPage = mPage.openWebPageInNewTab("about:blank");
        verifyFocusAndScrollColors(
                activity,
                R.color.omnibox_suggestion_dropdown_bg,
                R.color.toolbar_text_box_bg_color);

        mPage = mPage.openNewIncognitoTabFast().loadAboutBlank();
        verifyFocusAndScrollColors(
                activity,
                R.color.omnibox_dropdown_bg_incognito,
                R.color.omnibox_scrolled_bg_incognito);
    }

    /** Test that the theme color is cleared when the Omnibox gains focus. */
    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testBrandColorIgnoredWhenOmniboxIsFocused() throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final @ColorInt int expectedFocusedColor =
                ContextCompat.getColor(activity, R.color.omnibox_suggestion_dropdown_bg);

        String pageWithBrandColorUrl =
                mActivityTestRule
                        .getTestServer()
                        .getURL("/chrome/test/data/android/theme_color_test.html");
        mPage = mPage.loadWebPageProgrammatically(pageWithBrandColorUrl);
        ThemeTestUtils.waitForThemeColor(activity, Color.RED);
        waitForStatusBarColor(activity, Color.RED);

        mOmniboxUtils.requestFocus();
        mOmniboxUtils.waitAnimationsComplete();
        mOmniboxUtils.checkFocus(true);
        waitForStatusBarColor(activity, expectedFocusedColor);
        mOmniboxUtils.clearFocus();
        mOmniboxUtils.waitAnimationsComplete();
        waitForStatusBarColor(activity, Color.RED);
    }

    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    @DisabledTest(message = "crbug.com/458551111")
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testBrandColorIgnoredWhenOmniboxIsFocused_FeatureMatchToolbarColorEnabled()
            throws Exception {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final @ColorInt int expectedFocusedColor =
                ContextCompat.getColor(activity, R.color.omnibox_suggestion_dropdown_bg);

        String pageWithBrandColorUrl =
                mActivityTestRule
                        .getTestServer()
                        .getURL("/chrome/test/data/android/theme_color_test.html");
        mActivityTestRule.loadUrl(pageWithBrandColorUrl);
        ThemeTestUtils.waitForThemeColor(activity, Color.RED);
        mOmniboxUtils.waitAnimationsComplete();
        waitForStatusBarColor(activity, Color.RED);
        waitForStatusBarColorToMatchToolbarColor(activity);

        mOmniboxUtils.requestFocus();
        mOmniboxUtils.waitAnimationsComplete();
        waitForStatusBarColor(activity, expectedFocusedColor);
        waitForStatusBarColorToMatchToolbarColor(activity);
        mOmniboxUtils.clearFocus();
        mOmniboxUtils.waitAnimationsComplete();
        waitForStatusBarColor(activity, Color.RED);
        waitForStatusBarColorToMatchToolbarColor(activity);
    }

    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.PHONE}) // Status bar is always black on tablets
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testColorWithStatusIndicator_FeatureMatchToolbarColorEnabled() {
        final ChromeActivity activity = mActivityTestRule.getActivity();
        final StatusBarColorController statusBarColorController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getStatusBarColorController();
        final Supplier<Integer> statusBarColor = () -> getStatusBarColor(activity);
        final @ColorInt int initialColor = statusBarColor.get();

        // Initially, StatusBarColorController#getStatusBarColorWithoutStatusIndicator should return
        // the same color as the current status bar color.
        assertEquals(
                "Wrong initial value returned by #getStatusBarColorWithoutStatusIndicator().",
                initialColor,
                statusBarColorController.getStatusBarColorWithoutStatusIndicator());

        // Set a status indicator color.
        ThreadUtils.runOnUiThreadBlocking(
                () -> statusBarColorController.onStatusIndicatorColorChanged(Color.BLUE));

        assertEquals("Wrong status bar color.", Color.BLUE, statusBarColor.get().intValue());

        // StatusBarColorController#getStatusBarColorWithoutStatusIndicator should still return the
        // initial color.
        assertEquals(
                "Wrong value returned by #getStatusBarColorWithoutStatusIndicator().",
                initialColor,
                statusBarColorController.getStatusBarColorWithoutStatusIndicator());

        // Set scrim.
        updateCurrentScrimColor(statusBarColorController, .5f);

        assertEquals(
                "Wrong status bar color w/ scrim",
                calculateScrimmedColor(Color.BLUE, .5f),
                statusBarColor.get().intValue());

        // Remove scrim.
        updateCurrentScrimColor(statusBarColorController, 0f);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Set the status indicator color to the default, i.e. transparent.
                    statusBarColorController.onStatusIndicatorColorChanged(Color.TRANSPARENT);
                });

        // Now, the status bar color should be back to the initial color.
        assertEquals(
                "Wrong status bar color after the status indicator color is set to default.",
                initialColor,
                statusBarColor.get().intValue());
    }

    /** Test status bar color for Tab Strip Redesign Folio. */
    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testStatusBarColorForTabStripRedesignFolioTablet() {
        final ChromeActivity activity = mActivityTestRule.getActivity();
        final StatusBarColorController statusBarColorController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getStatusBarColorController();

        ThreadUtils.runOnUiThreadBlocking(() -> statusBarColorController.updateStatusBarColor());
        assertEquals(
                "Wrong value returned for Tab Strip Redesign Folio.",
                TabUiThemeUtil.getTabStripBackgroundColor(activity, false),
                getStatusBarColor(activity));
    }

    @Test
    @LargeTest
    @Feature({"StatusBar"})
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testStatusBarColorOnTabletDuringTabStripTransition() {
        final ChromeActivity activity = mActivityTestRule.getActivity();
        final StatusBarColorController statusBarColorController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getStatusBarColorController();
        statusBarColorController.setAllowToolbarColorOnTablets(true);

        @ColorInt
        int toolbarColor = mActivityTestRule.getActivity().getToolbarManager().getPrimaryColor();

        // We will invoke #onToolbarColorChanged() on a tablet that in turn invokes
        // #updateStatusBarColor() to assert that it sets |mToolbarColor| as expected. The status
        // bar should use |mToolbarColor| when the tab strip is hidden, and the tab strip background
        // color otherwise.

        // Assume that the tab strip is initially hidden.
        statusBarColorController.setTabStripHiddenOnTablet(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> statusBarColorController.onToolbarColorChanged(toolbarColor));
        assertEquals(
                "Status bar color on tablet should match the toolbar background when the tab strip"
                        + " is hidden.",
                toolbarColor,
                getStatusBarColor(activity));

        // Simulate an in-progress hide->show transition, where a scrim will be added on the status
        // bar.
        // TabStripHeightObserver#onHeightChanged() is expected to update the final strip visibility
        // state in StatusBarColorController for this transition once the control container margins
        // are updated and before the transition runs to completion.
        statusBarColorController.setTabStripHiddenOnTablet(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> statusBarColorController.setTabStripColorOverlay(toolbarColor, 0.5f));
        assertEquals(
                "Status bar color on tablet should use the tab strip transition scrim overlay"
                        + " during a strip transition.",
                ColorUtils.getColorWithOverlay(
                        TabUiThemeUtil.getTabStripBackgroundColor(activity, false),
                        toolbarColor,
                        0.5f),
                getStatusBarColor(activity));

        // Simulate transition completion by resetting the transition overlay state in
        // StatusBarColorController.
        ThreadUtils.runOnUiThreadBlocking(
                () -> statusBarColorController.setTabStripColorOverlay(Color.TRANSPARENT, 0f));
        assertEquals(
                "Status bar color on tablet should match the default tab strip background when the"
                        + " tab strip is visible.",
                TabUiThemeUtil.getTabStripBackgroundColor(activity, false),
                getStatusBarColor(activity));
    }

    /** Test status bar is always black in Automotive devices. */
    @Test
    @SmallTest
    @Feature({"StatusBar, Automotive Toolbar"})
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_AUTO)
    // TODO(crbug.com/428281352): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281352")
    public void testStatusBarBlackInAutomotive() {
        final ChromeActivity activity = mActivityTestRule.getActivity();
        assertEquals(
                "Status bar should always be black in automotive devices.",
                Color.BLACK,
                getStatusBarColor(activity));
    }

    private int calculateScrimmedColor(@ColorInt int color, float fraction) {
        return ColorUtils.overlayColor(color, mScrimColor, fraction);
    }

    private void waitForStatusBarColor(ChromeActivity activity, int expectedColor) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(getStatusBarColor(activity), Matchers.is(expectedColor));
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private void verifyFocusAndScrollColors(
            ChromeActivity activity,
            @ColorRes int focusedColorRes,
            @ColorRes int scrolledColorRes) {
        final @ColorInt int focusedColor = ContextCompat.getColor(activity, focusedColorRes);
        final @ColorInt int scrolledColor = ContextCompat.getColor(activity, scrolledColorRes);

        mOmniboxUtils.requestFocus();
        mOmniboxUtils.checkFocus(true);
        waitForStatusBarColor(activity, focusedColor);

        mOmniboxUtils.notifySuggestionDropdownScroll();
        waitForStatusBarColor(activity, scrolledColor);

        mOmniboxUtils.notifySuggestionDropdownOverscrolledToTop();
        waitForStatusBarColor(activity, focusedColor);

        mOmniboxUtils.clearFocus();
    }

    private void waitForStatusBarColorToMatchToolbarColor(ChromeActivity activity) {
        ToolbarLayout toolbar = activity.findViewById(R.id.toolbar);
        assertTrue(
                "ToolbarLayout should be of type ToolbarPhone to get and check toolbar background.",
                toolbar instanceof ToolbarPhone);

        final @ColorInt int toolbarColor =
                ((ToolbarPhone) toolbar).getBackgroundDrawable().getColor();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(getStatusBarColor(activity), Matchers.is(toolbarColor));
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private void scrollUpToolbarUntilPinnedAtTop(ChromeActivity activity) {
        Resources resources = activity.getResources();
        // Drag the Feed header title to scroll the toolbar to the top.
        View logoView = activity.findViewById(R.id.search_provider_logo);
        int totalLogoHeight = LogoUtils.getTotalLogoHeight(logoView);

        int toY =
                -resources.getDimensionPixelOffset(R.dimen.toolbar_height_no_shadow)
                        - totalLogoHeight;
        TestTouchUtils.dragCompleteView(
                InstrumentationRegistry.getInstrumentation(),
                activity.findViewById(R.id.header_title),
                0,
                0,
                0,
                toY,
                10);

        // Toolbar layout view should show.
        waitForView(withId(R.id.toolbar));
    }

    private void updateCurrentScrimColor(
            StatusBarColorController statusBarColorController, float fraction) {
        @ColorInt int compositeScrimColor = ColorUtils.applyAlphaFloat(mScrimColor, fraction);
        ThreadUtils.runOnUiThreadBlocking(
                () -> statusBarColorController.onScrimColorChanged(compositeScrimColor));
    }

    private int getStatusBarColor(ChromeActivity activity) {
        // TODO(crbug.com/571073808): Clean up E2E check.
        if (EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled()) {
            return activity.getEdgeToEdgeManager()
                    .getEdgeToEdgeSystemBarColorHelper()
                    .getStatusBarColor();
        }
        return activity.getWindow().getStatusBarColor();
    }
}
