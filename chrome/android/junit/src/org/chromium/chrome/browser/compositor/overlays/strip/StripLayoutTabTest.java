// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil.FOLIO_FOOT_LENGTH_DP;

import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.Rect;
import android.view.ContextThemeWrapper;

import androidx.annotation.ColorInt;
import androidx.core.content.res.ResourcesCompat;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutGroupTitle.StripLayoutGroupTitleDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTabDelegate.VisualState;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.components.tabs.TabAlert;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.util.ColorUtils;

import java.util.ArrayList;
import java.util.List;

/** Tests for {@link StripLayoutTab}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
public class StripLayoutTabTest {

    private static final float DIVIDER_FOLIO_LIGHT_OPACITY = 0.2f;
    private static final float TAB_WIDTH = 150f;

    private Context mContext;
    private StripLayoutTab mNormalTab;
    private StripLayoutTab mIncognitoTab;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mNormalTab = createStripLayoutTab(false);
        mIncognitoTab = createStripLayoutTab(true);
    }

    @Test
    public void testGetTint() {
        @ColorInt int expectedColor;

        // Normal active tab color.
        mNormalTab.setVisualState(VisualState.ACTIVATED);
        expectedColor = ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ false);
        assertEquals(
                "Normal active folio should match the Surface-0 color.",
                expectedColor,
                mNormalTab.getTint());

        // Normal inactive tab color.
        mNormalTab.setVisualState(VisualState.NORMAL);
        expectedColor = SemanticColorUtils.getDefaultBgColor(mContext);
        assertEquals(
                "Folio inactive tab containers should be Surface-0.",
                expectedColor,
                mNormalTab.getTint());

        // Normal inactive tab hover color.
        mNormalTab.setVisualState(VisualState.HOVERED);
        expectedColor =
                ColorUtils.setAlphaComponentWithFloat(
                        ChromeSemanticColorUtils.getTabInactiveHoverColor(mContext),
                        ResourcesCompat.getFloat(
                                mContext.getResources(),
                                R.dimen.tsr_folio_tab_inactive_hover_alpha));
        assertEquals(
                "Normal hovered inactive folio should be Primary @ 8%.",
                expectedColor, mNormalTab.getTint());

        // Incognito active tab color.
        mIncognitoTab.setVisualState(VisualState.ACTIVATED);
        expectedColor = mContext.getColor(R.color.toolbar_background_primary_dark);
        assertEquals(
                "Incognito active folio should match the baseline color.",
                expectedColor,
                mIncognitoTab.getTint());

        // Incognito inactive tab color.
        mIncognitoTab.setVisualState(VisualState.NORMAL);
        expectedColor = mContext.getColor(R.color.default_bg_color_dark);
        assertEquals(
                "Incognito inactive folio should be baseline Surface-0.",
                expectedColor,
                mIncognitoTab.getTint());

        // Incognito inactive tab hover color.
        mIncognitoTab.setVisualState(VisualState.HOVERED);
        expectedColor =
                ColorUtils.setAlphaComponentWithFloat(
                        mContext.getColor(R.color.baseline_primary_80),
                        ResourcesCompat.getFloat(
                                mContext.getResources(),
                                R.dimen.tsr_folio_tab_inactive_hover_alpha));
        assertEquals(
                "Incognito hovered inactive folio should be the baseline equivalent of Primary @"
                        + " 8%.",
                expectedColor, mIncognitoTab.getTint());
    }

    @Test
    public void testGetTint_Startup() {
        @ColorInt int expectedColor;

        mNormalTab.setIsPlaceholder(true);
        mIncognitoTab.setIsPlaceholder(true);

        // Normal active tab color.
        mNormalTab.setVisualState(VisualState.ACTIVATED);
        expectedColor = ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ false);
        assertEquals(
                "Normal active should match the regular foreground color.",
                expectedColor,
                mNormalTab.getTint());

        // Normal inactive tab color.
        mNormalTab.setVisualState(VisualState.PLACEHOLDER);
        expectedColor = mContext.getColor(R.color.bg_tabstrip_tab_folio_startup_tint);
        assertEquals(
                "Normal inactive tab should match the placeholder color.",
                expectedColor,
                mNormalTab.getTint());

        // Incognito active tab color.
        mIncognitoTab.setVisualState(VisualState.ACTIVATED);
        expectedColor = ChromeColors.getDefaultThemeColor(mContext, true);
        assertEquals(
                "Incognito active should match the regular foreground color.",
                expectedColor,
                mIncognitoTab.getTint());

        // Incognito inactive tab color.
        mIncognitoTab.setVisualState(VisualState.PLACEHOLDER);
        expectedColor = mContext.getColor(R.color.bg_tabstrip_tab_folio_startup_tint);
        assertEquals(
                "Incognito inactive tab should match the placeholder color.",
                expectedColor,
                mIncognitoTab.getTint());
    }

    @Test
    public void testGetDividerTint() {
        @ColorInt int expectedColor;

        // Normal.
        expectedColor =
                ColorUtils.setAlphaComponentWithFloat(
                        SemanticColorUtils.getDefaultIconColorAccent1(mContext),
                        DIVIDER_FOLIO_LIGHT_OPACITY);
        assertEquals(
                "Light mode divider uses 20% primary color",
                expectedColor, mNormalTab.getDividerTint());

        // Incognito.
        expectedColor = mContext.getColor(R.color.tab_strip_tablet_divider_bg_incognito);
        assertEquals(
                "Incognito dividers use the baseline color.",
                expectedColor,
                mIncognitoTab.getDividerTint());
    }

    @Test
    @Config(qualifiers = "night")
    public void testGetDividerTint_Night() {
        @ColorInt int expectedColor;

        // Normal.
        expectedColor = SemanticColorUtils.getDividerColor(mContext);
        assertEquals(
                "Night mode divider uses colorOutlineVariant.",
                expectedColor,
                mNormalTab.getDividerTint());

        // Incognito.
        expectedColor = mContext.getColor(R.color.tab_strip_tablet_divider_bg_incognito);
        assertEquals(
                "Incognito dividers use the baseline color.",
                expectedColor,
                mIncognitoTab.getDividerTint());
    }

    @Test
    public void testNeedsA11yUpdate_TitleChanged() {
        final int resId = 1;
        mNormalTab.setAccessibilityDescription("", "Foo", resId);
        assertTrue(
                "New titles should result in a description update",
                mNormalTab.needsAccessibilityDescriptionUpdate("Bar", resId));
    }

    @Test
    public void testNeedsA11yUpdate_ResourceIdChanged() {
        final String title = "Tab 1";
        mNormalTab.setAccessibilityDescription("", title, 1);
        assertTrue(
                "New resource IDs should result in a description update",
                mNormalTab.needsAccessibilityDescriptionUpdate(title, 2));
    }

    @Test
    public void testNeedsA11yUpdate_TitleAndResourceIdChanged() {
        mNormalTab.setAccessibilityDescription("", "Tab 1", 1);
        assertTrue(
                "A new title and resource ID should result in a description update",
                mNormalTab.needsAccessibilityDescriptionUpdate("Foo", 2));
    }

    @Test
    public void testNeedsA11yUpdate_TitleAndResourceIdUnchanged() {
        final String title = "Tab 1";
        final int resId = 1;
        mNormalTab.setAccessibilityDescription("", title, resId);
        assertFalse(
                "An identical title and resource ID should not result in a description update",
                mNormalTab.needsAccessibilityDescriptionUpdate(title, resId));
    }

    @Test
    public void testNeedsA11yUpdate_NullInitialTitle() {
        final int resId = 1;
        mNormalTab.setAccessibilityDescription("", null, resId);
        assertTrue(
                "Going from a null to non-null title should result in a description update",
                mNormalTab.needsAccessibilityDescriptionUpdate("Bar", resId));
    }

    @Test
    public void testNeedsA11yUpdate_NullNewTitle() {
        final int resId = 1;
        mNormalTab.setAccessibilityDescription("", "Foo", resId);
        assertTrue(
                "Going from a non-null to null title should result in a description update",
                mNormalTab.needsAccessibilityDescriptionUpdate(null, resId));
    }

    @Test
    public void testAnchorRect() {
        int folioFootLengthPx =
                Math.round(
                        mContext.getResources().getDisplayMetrics().density * FOLIO_FOOT_LENGTH_DP);
        int widthWithoutFolio = 20;
        int width = folioFootLengthPx + widthWithoutFolio; // Should be > than folioFootLengthPx
        int height = 10; // Arbitrary
        mNormalTab.setWidth(width);
        mNormalTab.setHeight(10);

        Rect rect = new Rect();
        mNormalTab.getAnchorRect(rect);
        assertEquals(new Rect(folioFootLengthPx, 0, widthWithoutFolio, height), rect);
    }

    @Test
    public void testAlertState_MediaRecording() {
        StripLayoutTab tab = createStripLayoutTab(false);
        tab.setAlertState(TabAlert.MEDIA_RECORDING);

        assertTrue(
                "Indicator should be shown when media recording is active",
                tab.shouldShowAlertIndicator());
        assertEquals(
                "Should return recording dot icon res",
                R.drawable.radio_button_checked_24dp,
                tab.getAlertIndicatorRes());
        assertEquals(
                "Should return null overlay res when recording",
                Resources.ID_NULL,
                tab.getAlertIndicatorOverlayRes());
        assertEquals(
                "Should return recording alert color for tint",
                mContext.getColor(R.color.tab_recording_alert_color),
                tab.getAlertIndicatorTint());
        assertEquals(
                "Should return default 16dp width for recording indicator",
                StripLayoutTab.ALERT_INDICATOR_WIDTH,
                tab.getAlertIndicatorWidth(),
                0.0f);
    }

    @Test
    public void testAlertState_ActorAccessing() {
        StripLayoutTab tab = createStripLayoutTab(false);
        tab.setAlertState(TabAlert.ACTOR_ACCESSING);

        assertTrue(
                "Indicator should be shown when actor accessing is active",
                tab.shouldShowAlertIndicator());
        assertEquals(
                "Should return spark icon for actor accessing",
                R.drawable.ic_arrow_selector_spark_24dp,
                tab.getAlertIndicatorRes());
        assertEquals(
                "Should return spinner overlay for actor accessing",
                R.drawable.tab_indicator_spinner,
                tab.getAlertIndicatorOverlayRes());
        assertEquals(
                "Should return primary color tint for actor accessing",
                SemanticColorUtils.getColorPrimary(mContext),
                tab.getAlertIndicatorTint());
        assertEquals(
                "Should return 14dp width for dynamic actuation indicator",
                StripLayoutTab.DYNAMIC_GLIC_ACTUATION_INDICATOR_WIDTH,
                tab.getAlertIndicatorWidth(),
                0.0f);
    }

    private StripLayoutTab createStripLayoutTab(boolean incognito) {
        StripLayoutTab tab =
                new StripLayoutTab(
                        mContext,
                        0,
                        null,
                        null,
                        null,
                        null,
                        null,
                        null,
                        incognito,
                        false,
                        TabAlert.NONE);
        tab.setWidth(TAB_WIDTH);
        return tab;
    }

    @Test
    public void testCloseButtonRect_OnDesktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        mContext.getTheme().applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, true);
        mContext.getTheme()
                .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, true);

        // Recreate normal tab under desktop theme
        StripLayoutTab desktopTab = createStripLayoutTab(false);
        desktopTab.setWidth(68f);
        desktopTab.setHeight(40f);
        desktopTab.setDrawX(100f);
        desktopTab.setDrawY(0f);

        // Force close button opacity to be visible so layout properties are updated
        desktopTab.getCloseButton().setOpacity(1.f);

        // LTR Verification
        LocalizationUtils.setRtlForTesting(false);
        // Setting width forces the bounds of the close button to be calculated
        desktopTab.setWidth(68f);

        // On desktop, close touch target bounds should have right padding 8dp, meaning:
        // left = width (68) - closeButtonWidth (20) - closeOffsetX (24) = 24dp.
        // absolute close_left = tab_draw_x (100) + 24 = 124f
        float expectedLtrLeft = 124f;
        assertEquals(
                "Close button left in LTR should be 124f",
                expectedLtrLeft,
                desktopTab.getCloseButton().getDrawX(),
                0.0001f);
        assertEquals(
                "Close button width in LTR should be 20f",
                20f,
                desktopTab.getCloseButton().getWidth(),
                0.0001f);
    }

    @Test
    public void testCloseButtonRect_OnDesktop_Rtl() {
        DeviceInfo.setIsDesktopForTesting(true);
        mContext.getTheme().applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, true);
        mContext.getTheme()
                .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, true);

        // Recreate normal tab under desktop theme
        StripLayoutTab desktopTab = createStripLayoutTab(false);
        desktopTab.setWidth(68f);
        desktopTab.setHeight(40f);
        desktopTab.setDrawX(100f);
        desktopTab.setDrawY(0f);

        // Force close button opacity to be visible so layout properties are updated
        desktopTab.getCloseButton().setOpacity(1.f);

        // RTL Verification
        LocalizationUtils.setRtlForTesting(true);
        // Force calculation of bounds
        desktopTab.setWidth(68f);

        // In RTL, close_left = tab_draw_x (100) + closeOffsetX (24) = 124f
        float expectedRtlLeft = 124f;
        assertEquals(
                "Close button left in RTL should be 124f",
                expectedRtlLeft,
                desktopTab.getCloseButton().getDrawX(),
                0.0001f);
        assertEquals(
                "Close button width in RTL should be 20f",
                20f,
                desktopTab.getCloseButton().getWidth(),
                0.0001f);
    }

    private StripLayoutTabDelegate createTabDelegate(CompositorAnimationHandler animationHandler) {
        LayoutUpdateHost updateHost = mock(LayoutUpdateHost.class);
        when(updateHost.getAnimationHandler()).thenReturn(animationHandler);
        return new StripLayoutTabDelegate(updateHost);
    }

    @Test
    public void testContainerOpacity_unhoverCancelsInFlightHoverFade() {
        CompositorAnimationHandler animationHandler = new CompositorAnimationHandler(() -> {});
        StripLayoutTabDelegate delegate = createTabDelegate(animationHandler);

        delegate.setIsTabHovered(mNormalTab, /* isHovered= */ true);
        assertEquals(0f, mNormalTab.getContainerOpacity(), /* delta= */ 0f);

        delegate.setIsTabHovered(mNormalTab, /* isHovered= */ false);
        assertTrue(animationHandler.pushUpdate());
        mNormalTab.finishAnimations();
        assertEquals(0f, mNormalTab.getContainerOpacity(), /* delta= */ 0.001f);
    }

    @Test
    public void testContainerOpacity_finishAnimationsCompletesHoverFade() {
        CompositorAnimationHandler animationHandler = new CompositorAnimationHandler(() -> {});
        StripLayoutTabDelegate delegate = createTabDelegate(animationHandler);

        delegate.setIsTabHovered(mNormalTab, /* isHovered= */ true);
        assertEquals(0f, mNormalTab.getContainerOpacity(), /* delta= */ 0f);

        mNormalTab.finishAnimations();
        assertTrue(animationHandler.pushUpdate());
        assertEquals(1f, mNormalTab.getContainerOpacity(), /* delta= */ 0.001f);
    }

    @Test
    public void testContainerOpacity_multiSelectIsInstant() {
        CompositorAnimationHandler animationHandler = new CompositorAnimationHandler(() -> {});
        StripLayoutTabDelegate delegate = createTabDelegate(animationHandler);

        delegate.setIsTabMultiSelected(mNormalTab, /* isMultiSelected= */ true);
        assertTrue(animationHandler.pushUpdate());
        assertEquals(1f, mNormalTab.getContainerOpacity(), /* delta= */ 0.001f);

        delegate.setIsTabMultiSelected(mNormalTab, /* isMultiSelected= */ false);
        assertTrue(animationHandler.pushUpdate());
        assertEquals(0f, mNormalTab.getContainerOpacity(), /* delta= */ 0.001f);
    }

    @Test
    public void testTouchTargetBounds() {
        LocalizationUtils.setRtlForTesting(false);
        StripLayoutTab ltrTab = createStripLayoutTab(false);
        ltrTab.setDrawX(10f);
        ltrTab.setWidth(100f);
        assertEquals(
                10f + FOLIO_FOOT_LENGTH_DP, ltrTab.getTouchTargetBounds().left, /* delta= */ 0.f);
        assertEquals(
                10f + 100f - ltrTab.getTabTouchTargetEndOffsetX(),
                ltrTab.getTouchTargetBounds().right,
                /* delta= */ 0.f);

        LocalizationUtils.setRtlForTesting(true);
        StripLayoutTab rtlTab = createStripLayoutTab(false);
        rtlTab.setDrawX(10f);
        rtlTab.setWidth(100f);
        assertEquals(
                10f + rtlTab.getTabTouchTargetEndOffsetX(),
                rtlTab.getTouchTargetBounds().left,
                /* delta= */ 0.f);
        assertEquals(
                10f + 100f - FOLIO_FOOT_LENGTH_DP,
                rtlTab.getTouchTargetBounds().right,
                /* delta= */ 0.f);
    }

    @Test
    public void testSplitViewPosition_TouchTargetsAndAnchorRectsLtrAndRtl() {
        float halfWidth = 100f;
        float overlap = StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;
        float expectedSeamX = 10f + halfWidth - StripLayoutTab.SPLIT_SEAM_INSET_DP;

        // LTR: START is left, END is right; touch targets meet exactly at the inner seam.
        LocalizationUtils.setRtlForTesting(false);
        StripLayoutTab startTab = createStripLayoutTab(false);
        StripLayoutTab endTab = createStripLayoutTab(false);
        SplitTabId splitId = SplitTabId.fromRawToken(new Token(10L, 20L));
        assertFalse(startTab.isSplit());
        startTab.setSplitTabId(splitId);
        endTab.setSplitTabId(splitId);
        assertTrue(startTab.isSplit());
        startTab.setSplitViewPosition(SplitViewPosition.START);
        endTab.setSplitViewPosition(SplitViewPosition.END);
        startTab.setDrawX(10f);
        startTab.setWidth(halfWidth);
        endTab.setDrawX(10f + halfWidth - overlap);
        endTab.setWidth(halfWidth);
        assertEquals(expectedSeamX, startTab.getTouchTargetRight(), /* delta= */ 0.001f);
        assertEquals(expectedSeamX, endTab.getTouchTargetLeft(), /* delta= */ 0.001f);

        Rect startAnchor = new Rect();
        Rect endAnchor = new Rect();
        startTab.getAnchorRect(startAnchor);
        endTab.getAnchorRect(endAnchor);
        float dpToPx = mContext.getResources().getDisplayMetrics().density;
        assertEquals(Math.round((10f + FOLIO_FOOT_LENGTH_DP) * dpToPx), startAnchor.left);
        assertEquals(Math.round(expectedSeamX * dpToPx), startAnchor.right);
        assertEquals(Math.round(expectedSeamX * dpToPx), endAnchor.left);
        assertEquals(
                Math.round((endTab.getDrawX() + halfWidth - FOLIO_FOOT_LENGTH_DP) * dpToPx),
                endAnchor.right);

        // Clearing splitTabId resets SplitViewPosition to NONE.
        startTab.setSplitTabId(null);
        assertFalse(startTab.isSplit());
        assertEquals(SplitViewPosition.NONE, startTab.getSplitViewPosition());

        // RTL: END is left, START is right; touch targets and anchor rects meet at the seam.
        LocalizationUtils.setRtlForTesting(true);
        StripLayoutTab rtlStartTab = createStripLayoutTab(false);
        StripLayoutTab rtlEndTab = createStripLayoutTab(false);
        rtlStartTab.setSplitViewPosition(SplitViewPosition.START);
        rtlEndTab.setSplitViewPosition(SplitViewPosition.END);
        rtlEndTab.setDrawX(10f);
        rtlEndTab.setWidth(halfWidth);
        rtlStartTab.setDrawX(10f + halfWidth - overlap);
        rtlStartTab.setWidth(halfWidth);
        assertEquals(expectedSeamX, rtlEndTab.getTouchTargetRight(), /* delta= */ 0.001f);
        assertEquals(expectedSeamX, rtlStartTab.getTouchTargetLeft(), /* delta= */ 0.001f);

        rtlEndTab.getAnchorRect(endAnchor);
        rtlStartTab.getAnchorRect(startAnchor);
        assertEquals(Math.round(expectedSeamX * dpToPx), endAnchor.right);
        assertEquals(Math.round(expectedSeamX * dpToPx), startAnchor.left);
    }

    @Test
    public void testSplitTab_CloseButtonThresholdAndActiveRetention() {
        LayoutUpdateHost updateHost = Mockito.mock(LayoutUpdateHost.class);
        StripLayoutTabDelegate delegate = new StripLayoutTabDelegate(updateHost);
        TintedCompositorButton newTabButton = Mockito.mock(TintedCompositorButton.class);
        Mockito.when(newTabButton.getDrawX()).thenReturn(500f);

        mNormalTab.setSplitTabId(SplitTabId.fromRawToken(new Token(30L, 40L)));
        mNormalTab.setDrawX(50f);
        mNormalTab.setWidth(StripLayoutTabDelegate.SPLIT_HALF_TAB_WIDTH_MEDIUM);
        delegate.updateTabCloseButtonVisibility(
                mNormalTab,
                /* isLastTab= */ false,
                /* stripLeftFadeWidth= */ 0f,
                /* stripRightFadeWidth= */ 0f,
                /* visibleLeftBound= */ 0f,
                /* visibleRightBound= */ 500f,
                newTabButton,
                /* isFirstLayoutPass= */ true);
        assertTrue(mNormalTab.canShowCloseButton());

        // Narrower than SPLIT_HALF_TAB_WIDTH_MEDIUM hides the close button when inactive, but
        // retains it (and exposes its virtual view) when activated.
        mNormalTab.setWidth(StripLayoutTabDelegate.SPLIT_HALF_TAB_WIDTH_MEDIUM - 10f);
        delegate.updateTabCloseButtonVisibility(
                mNormalTab,
                /* isLastTab= */ false,
                /* stripLeftFadeWidth= */ 0f,
                /* stripRightFadeWidth= */ 0f,
                /* visibleLeftBound= */ 0f,
                /* visibleRightBound= */ 500f,
                newTabButton,
                /* isFirstLayoutPass= */ true);
        assertFalse(mNormalTab.canShowCloseButton());

        delegate.setIsTabActivated(mNormalTab, /* isActivated= */ true);
        delegate.updateTabCloseButtonVisibility(
                mNormalTab,
                /* isLastTab= */ false,
                /* stripLeftFadeWidth= */ 0f,
                /* stripRightFadeWidth= */ 0f,
                /* visibleLeftBound= */ 0f,
                /* visibleRightBound= */ 500f,
                newTabButton,
                /* isFirstLayoutPass= */ true);
        assertTrue(mNormalTab.canShowCloseButton());

        List<VirtualView> virtualViews = new ArrayList<>();
        mNormalTab.getVirtualViews(virtualViews);
        assertTrue(virtualViews.contains(mNormalTab.getCloseButton()));
    }

    @Test
    public void testTintedCompositorButtonBackgroundTint_InvalidatesOnStateAndListChange() {
        TintedCompositorButton closeButton = mNormalTab.getCloseButton();
        ColorStateList csl1 =
                new ColorStateList(
                        new int[][] {
                            new int[] {android.R.attr.state_hovered},
                            new int[] {R.attr.state_peripheral_pressed},
                            new int[] {android.R.attr.state_pressed},
                            new int[] {android.R.attr.state_activated},
                            new int[] {}
                        },
                        new int[] {Color.RED, Color.CYAN, Color.GREEN, Color.BLUE, Color.BLACK});
        closeButton.setBackgroundTint(csl1);
        assertEquals(Color.BLACK, closeButton.getBackgroundTint());

        closeButton.setHovered(true);
        assertEquals(Color.RED, closeButton.getBackgroundTint());

        closeButton.setHovered(false);
        closeButton.setPressed(true);
        assertEquals(Color.GREEN, closeButton.getBackgroundTint());

        closeButton.setPressed(true, /* fromMousePrimaryButton= */ true);
        assertEquals(Color.CYAN, closeButton.getBackgroundTint());

        closeButton.setPressed(false, /* fromMousePrimaryButton= */ false);
        assertEquals(Color.BLACK, closeButton.getBackgroundTint());

        closeButton.setHighlighted(true);
        assertEquals(Color.BLUE, closeButton.getBackgroundTint());

        closeButton.setBackgroundTint(ColorStateList.valueOf(Color.YELLOW));
        assertEquals(Color.YELLOW, closeButton.getBackgroundTint());
    }

    @Test
    @DisableFeatures(TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS)
    public void testStripLayoutGroupTitleCaches_InvalidateOnStateChange() {
        StripLayoutGroupTitle groupTitle =
                new StripLayoutGroupTitle(
                        mContext,
                        mock(StripLayoutGroupTitleDelegate.class),
                        (_, _, _, _) -> {},
                        /* longClickHandler= */ null,
                        (_, _) -> {},
                        /* accessibilityFocusHandler= */ null,
                        /* incognito= */ false,
                        TabGroupId.generateNew());

        groupTitle.updateTint(TabGroupColorId.BLUE);
        @ColorInt int blueTint = groupTitle.getTint();
        assertEquals(
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mContext, TabGroupColorId.BLUE, /* isIncognito= */ false),
                blueTint);

        groupTitle.updateTint(TabGroupColorId.RED);
        @ColorInt int redTint = groupTitle.getTint();
        assertNotEquals(blueTint, redTint);
        assertEquals(
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mContext, TabGroupColorId.RED, /* isIncognito= */ false),
                redTint);

        groupTitle.setIsNonDragReordering(false);
        @ColorInt int dragReorderBg = groupTitle.getReorderBackgroundTint();
        assertEquals(
                TabUiThemeUtil.getReorderBackgroundColor(mContext, /* isIncognito= */ false),
                dragReorderBg);

        groupTitle.setIsNonDragReordering(true);
        @ColorInt int nonDragReorderBg = groupTitle.getReorderBackgroundTint();
        assertNotEquals(dragReorderBg, nonDragReorderBg);
        assertEquals(
                TabUiThemeUtil.getTabStripBackgroundColor(mContext, /* isIncognito= */ false),
                nonDragReorderBg);
    }

    @Test
    public void testSplitViewPosition_AsymmetricPaddingAndCloseButtonOffsets() {
        LocalizationUtils.setRtlForTesting(/* shouldBeRtl= */ false);

        // Tablet density: close button aligns to outer touch target (12dp) or inner seam (14dp).
        StripLayoutTab tabletTab = createStripLayoutTab(/* incognito= */ false);
        assertEquals(12, tabletTab.getCloseButtonOffsetX());
        tabletTab.setSplitViewPosition(SplitViewPosition.START);
        assertEquals(14, tabletTab.getCloseButtonOffsetX());
        tabletTab.setSplitViewPosition(SplitViewPosition.END);
        assertEquals(12, tabletTab.getCloseButtonOffsetX());

        DeviceInfo.setIsDesktopForTesting(/* isDesktop= */ true);
        mContext.getTheme()
                .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, /* force= */ true);
        mContext.getTheme()
                .applyStyle(
                        R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, /* force= */ true);

        StripLayoutTab tab = createStripLayoutTab(/* incognito= */ false);
        tab.setDrawX(100f);
        tab.setWidth(146.5f);

        // NONE: symmetric 26dp outer padding, 24dp desktop close button offset.
        assertEquals(26f, tab.getContentPaddingStart(), /* delta= */ 0.001f);
        assertEquals(26f, tab.getContentPaddingEnd(), /* delta= */ 0.001f);
        assertEquals(0f, tab.getHorizontalPaddingReduction(), /* delta= */ 0.001f);
        assertEquals(24, tab.getCloseButtonOffsetX());
        assertEquals(
                100f + 146.5f - 20f - 24f, tab.getCloseButton().getDrawX(), /* delta= */ 0.001f);

        // START: outer start padding (26dp), inner seam end padding (24dp), 22dp close offset.
        tab.setSplitViewPosition(SplitViewPosition.START);
        assertEquals(26f, tab.getContentPaddingStart(), /* delta= */ 0.001f);
        assertEquals(24f, tab.getContentPaddingEnd(), /* delta= */ 0.001f);
        assertEquals(2f, tab.getHorizontalPaddingReduction(), /* delta= */ 0.001f);
        assertEquals(22, tab.getCloseButtonOffsetX());
        assertEquals(
                100f + 146.5f - 20f - 22f, tab.getCloseButton().getDrawX(), /* delta= */ 0.001f);

        // END: inner seam start padding (24dp), outer end padding (26dp), 24dp close offset.
        tab.setSplitViewPosition(SplitViewPosition.END);
        assertEquals(24f, tab.getContentPaddingStart(), /* delta= */ 0.001f);
        assertEquals(26f, tab.getContentPaddingEnd(), /* delta= */ 0.001f);
        assertEquals(2f, tab.getHorizontalPaddingReduction(), /* delta= */ 0.001f);
        assertEquals(24, tab.getCloseButtonOffsetX());
        assertEquals(
                100f + 146.5f - 20f - 24f, tab.getCloseButton().getDrawX(), /* delta= */ 0.001f);

        // Split halves save 2dp padding, lowering the favicon-hide threshold from 86dp to 84dp.
        tab.getCloseButton().setOpacity(1.f);
        tab.setWidth(85f);
        assertFalse(tab.shouldHideFavicon(/* alertIndicatorIsPresent= */ false));
        tab.setWidth(84f);
        assertTrue(tab.shouldHideFavicon(/* alertIndicatorIsPresent= */ false));
        tab.setSplitViewPosition(SplitViewPosition.NONE);
        tab.setWidth(85f);
        assertTrue(tab.shouldHideFavicon(/* alertIndicatorIsPresent= */ false));
    }

    @Test
    public void testInBounds_Tab() {
        // LTR: the trailing margin extends the touch target on the right.
        LocalizationUtils.setRtlForTesting(false);
        StripLayoutTab ltrTab = createStripLayoutTab(false);
        ltrTab.setDrawX(100f);
        ltrTab.setWidth(100f);
        ltrTab.setTrailingMargin(20f);
        float left = ltrTab.getTouchTargetLeft();
        float right = ltrTab.getTouchTargetRight();
        assertFalse(ltrTab.inBounds(left - 1f));
        assertTrue(ltrTab.inBounds(left));
        assertTrue(ltrTab.inBounds(right + 20f));
        assertFalse(ltrTab.inBounds(right + 21f));

        // RTL: create a new tab so its touch target insets are mirrored, then the trailing margin
        // extends the touch target on the left.
        LocalizationUtils.setRtlForTesting(true);
        StripLayoutTab rtlTab = createStripLayoutTab(false);
        rtlTab.setDrawX(100f);
        rtlTab.setWidth(100f);
        rtlTab.setTrailingMargin(20f);
        left = rtlTab.getTouchTargetLeft();
        right = rtlTab.getTouchTargetRight();
        assertFalse(rtlTab.inBounds(left - 21f));
        assertTrue(rtlTab.inBounds(left - 20f));
        assertTrue(rtlTab.inBounds(right));
        assertFalse(rtlTab.inBounds(right + 1f));
    }

    @Test
    public void testInBounds_GroupTitle() {
        StripLayoutGroupTitle groupTitle =
                new StripLayoutGroupTitle(
                        mContext,
                        mock(StripLayoutGroupTitleDelegate.class),
                        (_, _, _, _) -> {},
                        /* longClickHandler= */ null,
                        (_, _) -> {},
                        /* accessibilityFocusHandler= */ null,
                        /* incognito= */ false,
                        TabGroupId.generateNew());
        groupTitle.setDrawX(100f);
        groupTitle.setWidth(60f);
        groupTitle.setTrailingMargin(20f);

        // Group titles have no horizontal touch target insets: [drawX, drawX + width + margin].
        assertFalse(groupTitle.inBounds(99f));
        assertTrue(groupTitle.inBounds(100f));
        assertTrue(groupTitle.inBounds(180f));
        assertFalse(groupTitle.inBounds(181f));

        // Hidden views are never in bounds.
        groupTitle.setVisible(false);
        assertFalse(groupTitle.inBounds(130f));
    }
}
