// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.system;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.ActivityManager.TaskDescription;
import android.graphics.Color;
import android.os.Build;

import androidx.annotation.ColorInt;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorUtils;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.theme.TopUiThemeColorProvider;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.system.StatusBarColorController.StatusBarColorProvider;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.edge_to_edge.StatusBarColorUtils;
import org.chromium.ui.util.ColorUtils;

/* Unit tests for StatusBarColorController behavior. */
@RunWith(BaseRobolectricTestRunner.class)
public class StatusBarColorControllerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private StatusBarColorProvider mStatusBarColorProvider;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private TopUiThemeColorProvider mTopUiThemeColorProvider;
    @Mock private EdgeToEdgeSystemBarColorHelper mSystemBarColorHelper;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private Tab mNtpTab;
    @Mock private Tab mWebTab;
    @Mock private NewTabPage mNewTabPage;
    @Mock private LayoutManager mLayoutManager1;
    @Mock private LayoutManager mLayoutManager2;

    @Captor
    private ArgumentCaptor<BrowserControlsStateProvider.Observer> mBrowserControlsObserverCaptor;

    @Captor private ArgumentCaptor<EdgeToEdgeSupplier.ChangeObserver> mEdgeToEdgeObserverCaptor;
    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    private MonotonicObservableSupplier<LayoutManager> mLayoutManagerSupplier =
            ObservableSuppliers.alwaysNull();

    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();
    private final SettableNonNullObservableSupplier<Integer> mOverviewColorSupplier =
            ObservableSuppliers.createNonNull(Color.TRANSPARENT);
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController>
            mEdgeToEdgeControllerSupplier = ObservableSuppliers.createMonotonic();
    private StatusBarColorController mStatusBarColorController;
    private Activity mActivity;

    @Before
    public void setup() {
        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    private void onActivity(TestActivity activity) {
        mActivity = activity;
    }

    @Test
    @Config(sdk = 30) // Min version needed for e2e everywhere
    public void testSetStatusBarColor_EdgeToEdgeEnabled() {
        when(mSystemBarColorHelper.canSetStatusBarColor()).thenReturn(true);

        StatusBarColorController.setStatusBarColor(mSystemBarColorHelper, mActivity, Color.BLUE);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLUE, false);

        StatusBarColorController.setStatusBarColor(mSystemBarColorHelper, mActivity, Color.RED);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.RED, false);
    }

    @Test
    @Config(sdk = 30) // Min version needed for e2e everywhere
    public void testSetStatusBarColor_EdgeToEdgeEnabled_UseLightIconColor() {
        when(mSystemBarColorHelper.canSetStatusBarColor()).thenReturn(true);

        StatusBarColorUtils.setStatusBarColor(
                mSystemBarColorHelper,
                mActivity,
                Color.BLUE,
                /* forceLightIconColor= */ true,
                Color.TRANSPARENT);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLUE, true);

        StatusBarColorUtils.setStatusBarColor(
                mSystemBarColorHelper,
                mActivity,
                Color.RED,
                /* forceLightIconColor= */ true,
                Color.TRANSPARENT);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.RED, true);
    }

    @Test
    public void testSetStatusBarColor_EdgeToEdgeDisabled() {
        StatusBarColorController.setStatusBarColor(mSystemBarColorHelper, mActivity, Color.BLUE);
        verify(mSystemBarColorHelper, times(0)).setStatusBarColor(anyInt());

        StatusBarColorController.setStatusBarColor(null, mActivity, Color.BLUE);
        verify(mSystemBarColorHelper, times(0)).setStatusBarColor(anyInt());
    }

    @Test
    public void testInitialStatusBarColorOnTablet_NotInDesktopWindow() {
        initialize(/* isTablet= */ true, /* isInDesktopWindow= */ false);
        mStatusBarColorController.updateStatusBarColor();
        assertEquals(
                "Status bar color is incorrect.",
                TabUiThemeUtil.getTabStripBackgroundColor(mActivity, /* isIncognito= */ false),
                mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());
    }

    @Test
    public void testInitialStatusBarColorOnTablet_InFocusedDesktopWindow() {
        when(mDesktopWindowStateManager.isInUnfocusedDesktopWindow()).thenReturn(false);
        initialize(/* isTablet= */ true, /* isInDesktopWindow= */ true);
        mStatusBarColorController.updateStatusBarColor();
        assertEquals(
                "Status bar color is incorrect.",
                TabUiThemeUtil.getTabStripBackgroundColor(mActivity, /* isIncognito= */ false),
                mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());
    }

    @Test
    public void testInitialStatusBarColorOnTablet_InUnfocusedDesktopWindow() {
        when(mDesktopWindowStateManager.isInUnfocusedDesktopWindow()).thenReturn(true);
        initialize(/* isTablet= */ true, /* isInDesktopWindow= */ true);
        mStatusBarColorController.updateStatusBarColor();
        assertEquals(
                "Status bar color is incorrect.",
                TabUiThemeUtil.getTabStripBackgroundColor(
                        mActivity,
                        /* isIncognito= */ false,
                        /* isInDesktopWindow= */ true,
                        /* isActivityFocused= */ false),
                mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());
    }

    @Test
    public void testOverviewMode() {
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);
        mOverviewColorSupplier.set(Color.RED);
        assertEquals(
                "Status bar color is incorrect.",
                Color.RED,
                mStatusBarColorController.calculateFinalStatusBarColor());
    }

    @Test
    public void testOverviewModeOverlay() {
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);
        mStatusBarColorController.updateStatusBarColor();
        mStatusBarColorController.onScrimColorChanged(Color.TRANSPARENT);

        @ColorInt int expectedColor = ColorUtils.setAlphaComponentWithFloat(Color.RED, 0.5f);
        mOverviewColorSupplier.set(expectedColor);
        expectedColor =
                ColorUtils.overlayColor(
                        mStatusBarColorController.getStatusBarColorWithoutStatusIndicator(),
                        expectedColor);
        assertEquals(
                "Status bar color is incorrect.",
                expectedColor,
                mStatusBarColorController.calculateFinalStatusBarColor());
    }

    @Test
    public void testOnTopResumedActivityChanged() {
        initialize(/* isTablet= */ true, /* isInDesktopWindow= */ true);
        int focusedStripColor =
                TabUiThemeUtil.getTabStripBackgroundColor(mActivity, /* isIncognito= */ false);
        int unfocusedStripColor =
                TabUiThemeUtil.getTabStripBackgroundColor(
                        mActivity,
                        /* isIncognito= */ false,
                        /* isInDesktopWindow= */ true,
                        /* isActivityFocused= */ false);

        // Assume that the tab strip is in a focused desktop window.
        mStatusBarColorController.onTopResumedActivityChanged(true);
        assertEquals(
                "Status bar color is incorrect.",
                focusedStripColor,
                mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());

        // Assume that the tab strip is in an unfocused desktop window.
        mStatusBarColorController.onTopResumedActivityChanged(false);
        assertEquals(
                "Status bar color is incorrect.",
                unfocusedStripColor,
                mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());
    }

    @Test
    public void testAddHomepageStateListener() {
        NtpCustomizationConfigManager configManager = new NtpCustomizationConfigManager();
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        int size = configManager.getListenersSizeForTesting();

        initialize(
                /* isTablet= */ false,
                /* isInDesktopWindow= */ false,
                /* supportEdgeToEdge= */ true);
        assertEquals(size + 1, configManager.getListenersSizeForTesting());

        mStatusBarColorController.onDestroy();
        assertEquals(size, configManager.getListenersSizeForTesting());
    }

    @Test
    public void testLayoutManagerSwapMovesLayoutStateObserver() {
        SettableMonotonicObservableSupplier<LayoutManager> layoutManagerSupplier =
                ObservableSuppliers.createMonotonic();
        mLayoutManagerSupplier = layoutManagerSupplier;
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);

        layoutManagerSupplier.set(mLayoutManager1);
        ArgumentCaptor<LayoutStateObserver> observerCaptor =
                ArgumentCaptor.forClass(LayoutStateObserver.class);
        verify(mLayoutManager1).addObserver(observerCaptor.capture());

        layoutManagerSupplier.set(mLayoutManager2);
        verify(mLayoutManager1).removeObserver(observerCaptor.getValue());
        verify(mLayoutManager2).addObserver(observerCaptor.getValue());
    }

    @Test
    public void testBackgroundColorForNtp() {
        @ColorInt
        int defaultNtpBackground =
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(mActivity);
        NtpBackgroundDataColor dataColor =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        NtpThemeColorUtils.createNtpThemeColorInfo(
                                NtpThemeColorId.NTP_COLORS_AQUA));
        @ColorInt
        int currentNtpBackground =
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(mActivity, dataColor);

        NtpCustomizationConfigManager ntpCustomizationConfigManager =
                new NtpCustomizationConfigManager();
        NtpCustomizationConfigManager.setInstanceForTesting(ntpCustomizationConfigManager);

        ntpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.CHROME_COLOR);
        ntpCustomizationConfigManager.setNtpBackgroundDataForTesting(dataColor);

        // Verifies when customized NTP background isn't supported, the status bar color is set to
        // the default NTP background color.
        initialize(
                /* isTablet= */ false,
                /* isInDesktopWindow= */ false,
                /* supportEdgeToEdge= */ false);
        assertEquals(
                defaultNtpBackground,
                mStatusBarColorController.getBackgroundColorForNtpForTesting());

        // Verifies when customized NTP background is supported, the status bar color is set to
        // the customized NTP background color.
        initialize(
                /* isTablet= */ false,
                /* isInDesktopWindow= */ false,
                /* supportEdgeToEdge= */ true);
        assertEquals(
                currentNtpBackground,
                mStatusBarColorController.getBackgroundColorForNtpForTesting());

        // Verifies subsequent color updates propagate through the listener.
        @ColorInt int updatedNtpBackground = Color.RED;
        ntpCustomizationConfigManager.onBackgroundDataChanged(
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        new NtpThemeColorFromHexInfo(updatedNtpBackground, Color.BLUE)));
        assertEquals(
                updatedNtpBackground,
                mStatusBarColorController.getBackgroundColorForNtpForTesting());
        ntpCustomizationConfigManager.resetForTesting();
    }

    @Test
    public void testOnToolbarExpandingOnNtp() {
        initialize(
                /* isTablet= */ false,
                /* isInDesktopWindow= */ false,
                /* supportEdgeToEdge= */ true);
        @ColorInt
        int defaultNtpBackground =
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(mActivity);
        assertEquals(
                defaultNtpBackground,
                mStatusBarColorController.getBackgroundColorForNtpForTesting());

        mStatusBarColorController.onToolbarExpandingOnNtp(true);
        assertFalse(mStatusBarColorController.getForceLightIconColorForNtpForTesting());

        mStatusBarColorController.onToolbarExpandingOnNtp(false);
        assertTrue(mStatusBarColorController.getForceLightIconColorForNtpForTesting());
    }

    @Test
    public void testOnBackgroundImageChanged() {
        initialize(
                /* isTablet= */ false,
                /* isInDesktopWindow= */ false,
                /* supportEdgeToEdge= */ true);
        @ColorInt
        int defaultNtpBackground =
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(mActivity);
        assertEquals(
                defaultNtpBackground,
                mStatusBarColorController.getBackgroundColorForNtpForTesting());

        mStatusBarColorController.updateForceLightIconColorForNtp();
        assertTrue(mStatusBarColorController.getForceLightIconColorForNtpForTesting());
    }

    @Test
    @Config(sdk = 30) // Min version needed for e2e everywhere
    public void testForceLightIconColorForNtp_DisabledWhenOmniboxFocused() {
        // Set up a mock NTP tab.
        when(mNtpTab.getNativePage()).thenReturn(mNewTabPage);
        when(mSystemBarColorHelper.canSetStatusBarColor()).thenReturn(true);

        initialize(
                /* isTablet= */ false,
                /* isInDesktopWindow= */ false,
                /* supportEdgeToEdge= */ true);

        // Set the NTP tab after initialization so the tab observer can pick it up.
        mActivityTabProvider.setForTesting(mNtpTab);
        mStatusBarColorController.updateForceLightIconColorForNtp();

        // When omnibox not gains focus, should force light icon color.
        mStatusBarColorController.onUrlFocusChange(/* hasFocus= */ false);
        verify(mSystemBarColorHelper, atLeastOnce()).setStatusBarColor(anyInt(), eq(true));

        // When omnibox gains focus, should NOT force light icon color.
        mStatusBarColorController.onUrlFocusChange(/* hasFocus= */ true);
        verify(mSystemBarColorHelper, atLeastOnce()).setStatusBarColor(anyInt(), eq(false));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    @SuppressWarnings("DoNotMock") // Spying real TestActivity to verify setTaskDescription calls.
    public void testUpdateStatusBarColor_CoalescesAndDeduplicatesSetTaskDescription() {
        mActivity = spy(mActivity);
        when(mSystemBarColorHelper.canSetStatusBarColor()).thenReturn(true);
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);
        clearInvocations(mActivity);

        // Changing toolbar color should invoke setTaskDescription once with both primary and
        // background colors, and a subsequent update with identical colors should be a no-op.
        mStatusBarColorController.onToolbarColorChanged(Color.BLUE);
        ArgumentCaptor<TaskDescription> taskDescriptionCaptor =
                ArgumentCaptor.forClass(TaskDescription.class);
        verify(mActivity, times(1)).setTaskDescription(taskDescriptionCaptor.capture());
        TaskDescription taskDescription = taskDescriptionCaptor.getValue();
        assertEquals(Color.BLUE, taskDescription.getPrimaryColor());
        assertEquals(
                ColorUtils.getOpaqueColor(
                        TabUiThemeUtil.getTabStripBackgroundColor(
                                mActivity, /* isIncognito= */ false)),
                taskDescription.getBackgroundColor());

        clearInvocations(mActivity);
        mStatusBarColorController.updateStatusBarColor();
        verify(mActivity, never()).setTaskDescription(any());
    }

    @Test
    @Config(sdk = 30)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testOnScrimColorChanged_TopScalpEnabled_KeepsUnscrimmedColorAndUpdatesIconTint() {
        when(mSystemBarColorHelper.canSetStatusBarColor()).thenReturn(true);
        when(mStatusBarColorProvider.getBaseStatusBarColor(any())).thenReturn(Color.WHITE);
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);
        clearInvocations(mSystemBarColorHelper);

        // Dark 65% black scrim over a white status bar: the scalp color stays WHITE (unscrimmed),
        // while forceLightIconColor flips to true because the scrimmed result is dark.
        @ColorInt int darkScrim = ColorUtils.setAlphaComponentWithFloat(Color.BLACK, 0.65f);
        mStatusBarColorController.onScrimColorChanged(darkScrim);
        verify(mSystemBarColorHelper)
                .setStatusBarColor(Color.WHITE, /* forceLightIconColor= */ true);

        // Clearing the scrim restores dark icons on the white status bar.
        clearInvocations(mSystemBarColorHelper);
        mStatusBarColorController.onScrimColorChanged(Color.TRANSPARENT);
        verify(mSystemBarColorHelper)
                .setStatusBarColor(Color.WHITE, /* forceLightIconColor= */ false);
    }

    @Test
    public void testOnSSLStateUpdatedRecomputesStatusBarColorOnTablet() {
        initialize(/* isTablet= */ true, /* isInDesktopWindow= */ false);
        when(mStatusBarColorProvider.getBaseStatusBarColor(mNtpTab)).thenReturn(Color.BLUE);
        mActivityTabProvider.setForTesting(mNtpTab);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        ArgumentCaptor<TabObserver> tabObserverCaptor = ArgumentCaptor.forClass(TabObserver.class);
        verify(mNtpTab).addObserver(tabObserverCaptor.capture());
        assertEquals(
                Color.BLUE, mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());

        when(mStatusBarColorProvider.getBaseStatusBarColor(mNtpTab))
                .thenReturn(StatusBarColorController.DEFAULT_STATUS_BAR_COLOR);
        tabObserverCaptor.getValue().onSSLStateUpdated(mNtpTab);

        assertEquals(
                ChromeColors.getDefaultThemeColor(mActivity, /* isIncognito= */ false),
                mStatusBarColorController.getStatusBarColorWithoutStatusIndicator());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpScrolledOff_UpdatesAndRestoresIconContrast() {
        setUpViewportFitCoverTopScalp(/* topControlsHeight= */ 268);
        verify(mSystemBarColorHelper, atLeastOnce()).setStatusBarColor(Color.BLACK, false);

        // Visible / mid-scroll callbacks and offsets do not flip icons yet.
        clearInvocations(mSystemBarColorHelper);
        mEdgeToEdgeObserverCaptor.getValue().onToEdgeChange(0, true, true);
        mTabObserverCaptor.getValue().onBackgroundColorChanged(mWebTab, Color.RED);
        scrollTopControlsTo(-100);
        verifyNoInteractions(mSystemBarColorHelper);

        // Fully scrolled off: scalp stays BLACK while icon contrast uses WHITE page background.
        scrollTopControlsTo(-268);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, Color.WHITE, false);

        // Background color updates propagate while scrolled off.
        clearInvocations(mSystemBarColorHelper);
        when(mWebTab.getBackgroundColor()).thenReturn(Color.DKGRAY);
        mTabObserverCaptor.getValue().onBackgroundColorChanged(mWebTab, Color.DKGRAY);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, Color.DKGRAY, false);

        // Scrolling back on restores icon contrast to the scalp/toolbar color.
        clearInvocations(mSystemBarColorHelper);
        scrollTopControlsTo(-200);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpScrolledOff_BottomControlsMode() {
        when(mBrowserControlsStateProvider.getControlsPosition())
                .thenReturn(ControlsPosition.BOTTOM);
        when(mTopUiThemeColorProvider.getThemeColorOrFallback(any(), anyInt()))
                .thenReturn(Color.BLACK);
        setUpViewportFitCoverTopScalp(/* topControlsHeight= */ 100);
        clearInvocations(mSystemBarColorHelper);

        scrollTopControlsTo(-100);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, Color.WHITE, false);

        clearInvocations(mSystemBarColorHelper);
        when(mBrowserControlsStateProvider.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mBrowserControlsStateProvider.getTopControlsHeight()).thenReturn(268);
        mBrowserControlsObserverCaptor.getValue().onControlsPositionChanged(ControlsPosition.TOP);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpScrolledOff_ScrimWhileScrolledOff() {
        setUpViewportFitCoverTopScalp(/* topControlsHeight= */ 268);
        scrollTopControlsTo(-268);
        clearInvocations(mSystemBarColorHelper);

        @ColorInt int darkScrim = ColorUtils.setAlphaComponentWithFloat(Color.BLACK, 0.65f);
        mStatusBarColorController.onScrimColorChanged(darkScrim);
        verify(mSystemBarColorHelper)
                .setStatusBarColor(
                        Color.BLACK, ColorUtils.overlayColor(Color.WHITE, darkScrim), false);

        clearInvocations(mSystemBarColorHelper);
        mStatusBarColorController.onScrimColorChanged(Color.TRANSPARENT);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, Color.WHITE, false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopScalpScrolledOff_HigherPriorityStatesWin() {
        setUpViewportFitCoverTopScalp(/* topControlsHeight= */ 268);
        scrollTopControlsTo(-268);

        // Non-cover / not drawing to top edge.
        clearInvocations(mSystemBarColorHelper);
        when(mEdgeToEdgeController.isDrawingToTopEdge()).thenReturn(false);
        mEdgeToEdgeObserverCaptor.getValue().onToEdgeChange(0, false, false);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, false);
        when(mEdgeToEdgeController.isDrawingToTopEdge()).thenReturn(true);
        mEdgeToEdgeObserverCaptor.getValue().onToEdgeChange(0, true, true);

        // Omnibox focused.
        clearInvocations(mSystemBarColorHelper);
        mStatusBarColorController.onUrlFocusChange(true);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, false);
        mStatusBarColorController.onUrlFocusChange(false);

        // Non-browser tab (e.g., CCT / WebAPK) and locked top controls (minHeight > 0).
        clearInvocations(mSystemBarColorHelper);
        when(mWebTab.isTabInBrowser()).thenReturn(false);
        mStatusBarColorController.updateStatusBarColor();
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, false);
        when(mWebTab.isTabInBrowser()).thenReturn(true);
        mStatusBarColorController.updateStatusBarColor();

        clearInvocations(mSystemBarColorHelper);
        when(mBrowserControlsStateProvider.getTopControlsMinHeight()).thenReturn(100);
        mBrowserControlsObserverCaptor.getValue().onTopControlsHeightChanged(268, 100);
        verify(mSystemBarColorHelper).setStatusBarColor(Color.BLACK, false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopScalpObserversNotRegisteredWhenDisabled() {
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);
        verify(mBrowserControlsStateProvider, never()).addObserver(any());
        verify(mEdgeToEdgeController, never()).registerObserver(any());
        assertFalse(mEdgeToEdgeControllerSupplier.hasObservers());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testOnDestroy_UnregistersBrowserControlsAndEdgeToEdgeObservers() {
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);
        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);

        verify(mBrowserControlsStateProvider).addObserver(mBrowserControlsObserverCaptor.capture());
        verify(mEdgeToEdgeController).registerObserver(mEdgeToEdgeObserverCaptor.capture());
        assertTrue(mEdgeToEdgeControllerSupplier.hasObservers());

        mStatusBarColorController.onDestroy();
        verify(mBrowserControlsStateProvider)
                .removeObserver(mBrowserControlsObserverCaptor.getValue());
        verify(mEdgeToEdgeController).unregisterObserver(mEdgeToEdgeObserverCaptor.getValue());
        assertFalse(mEdgeToEdgeControllerSupplier.hasObservers());
    }

    private void setUpViewportFitCoverTopScalp(int topControlsHeight) {
        when(mSystemBarColorHelper.canSetStatusBarColor()).thenReturn(true);
        when(mStatusBarColorProvider.getBaseStatusBarColor(any()))
                .thenReturn(StatusBarColorController.UNDEFINED_STATUS_BAR_COLOR);
        when(mEdgeToEdgeController.isDrawingToTopEdge()).thenReturn(true);
        when(mWebTab.isTabInBrowser()).thenReturn(true);
        when(mWebTab.getBackgroundColor()).thenReturn(Color.WHITE);
        when(mBrowserControlsStateProvider.getTopControlsHeight()).thenReturn(topControlsHeight);

        initialize(/* isTablet= */ false, /* isInDesktopWindow= */ false);
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);
        mActivityTabProvider.setForTesting(mWebTab);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mStatusBarColorController.onToolbarColorChanged(Color.BLACK);
        verify(mBrowserControlsStateProvider).addObserver(mBrowserControlsObserverCaptor.capture());
        verify(mEdgeToEdgeController).registerObserver(mEdgeToEdgeObserverCaptor.capture());
        verify(mWebTab).addObserver(mTabObserverCaptor.capture());
    }

    private void scrollTopControlsTo(int topOffset) {
        when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(topOffset);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(topOffset, 0, false, 0, 0, false, false, false);
    }

    private void initialize(boolean isTablet, boolean isInDesktopWindow) {
        initialize(isTablet, isInDesktopWindow, /* supportEdgeToEdge= */ false);
    }

    private void initialize(
            boolean isTablet, boolean isInDesktopWindow, boolean supportEdgeToEdge) {
        AppHeaderUtils.setAppInDesktopWindowForTesting(isInDesktopWindow);
        mStatusBarColorController =
                new StatusBarColorController(
                        mActivity,
                        isTablet,
                        mStatusBarColorProvider,
                        mLayoutManagerSupplier,
                        mActivityLifecycleDispatcher,
                        mActivityTabProvider,
                        mTopUiThemeColorProvider,
                        mSystemBarColorHelper,
                        mDesktopWindowStateManager,
                        mOverviewColorSupplier,
                        mBrowserControlsStateProvider,
                        mEdgeToEdgeControllerSupplier);
        mStatusBarColorController.maybeInitializeForCustomizedNtp(supportEdgeToEdge);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }
}
