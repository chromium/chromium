// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.when;
import static org.robolectric.Robolectric.buildActivity;

import android.app.Activity;
import android.content.Context;
import android.view.View;

import androidx.coordinatorlayout.widget.CoordinatorLayout.LayoutParams;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;

import org.chromium.base.SysUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.HoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabHoverCardView;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.url.JUnitTestGURLs;

import java.util.List;

/** Unit tests for {@link TabHoverCardView} positioning on the tab strip. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
public class StripTabHoverCardPositionUnitTest {

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mHoveredTab;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabContentManager mTabContentManager;

    private final SettableMonotonicObservableSupplier<TabContentManager>
            mTabContentManagerSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createMonotonic();

    private static final float STRIP_STACK_HEIGHT = 500.f;
    private static final float TAB_WIDTH = 100f;

    private TabHoverCardView mTabHoverCardView;
    private Context mContext;
    private int mHoverCardWidth;

    @Before
    public void setUp() {
        mTabContentManagerSupplier.set(mTabContentManager);

        Activity activity = buildActivity(Activity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mTabHoverCardView =
                (TabHoverCardView)
                        activity.getLayoutInflater().inflate(R.layout.tab_hover_card_holder, null);

        mContext = mTabHoverCardView.getContext();
        mContext.getResources().getDisplayMetrics().density = 1f;

        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mTabModelSupplier);
        mTabHoverCardView.initialize(mTabModelSelector, mTabContentManagerSupplier);

        mHoverCardWidth =
                mContext.getResources().getDimensionPixelSize(R.dimen.tab_hover_card_width);
        // Set window width large enough to prevent window edge clamping in position tests.
        mContext.getResources().getDisplayMetrics().widthPixels = (int) (mHoverCardWidth * 2);

        mTabHoverCardView.setLayoutParams(new LayoutParams(mHoverCardWidth, 200));

        SysUtils.setIsLowEndDeviceForTesting(false);
    }

    @Test
    public void show() {
        var url = JUnitTestGURLs.EXAMPLE_URL;
        var title = "Tab 1";
        when(mHoveredTab.getTitle()).thenReturn(title);
        when(mHoveredTab.getUrl()).thenReturn(url);
        when(mHoveredTab.getId()).thenReturn(1);

        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, false, 10, 20, STRIP_STACK_HEIGHT, 0f);
        mTabHoverCardView.show(mHoveredTab, position[0], position[1]);

        assertEquals(position[0], mTabHoverCardView.getX(), 0f);
        assertEquals(position[1], mTabHoverCardView.getY(), 0f);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());
    }

    @Test
    public void hoverCardOffsetsByStripTopPadding() {
        var url = JUnitTestGURLs.EXAMPLE_URL;
        var title = "Tab 1";
        var topPadding = 10f;
        when(mHoveredTab.getTitle()).thenReturn(title);
        when(mHoveredTab.getUrl()).thenReturn(url);
        when(mHoveredTab.getId()).thenReturn(1);

        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, false, 10, 20, STRIP_STACK_HEIGHT, topPadding);
        mTabHoverCardView.show(mHoveredTab, position[0], position[1]);

        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        assertEquals(
                STRIP_STACK_HEIGHT + topPadding - cardShadowLength, mTabHoverCardView.getY(), 0f);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());
    }

    @Test
    public void getHoverCardPosition() {
        // Set simulated hovered tab drawX for expected hover card position.
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, false, 10, 0, STRIP_STACK_HEIGHT, 0f);
        float inactiveTabCardXOffset =
                mContext.getResources().getDimension(R.dimen.inactive_tab_hover_card_x_offset);
        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        assertEquals(
                "Card x position is incorrect.",
                10f + inactiveTabCardXOffset - cardShadowLength,
                position[0],
                0f);
        assertEquals(
                "Card y position is incorrect.",
                STRIP_STACK_HEIGHT - cardShadowLength,
                position[1],
                0f);
    }

    @Test
    public void getHoverCardPosition_NonZeroStripTopPadding() {
        float topPadding = 20f;
        // Set simulated hovered tab drawX for expected hover card position.
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, false, 10, 0, STRIP_STACK_HEIGHT, topPadding);
        float inactiveTabCardXOffset =
                mContext.getResources().getDimension(R.dimen.inactive_tab_hover_card_x_offset);
        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        assertEquals(
                "Card x position is incorrect.",
                10f + inactiveTabCardXOffset - cardShadowLength,
                position[0],
                0f);
        assertEquals(
                "Card y position is incorrect.",
                STRIP_STACK_HEIGHT + topPadding - cardShadowLength,
                position[1],
                0f);
    }

    @Test
    public void getHoverCardPosition_CardWidthExceedsWindowWidth() {
        // Set window width to be slightly smaller than the default card width.
        mContext.getResources().getDisplayMetrics().widthPixels = (int) (mHoverCardWidth - 1);

        // Set simulated hovered tab drawX for expected hover card position.
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, true, 20f, TAB_WIDTH, STRIP_STACK_HEIGHT, 0f);
        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        assertEquals("Card x position is incorrect.", 20f - cardShadowLength, position[0], 0f);
        assertEquals(
                "Card y position is incorrect.",
                STRIP_STACK_HEIGHT - cardShadowLength,
                position[1],
                0f);
    }

    @Test
    public void cardWidthAcrossWindowResizes() {
        // Set window width to be slightly smaller than the default card width.
        mContext.getResources().getDisplayMetrics().widthPixels = (int) (mHoverCardWidth - 1);
        assertEquals(
                "Card width within small window is incorrect.",
                Math.round(0.9f * (mHoverCardWidth - 1)),
                HoverCardView.getHoverCardWidthPx(mContext));

        // Set window width to be big enough to accommodate the default card width.
        mContext.getResources().getDisplayMetrics().widthPixels = (int) (mHoverCardWidth * 2);
        assertEquals(
                "Card width within big window is incorrect.",
                mHoverCardWidth,
                HoverCardView.getHoverCardWidthPx(mContext));
    }

    @Test
    public void getHoverCardPosition_CardCrossesWindowBounds() {
        float windowHorizontalMargin =
                mContext.getResources()
                        .getDimension(R.dimen.tab_hover_card_window_horizontal_margin);

        // Assume that the tab's hover card is positioned beyond the left edge of the app window.
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, true, -1f, TAB_WIDTH, STRIP_STACK_HEIGHT, 0f);
        assertEquals(
                "Card should maintain a minimum margin from the left edge of the app window.",
                windowHorizontalMargin,
                position[0],
                0f);

        // Assume that the tab's hover card extends beyond the right edge of the app window.
        int windowWidth = mContext.getResources().getDisplayMetrics().widthPixels;
        position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView,
                        true,
                        windowWidth - mHoverCardWidth + 1f,
                        TAB_WIDTH,
                        STRIP_STACK_HEIGHT,
                        0f);
        assertEquals(
                "Card should maintain a minimum margin from the right edge of the app window.",
                windowWidth - mHoverCardWidth - windowHorizontalMargin,
                position[0],
                0f);
    }

    @Test
    public void getHoverCardPosition_RtlLayout() {
        LocalizationUtils.setRtlForTesting(true);

        // Set simulated hovered tab drawX and width for expected hover card position.
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, false, 40, mHoverCardWidth - 2f, STRIP_STACK_HEIGHT, 0f);
        float detachedCardOffset =
                mContext.getResources().getDimension(R.dimen.inactive_tab_hover_card_x_offset);
        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        assertEquals(
                "Card x position is incorrect.",
                38f - detachedCardOffset - cardShadowLength,
                position[0],
                0f);
    }

    @Test
    public void getHoverCardPosition_GroupHoverCardWidth_RtlAndRightClamp() {
        Activity activity = buildActivity(Activity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        TabGroupHoverCardView groupHoverCardView =
                (TabGroupHoverCardView)
                        activity.getLayoutInflater()
                                .inflate(R.layout.tab_group_hover_card_holder, null);
        groupHoverCardView.bindData("Group", List.of("Tab 1"), /* excessCount= */ 0, false);

        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        float windowHorizontalMargin =
                mContext.getResources()
                        .getDimension(R.dimen.tab_hover_card_window_horizontal_margin);
        int windowWidth = mContext.getResources().getDisplayMetrics().widthPixels;

        // 1. LTR clamping at right window edge uses the measured group card width.
        float[] ltrPosition =
                StripLayoutUtils.getHoverCardPosition(
                        groupHoverCardView, true, windowWidth, TAB_WIDTH, STRIP_STACK_HEIGHT, 0f);
        int measuredWidth = groupHoverCardView.getMeasuredWidth();
        assertEquals(
                "Group card should clamp using its measured width from the right window edge.",
                windowWidth - measuredWidth - windowHorizontalMargin,
                ltrPosition[0],
                0f);

        // 2. RTL placement aligns the group card's right edge with the group title's right edge.
        LocalizationUtils.setRtlForTesting(true);
        float groupTitleX = 300f;
        float[] rtlPosition =
                StripLayoutUtils.getHoverCardPosition(
                        groupHoverCardView, true, groupTitleX, TAB_WIDTH, STRIP_STACK_HEIGHT, 0f);
        assertEquals(
                "Group card right edge should align with group title right edge in RTL.",
                groupTitleX - (measuredWidth - TAB_WIDTH) - cardShadowLength,
                rtlPosition[0],
                0f);
    }

    @Test
    public void getHoverCardPosition_LowEndDevice() {
        SysUtils.setIsLowEndDeviceForTesting(true);

        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView, false, 10f, TAB_WIDTH, STRIP_STACK_HEIGHT, 0f);
        float detachedCardOffset =
                mContext.getResources().getDimension(R.dimen.inactive_tab_hover_card_x_offset);
        float cardShadowLength =
                mContext.getResources().getDimension(R.dimen.popup_menu_shadow_length);
        assertEquals(
                "Card x position is incorrect.",
                10f + detachedCardOffset - cardShadowLength,
                position[0],
                0f);
        assertEquals(
                "Card y position is incorrect.",
                STRIP_STACK_HEIGHT - cardShadowLength,
                position[1],
                0f);
    }
}
