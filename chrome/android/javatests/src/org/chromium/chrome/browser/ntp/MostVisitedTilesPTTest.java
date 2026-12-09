// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.greaterThan;
import static org.hamcrest.Matchers.greaterThanOrEqualTo;
import static org.junit.Assert.assertNotNull;

import static org.chromium.base.test.transit.Condition.whether;

import android.os.Build;
import android.view.View;

import androidx.core.view.WindowInsetsCompat;
import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.FixMethodOrder;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.MethodSorters;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.suggestions.SiteSuggestion;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.util.BrowserUiUtils.ModuleTypeOnStartAndNtp;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.browser_controls.BrowserControlsPositionCondition;
import org.chromium.chrome.test.transit.ntp.MvtsFacility;
import org.chromium.chrome.test.transit.ntp.MvtsTileContextMenuFacility;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.util.NewTabPageTestUtils;
import org.chromium.chrome.test.util.browser.suggestions.SuggestionsDependenciesRule;
import org.chromium.chrome.test.util.browser.suggestions.mostvisited.FakeMostVisitedSites;
import org.chromium.net.test.EmbeddedTestServerRule;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.GURL;

import java.util.List;

/** Tests the Most Visited Tiles in the NTP. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
// Tests the Java native NTP, which is not used on desktop (it uses the WebUI NTP).
@Restriction(DeviceFormFactor.PHONE_OR_TABLET)
public class MostVisitedTilesPTTest {
    private static final int HUNG_TILE_INDEX = 2;

    @ClassRule public static EmbeddedTestServerRule sTestServerRule = new EmbeddedTestServerRule();

    @ClassRule
    public static SuggestionsDependenciesRule sSuggestionsDeps = new SuggestionsDependenciesRule();

    private static List<SiteSuggestion> sSiteSuggestions;

    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @BeforeClass
    public static void beforeClass() {
        sSiteSuggestions =
                NewTabPageTestUtils.createFakeSiteSuggestions(sTestServerRule.getServer());
        SiteSuggestion template = sSiteSuggestions.get(0);
        sSiteSuggestions.set(
                HUNG_TILE_INDEX,
                new SiteSuggestion(
                        "HungPage",
                        new GURL(sTestServerRule.getServer().getURL("/hung")),
                        template.titleSource,
                        template.source,
                        template.sectionType));
    }

    @Before
    public void setUp() {
        FakeMostVisitedSites mostVisitedSites = new FakeMostVisitedSites();
        mostVisitedSites.setTileSuggestions(sSiteSuggestions);
        sSuggestionsDeps.getFactory().mostVisitedSites = mostVisitedSites;
    }

    @Test
    @MediumTest
    public void testClickFirstMVT() {
        doClickMVTTest(0);
    }

    @Test
    @MediumTest
    public void testClickLastMVT() {
        doClickMVTTest(7);
    }

    private void doClickMVTTest(int index) {
        RegularNewTabPageStation page = mCtaTestRule.startOnNtp();

        MvtsFacility mvts = page.focusOnMvts(sSiteSuggestions);
        try (var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "NewTabPage.Module.Click", ModuleTypeOnStartAndNtp.MOST_VISITED_TILES)) {
            mvts.ensureTileIsDisplayedAndGet(index).clickToNavigateToWebPage();
        }
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @MinAndroidSdkLevel(Build.VERSION_CODES.R)
    public void testBottomToolbarStaysBelowStatusBarAfterStoppedMvtLoadOnCustomNtp() {
        RegularNewTabPageStation ntp = mCtaTestRule.startOnNtp();
        ChromeTabbedActivity activity = ntp.getActivity();
        ToolbarControlContainer controlContainer = ntp.getToolbar().toolbarElement.value();
        View toolbar = controlContainer.findViewById(R.id.toolbar);

        int statusBarHeight =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            var decor = activity.getWindow().getDecorView();
                            var rootInsets = decor.getRootWindowInsets();
                            assertNotNull(rootInsets);
                            return WindowInsetsCompat.toWindowInsetsCompat(rootInsets, decor)
                                    .getInsets(WindowInsetsCompat.Type.statusBars())
                                    .top;
                        });
        assertThat("Expected non-zero status bar height", statusBarHeight, greaterThan(0));

        try {
            // Configure bottom toolbar and a customized edge-to-edge NTP theme.
            ntp.runOnUiThreadTo(
                            () -> {
                                AddressBarPreference.setToolbarPositionAndSource(
                                        ToolbarPositionAndSource.BOTTOM_SETTINGS);
                                NtpCustomizationConfigManager.getInstance()
                                        .onBackgroundDataChanged(
                                                activity,
                                                new NtpBackgroundDataColor(
                                                        activity,
                                                        PlatformType.ANDROID,
                                                        NtpThemeColorId.NTP_COLORS_BLUE,
                                                        /* isChromeColorDailyRefreshEnabled= */ false),
                                                /* shouldNotifySyncedThemeManager= */ false);
                            })
                    .waitFor(
                            SimpleConditions.uiThreadCondition(
                                    "Toolbar has top inset padding on customized NTP",
                                    () ->
                                            whether(
                                                    toolbar.getPaddingTop() >= statusBarHeight,
                                                    "paddingTop=%d, statusBarHeight=%d",
                                                    toolbar.getPaddingTop(),
                                                    statusBarHeight)));

            // Click a hung MVT so navigation starts without committing and toolbar moves to bottom.
            ntp.focusOnMvts(sSiteSuggestions)
                    .ensureTileIsDisplayedAndGet(HUNG_TILE_INDEX)
                    .tileElement
                    .clickTo()
                    .waitFor(
                            BrowserControlsPositionCondition.at(
                                    ntp.getActivityElement(), ControlsPosition.BOTTOM));

            // Stop loading to return to the customized NTP at the top, and wait for layout.
            ntp.runOnUiThreadTo(() -> ntp.getTab().stopLoading())
                    .waitFor(
                            BrowserControlsPositionCondition.at(
                                    ntp.getActivityElement(), ControlsPosition.TOP),
                            SimpleConditions.uiThreadCondition(
                                    "Toolbar laid out at top",
                                    () ->
                                            whether(
                                                    controlContainer.getTop() == 0
                                                            && !controlContainer.isLayoutRequested()
                                                            && !toolbar.isLayoutRequested(),
                                                    "controlContainerTop=%d, ccLayoutReq=%b,"
                                                            + " tbLayoutReq=%b",
                                                    controlContainer.getTop(),
                                                    controlContainer.isLayoutRequested(),
                                                    toolbar.isLayoutRequested())));

            // Verify the toolbar's content remains below the status bar.
            int toolbarContentTop =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                int[] location = new int[2];
                                toolbar.getLocationOnScreen(location);
                                return location[1] + toolbar.getPaddingTop();
                            });
            assertThat(
                    "Toolbar moved under the status bar after returning to custom NTP",
                    toolbarContentTop,
                    greaterThanOrEqualTo(statusBarHeight));
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        NtpCustomizationConfigManager.getInstance()
                                .onBackgroundDataChanged(
                                        activity,
                                        /* backgroundData= */ null,
                                        /* shouldNotifySyncedThemeManager= */ false);
                        AddressBarPreference.setToolbarPositionAndSource(
                                ToolbarPositionAndSource.TOP_SETTINGS);
                    });
        }
    }

    @Test
    @MediumTest
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void testOpenItemInIncognitoTab() {
        RegularNewTabPageStation page = mCtaTestRule.startOnNtp();

        MvtsFacility mvts = page.focusOnMvts(sSiteSuggestions);
        MvtsTileContextMenuFacility menu = mvts.ensureTileIsDisplayedAndGet(1).openContextMenu();
        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "NewTabPage.Module.Click", ModuleTypeOnStartAndNtp.MOST_VISITED_TILES);

        menu.selectOpenInIncognitoTab();

        histogram.assertExpected();
    }

    @Test
    @MediumTest
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    public void testOpenItemInIncognitoWindow() {
        RegularNewTabPageStation page = mCtaTestRule.startOnNtp();

        MvtsFacility mvts = page.focusOnMvts(sSiteSuggestions);
        MvtsTileContextMenuFacility menu = mvts.ensureTileIsDisplayedAndGet(1).openContextMenu();
        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "NewTabPage.Module.Click", ModuleTypeOnStartAndNtp.MOST_VISITED_TILES);

        menu.selectOpenInIncognitoWindow();

        histogram.assertExpected();
    }

    @Test
    @MediumTest
    public void testOpenItemInNewTab() {
        RegularNewTabPageStation page = mCtaTestRule.startOnNtp();

        MvtsFacility mvts = page.focusOnMvts(sSiteSuggestions);
        MvtsTileContextMenuFacility menu = mvts.ensureTileIsDisplayedAndGet(1).openContextMenu();
        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "NewTabPage.Module.Click", ModuleTypeOnStartAndNtp.MOST_VISITED_TILES);

        menu.selectOpenInNewTab();

        histogram.assertExpected();
    }
}
