// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil.FOLIO_FOOT_LENGTH_DP;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.view.ContextThemeWrapper;

import androidx.annotation.ColorInt;
import androidx.test.core.app.ApplicationProvider;

import com.google.android.material.color.MaterialColors;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton.ButtonType;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton.TooltipHandler;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorTextButton;
import org.chromium.chrome.browser.compositor.overlays.strip.NtbWebUiCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutGroupTitle;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTab;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTrailingButtonsCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnClickHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnKeyboardFocusHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnLongClickHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.TabLoadTracker.TabLoadTrackerCallback;
import org.chromium.chrome.browser.compositor.scene_layer.TabStripSceneLayer.NativeTabStripSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.BeginBuildingFrameArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.ButtonArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.GlicButtonArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.GroupIndicatorArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.LinkDropIndicatorArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.NtbWebUiArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.TabLayerArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.TabStripFadeArgs;
import org.chromium.chrome.browser.compositor.scene_layer.TestTabStripSceneLayerJni.TabStripLayerArgs;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.resources.ResourceManager;

import java.util.List;

/** Tests for {@link TabStripSceneLayer}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
public class TabStripSceneLayerTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private StripLayoutHelperManager mStripLayoutHelperManager;
    @Mock private ResourceManager mResourceManager;
    @Mock private LayerTitleCache mLayerTitleCache;
    @Mock private SceneLayer mSceneLayer;
    @Mock private TooltipHandler mTooltipHandler;
    @Mock private StripLayoutViewOnClickHandler mOnClickHandler;
    @Mock private StripLayoutViewOnLongClickHandler mOnLongClickHandler;
    @Mock private StripLayoutViewOnKeyboardFocusHandler mKeyboardFocusHandler;
    @Mock private TabLoadTrackerCallback mTabLoadTrackerCallback;
    @Mock private LayoutUpdateHost mLayoutUpdateHost;
    private TintedCompositorButton mGlicDismissButton;
    @Mock private TintedCompositorButton mCloseButton;
    @Mock private StripLayoutGroupTitle mStripGroupTitle;
    @Mock private StripLayoutTrailingButtonsCoordinator mTrailingButtonsCoordinator;
    @Mock private StripLayoutHelper mStripLayoutHelper;
    @Mock private TintedCompositorButton mTabSearchButton;

    private static final float DP_TO_PX = 1.f;
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();

    private TestTabStripSceneLayerJni mTestJni;
    private TintedCompositorTextButton mGlicButton;
    private TintedCompositorButton mModelSelectorButton;
    private TintedCompositorButton mNewTabButton;
    private Context mContext;
    private TabStripSceneLayer mTabStripSceneLayer;
    private JniRawPtr<NativeTabStripSceneLayer> mNativePtr;
    private StripLayoutTab mStripLayoutTab;
    private StripLayoutTab[] mStripLayoutTabs;
    private StripLayoutGroupTitle[] mStripGroupTitles;

    public TabStripSceneLayerTest() {}

    @Before
    public void beforeTest() {
        mNativePtr = JniRawPtr.createForTesting(1L);
        mTestJni = new TestTabStripSceneLayerJni(mNativePtr);
        TabStripSceneLayerJni.setInstanceForTesting(mTestJni);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        TabStripSceneLayer.setTestFlag(true);
        initializeTest();
    }

    @After
    public void tearDown() {
        mNativePtr.release();
        TabStripSceneLayer.setTestFlag(false);
    }

    private void initializeTest() {
        mTabStripSceneLayer = new TabStripSceneLayer(mContext, /* activityCreationUptimeMs= */ 0L);
        mGlicDismissButton =
                new TintedCompositorButton(
                        mContext,
                        false,
                        ButtonType.GLIC_DISMISS_NUDGE,
                        null,
                        24.f,
                        24.f,
                        mTooltipHandler,
                        mOnClickHandler,
                        mKeyboardFocusHandler,
                        R.drawable.btn_close,
                        Resources.ID_NULL,
                        8.f);
        mGlicButton =
                new TintedCompositorTextButton(
                        mContext,
                        false,
                        ButtonType.GLIC,
                        null,
                        32.f,
                        32.f,
                        mTooltipHandler,
                        mOnClickHandler,
                        mKeyboardFocusHandler,
                        R.drawable.ic_spark_4c_16dp,
                        8.f,
                        /* hasLongClickAction= */ false,
                        mGlicDismissButton);
        mModelSelectorButton =
                new TintedCompositorButton(
                        mContext,
                        false,
                        ButtonType.INCOGNITO_SWITCHER,
                        null,
                        32.f,
                        32.f,
                        mTooltipHandler,
                        mOnClickHandler,
                        mKeyboardFocusHandler,
                        R.drawable.ic_incognito,
                        R.drawable.bg_circle_tab_strip_button,
                        8.f);
        mNewTabButton =
                new TintedCompositorButton(
                        mContext,
                        false,
                        ButtonType.NEW_TAB,
                        null,
                        32.f,
                        32.f,
                        mTooltipHandler,
                        mOnClickHandler,
                        mKeyboardFocusHandler,
                        R.drawable.ic_new_tab_button,
                        R.drawable.bg_circle_tab_strip_button,
                        8.f);
        mStripLayoutTab =
                spy(
                        new StripLayoutTab(
                                mContext,
                                1,
                                mOnClickHandler,
                                mOnLongClickHandler,
                                mKeyboardFocusHandler,
                                /* accessibilityFocusHandler= */ null,
                                mTabLoadTrackerCallback,
                                mLayoutUpdateHost,
                                false,
                                false,
                                /* alertState= */ TabAlert.NONE));
        mTabStripSceneLayer.initializeNativeForTesting();
        mStripLayoutTabs = new StripLayoutTab[] {mStripLayoutTab};
        mStripGroupTitles = new StripLayoutGroupTitle[] {mStripGroupTitle};
        when(mStripLayoutHelperManager.getNewTabButton()).thenReturn(mNewTabButton);
        when(mStripLayoutHelperManager.getActiveStripLayoutHelper()).thenReturn(mStripLayoutHelper);
        when(mStripLayoutHelper.getTabSearchButton()).thenReturn(mTabSearchButton);
        when(mTrailingButtonsCoordinator.getGlicButton()).thenReturn(mGlicButton);
        when(mTrailingButtonsCoordinator.getModelSelectorButton()).thenReturn(mModelSelectorButton);
        when(mStripLayoutTab.getCloseButton()).thenReturn(mCloseButton);
        when(mStripGroupTitle.getTabGroupId()).thenReturn(TAB_GROUP_ID);
    }

    @Test
    public void testSetContentTree() {
        mTabStripSceneLayer.setContentTree(mSceneLayer);
        assertEquals(mSceneLayer, assertSingle(mTestJni.contentTrees));
    }

    @Test
    public void testPushAndUpdateStrip() {
        float leftPadding = 10f;
        float rightPadding = 20f;
        float topPadding = 5f;
        // Call the method being tested.
        mTabStripSceneLayer.pushAndUpdateStrip(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                mLayerTitleCache,
                mResourceManager,
                mStripLayoutTabs,
                new StripLayoutGroupTitle[0],
                1.f,
                Color.YELLOW,
                0.3f,
                leftPadding,
                rightPadding,
                topPadding);

        // Verify JNI calls.
        BeginBuildingFrameArgs beginArgs = assertSingle(mTestJni.beginBuildingFrameArgs);
        assertTrue(beginArgs.visible);
        assertEquals(mResourceManager, beginArgs.resourceManager);
        assertEquals(mLayerTitleCache, beginArgs.layerTitleCache);

        ButtonArgs modelSelectorArgs = assertSingle(mTestJni.modelSelectorButtonArgs);
        assertEquals(mModelSelectorButton.getResourceId(), modelSelectorArgs.resourceId);
        assertEquals(
                mModelSelectorButton.getBackgroundResourceId(),
                modelSelectorArgs.backgroundResourceId);
        assertEquals(mModelSelectorButton.getDrawX(), modelSelectorArgs.x, 0.f);
        assertEquals(mModelSelectorButton.getDrawY(), modelSelectorArgs.y, 0.f);
        assertTrue(modelSelectorArgs.visible);
        assertFalse(modelSelectorArgs.isHovered);
        assertEquals(mModelSelectorButton.getTint(), modelSelectorArgs.tint);
        assertEquals(mModelSelectorButton.getBackgroundTint(), modelSelectorArgs.backgroundTint);
        assertEquals(mModelSelectorButton.getOpacity(), modelSelectorArgs.buttonAlpha, 0.f);
        assertFalse(modelSelectorArgs.isKeyboardFocused);
        assertEquals(
                R.drawable.circular_button_keyfocus, modelSelectorArgs.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), modelSelectorArgs.keyboardFocusRingColor);

        ButtonArgs newTabArgs = assertSingle(mTestJni.newTabButtonArgs);
        assertEquals(mNewTabButton.getDrawX() * DP_TO_PX, newTabArgs.x, 0.f);
        assertEquals(mNewTabButton.getDrawY() * DP_TO_PX, newTabArgs.y, 0.f);
        assertEquals(mNewTabButton.isVisible(), newTabArgs.visible);
        assertEquals(mNewTabButton.isHovered(), newTabArgs.isHovered);
        assertFalse(newTabArgs.isKeyboardFocused);
        assertEquals(R.drawable.circular_button_keyfocus, newTabArgs.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), newTabArgs.keyboardFocusRingColor);

        assertEquals(2, mTestJni.tabStripFadeArgs.size());
        TabStripFadeArgs leftFade = mTestJni.tabStripFadeArgs.get(0);
        assertTrue(leftFade.isLeft);
        assertEquals(0, leftFade.fadeColor);
        assertEquals(0.f, leftFade.opacity, 0.f);
        assertEquals(0.f, leftFade.gradientWidthPx, 0.f);
        assertEquals(0.f, leftFade.opaqueWidthPx, 0.f);
        assertEquals(leftPadding, leftFade.paddingPx, 0.f);

        TabStripFadeArgs rightFade = mTestJni.tabStripFadeArgs.get(1);
        assertFalse(rightFade.isLeft);
        assertEquals(0, rightFade.fadeColor);
        assertEquals(0.f, rightFade.opacity, 0.f);
        assertEquals(0.f, rightFade.gradientWidthPx, 0.f);
        assertEquals(0.f, rightFade.opaqueWidthPx, 0.f);
        assertEquals(rightPadding, rightFade.paddingPx, 0.f);

        TabStripLayerArgs layerArgs = assertSingle(mTestJni.tabStripLayerArgs);
        assertEquals(1.f, layerArgs.yOffset, 0.f);
        assertEquals(Color.YELLOW, layerArgs.scrimColor);
        assertEquals(0.3f, layerArgs.scrimOpacity, 0.f);
        assertEquals(leftPadding, layerArgs.leftPaddingPx, 0.f);
        assertEquals(rightPadding, layerArgs.rightPaddingPx, 0.f);
        assertEquals(topPadding, layerArgs.topPaddingPx, 0.f);

        assertEquals(1, mTestJni.finishBuildingFrameCount);
    }

    @Test
    public void testUpdateStrip_tabNotFocusedTabInTabGroup_keyboardFocused() {
        when(mStripLayoutTab.isKeyboardFocused()).thenReturn(true);
        mTabStripSceneLayer.pushStripTabs(
                mStripLayoutHelperManager, new StripLayoutTab[] {mStripLayoutTab});
        TabLayerArgs args = assertSingle(mTestJni.tabLayerArgs);
        assertTabFocusRingCommonFields(args);
        assertFalse(args.isCloseKeyboardFocused);
        assertFalse(args.shouldShowTabOutline);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.tabstrip_keyfocus_8dp, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
    }

    @Test
    public void testUpdateStrip_tabNotFocusedTabInTabGroup_keyboardFocused_incognito() {
        when(mStripLayoutTab.isIncognito()).thenReturn(true);
        when(mStripLayoutTab.isKeyboardFocused()).thenReturn(true);
        mTabStripSceneLayer.pushStripTabs(
                mStripLayoutHelperManager, new StripLayoutTab[] {mStripLayoutTab});
        TabLayerArgs args = assertSingle(mTestJni.tabLayerArgs);
        assertTabFocusRingCommonFields(args);
        assertFalse(args.isCloseKeyboardFocused);
        assertFalse(args.shouldShowTabOutline);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.tabstrip_keyfocus_8dp, args.keyboardFocusRingResourceId);
        assertEquals(mContext.getColor(R.color.baseline_neutral_90), args.keyboardFocusRingColor);
    }

    @Test
    public void testUpdateStrip_focusedTabInTabGroup_keyboardFocused() {
        when(mStripLayoutTab.isKeyboardFocused()).thenReturn(true);
        when(mStripLayoutHelperManager.shouldShowTabOutline(mStripLayoutTab)).thenReturn(true);
        mTabStripSceneLayer.pushStripTabs(
                mStripLayoutHelperManager, new StripLayoutTab[] {mStripLayoutTab});
        TabLayerArgs args = assertSingle(mTestJni.tabLayerArgs);
        assertTabFocusRingCommonFields(args);
        assertFalse(args.isCloseKeyboardFocused);
        assertTrue(args.shouldShowTabOutline);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.tabstrip_keyfocus_10dp, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
    }

    @Test
    public void testUpdateStrip_closeButton_keyboardFocused() {
        when(mCloseButton.isKeyboardFocused()).thenReturn(true);
        mTabStripSceneLayer.pushStripTabs(
                mStripLayoutHelperManager, new StripLayoutTab[] {mStripLayoutTab});
        TabLayerArgs args = assertSingle(mTestJni.tabLayerArgs);
        assertTabFocusRingCommonFields(args);
        assertTrue(args.isCloseKeyboardFocused);
        assertFalse(args.shouldShowTabOutline);
        assertFalse(args.isKeyboardFocused);
        assertEquals(R.drawable.tabstrip_keyfocus_8dp, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
    }

    @Test
    public void testPushStripTabs_splitViewStartAndEndLtrAndRtl() {
        verifySplitViewPlumbing(
                /* isRtl= */ false,
                /* expectedNormalDesktopMinTabWidth= */ 0.f,
                /* expectedSplitDesktopMinTabWidth= */ 0.f);

        mTestJni.tabLayerArgs.clear();
        DeviceInfo.setIsDesktopForTesting(/* isDesktop= */ true);
        verifySplitViewPlumbing(
                /* isRtl= */ true,
                /* expectedNormalDesktopMinTabWidth= */ 68.f,
                /* expectedSplitDesktopMinTabWidth= */ 66.f);
    }

    private StripLayoutTab createSplitTab(int id, @SplitViewPosition int splitViewPosition) {
        StripLayoutTab tab =
                new StripLayoutTab(
                        mContext,
                        id,
                        mOnClickHandler,
                        mOnLongClickHandler,
                        mKeyboardFocusHandler,
                        /* accessibilityFocusHandler= */ null,
                        mTabLoadTrackerCallback,
                        mLayoutUpdateHost,
                        /* incognito= */ false,
                        /* isPinned= */ false,
                        TabAlert.NONE);
        tab.setSplitViewPosition(splitViewPosition);
        return tab;
    }

    private void verifySplitViewPlumbing(
            boolean isRtl,
            float expectedNormalDesktopMinTabWidth,
            float expectedSplitDesktopMinTabWidth) {
        LocalizationUtils.setRtlForTesting(/* shouldBeRtl= */ isRtl);
        StripLayoutTab normalTab = createSplitTab(/* id= */ 9, SplitViewPosition.NONE);
        StripLayoutTab startTab = createSplitTab(/* id= */ 10, SplitViewPosition.START);
        StripLayoutTab endTab = createSplitTab(/* id= */ 11, SplitViewPosition.END);

        // Use fractional drawX and half-width (146.5dp) to verify pixel-aligned seam insets.
        float halfWidth = 146.5f;
        float leftX = 0.6f;
        float rightX = leftX + halfWidth - StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;
        normalTab.setWidth(halfWidth);
        startTab.setWidth(halfWidth);
        endTab.setWidth(halfWidth);
        if (isRtl) {
            endTab.setDrawX(leftX);
            startTab.setDrawX(rightX);
        } else {
            startTab.setDrawX(leftX);
            endTab.setDrawX(rightX);
        }

        // At density=1: leftX rounds to 1, rightX (119.1) rounds to 119, halfWidth rounds to 147.
        // Shared seamXDp = 0.6 + 146.5 - 14 = 133.1 -> seamXPx = 133.
        // Left half inset = (1 + 147) - 133 = 15px; right half inset = 133 - 119 = 14px.
        int expectedStartSeamInset = isRtl ? 14 : 15;
        int expectedEndSeamInset = isRtl ? 15 : 14;

        mTabStripSceneLayer.pushStripTabs(
                mStripLayoutHelperManager, new StripLayoutTab[] {normalTab, startTab, endTab});

        verifySplitTabLayer(
                /* id= */ 9,
                /* width= */ 147.f,
                /* contentPaddingStart= */ 26.f,
                /* contentPaddingEnd= */ 26.f,
                expectedNormalDesktopMinTabWidth,
                SplitViewPosition.NONE,
                /* splitSeamInset= */ 0);
        verifySplitTabLayer(
                /* id= */ 10,
                /* width= */ 147.f,
                /* contentPaddingStart= */ 26.f,
                /* contentPaddingEnd= */ 24.f,
                expectedSplitDesktopMinTabWidth,
                SplitViewPosition.START,
                expectedStartSeamInset);
        verifySplitTabLayer(
                /* id= */ 11,
                /* width= */ 147.f,
                /* contentPaddingStart= */ 24.f,
                /* contentPaddingEnd= */ 26.f,
                expectedSplitDesktopMinTabWidth,
                SplitViewPosition.END,
                expectedEndSeamInset);
    }

    private void verifySplitTabLayer(
            int id,
            float width,
            float contentPaddingStart,
            float contentPaddingEnd,
            float desktopMinTabWidth,
            @SplitViewPosition int splitViewPosition,
            int splitSeamInset) {
        TabLayerArgs args =
                mTestJni.tabLayerArgs.stream()
                        .filter(a -> a.id == id)
                        .findFirst()
                        .orElseThrow(
                                () -> new AssertionError("No putStripTabLayer call for tab " + id));
        assertEquals(width, args.width, 0.f);
        assertEquals(contentPaddingStart, args.contentPaddingStart, 0.f);
        assertEquals(contentPaddingEnd, args.contentPaddingEnd, 0.f);
        assertEquals(desktopMinTabWidth, args.desktopMinTabWidth, 0.f);
        assertEquals(splitViewPosition, args.splitViewPosition);
        assertEquals(splitSeamInset, args.splitSeamInset);
    }

    @Test
    public void testUpdateStrip_tabGroup_keyboardFocused() {
        when(mStripGroupTitle.isKeyboardFocused()).thenReturn(true);
        mTabStripSceneLayer.pushGroupIndicators(mStripGroupTitles);
        GroupIndicatorArgs args = assertSingle(mTestJni.groupIndicatorArgs);
        assertEquals(TAB_GROUP_ID, args.groupId);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.tabstrip_keyfocus_11dp, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
        assertEquals(
                mContext.getResources().getDimensionPixelSize(R.dimen.tabstrip_keyfocus_offset),
                args.keyboardFocusRingOffset);
        assertEquals(
                mContext.getResources().getDimensionPixelSize(R.dimen.tabstrip_strokewidth),
                args.keyboardFocusRingWidth);
    }

    @Test
    public void testUpdateNewTabButton() {
        mNewTabButton.setKeyboardFocused(true);
        mTabStripSceneLayer.pushButtonsAndBackground(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                0,
                0,
                0.0f,
                0.0f,
                0.0f,
                0.0f);
        ButtonArgs args = assertSingle(mTestJni.newTabButtonArgs);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.circular_button_keyfocus, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
    }

    @Test
    public void testUpdateNtbWebUi() {
        float topPadding = 5.f;
        mNewTabButton.setDrawX(100.f);
        mNewTabButton.setDrawY(3.f);
        mNewTabButton.setTouchTargetInsets(null, topPadding, null, -topPadding);
        JniRawPtr<NtbWebUiCoordinator.NativeTabStripNtbWebUiHost> ntbWebUiHost =
                JniRawPtr.createForTesting(2L);
        when(mStripLayoutHelperManager.getNtbWebUiNativePtr()).thenReturn(ntbWebUiHost);

        float topPaddingPx = topPadding * DP_TO_PX;
        mTabStripSceneLayer.pushButtonsAndBackground(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                0,
                0,
                0.0f,
                0.0f,
                0.0f,
                topPaddingPx);

        var touchTarget = mNewTabButton.getTouchTargetBounds();
        NtbWebUiArgs args = assertSingle(mTestJni.ntbWebUiArgs);
        assertEquals(ntbWebUiHost, args.host);
        assertEquals(Math.round(touchTarget.left * DP_TO_PX), args.x, 0.f);
        assertEquals(Math.round(touchTarget.top * DP_TO_PX - topPaddingPx), args.y, 0.f);
        assertEquals(Math.round(touchTarget.width() * DP_TO_PX), args.width, 0.f);
        assertEquals(Math.round(touchTarget.height() * DP_TO_PX), args.height, 0.f);
        ntbWebUiHost.release();
    }

    @Test
    public void testUpdateGlicButton() {
        Resources res = mContext.getResources();
        mGlicButton.setKeyboardFocused(true);
        mTabStripSceneLayer.pushButtonsAndBackground(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                0,
                0,
                0.0f,
                0.0f,
                0.0f,
                0.0f);
        GlicButtonArgs args = assertSingle(mTestJni.glicButtonArgs);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.glic_button_keyfocus, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_start_padding),
                args.buttonStartPadding,
                0.f);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_icon_text_padding),
                args.buttonTextPadding,
                0.f);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_corner_radius),
                args.cornerRadiusOuter,
                0.f);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_corner_radius),
                args.cornerRadiusInner,
                0.f);
    }

    @Test
    public void testUpdateGlicActorButton() {
        Resources res = mContext.getResources();
        when(mTrailingButtonsCoordinator.getGlicActorButton()).thenReturn(mGlicButton);
        mGlicButton.setKeyboardFocused(true);
        mTabStripSceneLayer.pushButtonsAndBackground(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                0,
                0,
                0.0f,
                0.0f,
                0.0f,
                0.0f);
        GlicButtonArgs args = assertSingle(mTestJni.glicActorButtonArgs);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.glic_split_button_keyfocus, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_start_padding),
                args.buttonStartPadding,
                0.f);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_icon_text_padding),
                args.buttonTextPadding,
                0.f);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_inner_corner_radius),
                args.cornerRadiusOuter,
                0.f);
        assertEquals(
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_corner_radius),
                args.cornerRadiusInner,
                0.f);
    }

    @Test
    public void testUpdateModelSelectorButton() {
        mModelSelectorButton.setKeyboardFocused(true);
        mTabStripSceneLayer.pushButtonsAndBackground(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                0,
                0,
                0.0f,
                0.0f,
                0.0f,
                0.0f);
        ButtonArgs args = assertSingle(mTestJni.modelSelectorButtonArgs);
        assertTrue(args.isKeyboardFocused);
        assertEquals(R.drawable.circular_button_keyfocus, args.keyboardFocusRingResourceId);
        assertEquals(getExpectedNormalFocusRingColor(), args.keyboardFocusRingColor);
    }

    @Test
    public void testPushAndUpdateStrip_PushesLinkDropIndicator() {
        mTabStripSceneLayer.pushAndUpdateStrip(
                mStripLayoutHelperManager,
                mTrailingButtonsCoordinator,
                mLayerTitleCache,
                mResourceManager,
                mStripLayoutTabs,
                new StripLayoutGroupTitle[0],
                1.f,
                Color.YELLOW,
                0.f,
                0.f,
                0.f,
                0.f);
        LinkDropIndicatorArgs args = assertSingle(mTestJni.linkDropIndicatorArgs);
        assertEquals(R.drawable.ic_tab_strip_drop_arrow, args.resourceId);
        assertFalse(args.visible);
    }

    @Test
    @Config(qualifiers = "sw600dp-xhdpi")
    public void testPushLinkDropIndicator_Visible() {
        // Use a density other than 1 to verify the dp to px conversion.
        when(mStripLayoutHelper.isLinkDropIndicatorVisible()).thenReturn(true);
        when(mStripLayoutHelper.getLinkDropIndicatorXDp()).thenReturn(50.f);

        mTabStripSceneLayer.pushLinkDropIndicator(mStripLayoutHelperManager);
        LinkDropIndicatorArgs args = assertSingle(mTestJni.linkDropIndicatorArgs);
        assertEquals(R.drawable.ic_tab_strip_drop_arrow, args.resourceId);
        assertEquals(100.f, args.centerXPx, 0.f);
        assertTrue(args.visible);
        assertEquals(SemanticColorUtils.getColorOutline(mContext), args.tint);
    }

    @Test
    public void testPushLinkDropIndicator_Incognito() {
        when(mStripLayoutHelperManager.isIncognito()).thenReturn(true);
        when(mStripLayoutHelper.isLinkDropIndicatorVisible()).thenReturn(true);

        mTabStripSceneLayer.pushLinkDropIndicator(mStripLayoutHelperManager);
        LinkDropIndicatorArgs args = assertSingle(mTestJni.linkDropIndicatorArgs);
        assertEquals(R.drawable.ic_tab_strip_drop_arrow, args.resourceId);
        assertTrue(args.visible);
        assertEquals(mContext.getColor(R.color.baseline_neutral_variant_60), args.tint);
    }

    @Test
    public void testFocusRingColor_UsesPerViewIncognito() {
        @ColorInt
        int normalColor =
                ChromeColors.getKeyboardFocusRingColor(mContext, /* isIncognito= */ false);
        @ColorInt
        int incognitoColor =
                ChromeColors.getKeyboardFocusRingColor(mContext, /* isIncognito= */ true);
        assertNotEquals(normalColor, incognitoColor);

        int expectedOffset = TabUiThemeUtil.getFocusRingOffset(mContext);
        int expectedLineWidth = TabUiThemeUtil.getLineWidth(mContext);

        when(mStripGroupTitle.isIncognito()).thenReturn(false);
        mTabStripSceneLayer.pushGroupIndicators(mStripGroupTitles);

        when(mStripGroupTitle.isIncognito()).thenReturn(true);
        mTabStripSceneLayer.pushGroupIndicators(mStripGroupTitles);

        assertEquals(2, mTestJni.groupIndicatorArgs.size());
        GroupIndicatorArgs normalArgs = mTestJni.groupIndicatorArgs.get(0);
        assertEquals(TAB_GROUP_ID, normalArgs.groupId);
        assertEquals(normalColor, normalArgs.keyboardFocusRingColor);
        assertEquals(expectedOffset, normalArgs.keyboardFocusRingOffset);
        assertEquals(expectedLineWidth, normalArgs.keyboardFocusRingWidth);

        GroupIndicatorArgs incognitoArgs = mTestJni.groupIndicatorArgs.get(1);
        assertEquals(TAB_GROUP_ID, incognitoArgs.groupId);
        assertEquals(incognitoColor, incognitoArgs.keyboardFocusRingColor);
        assertEquals(expectedOffset, incognitoArgs.keyboardFocusRingOffset);
        assertEquals(expectedLineWidth, incognitoArgs.keyboardFocusRingWidth);
    }

    private @ColorInt int getExpectedNormalFocusRingColor() {
        return MaterialColors.getColor(mContext, R.attr.colorPrimary, /* defaultValue= */ 0);
    }

    private void assertTabFocusRingCommonFields(TabLayerArgs args) {
        assertEquals(R.drawable.circular_button_keyfocus, args.closeFocusRingResourceId);
        assertFalse(args.closePressed);
        assertEquals(
                mContext.getResources().getDimensionPixelSize(R.dimen.tabstrip_keyfocus_offset),
                args.keyboardFocusRingOffset);
        assertEquals(
                mContext.getResources().getDimensionPixelSize(R.dimen.tabstrip_strokewidth),
                args.strokeWidth);
        assertEquals(
                FOLIO_FOOT_LENGTH_DP * mContext.getResources().getDisplayMetrics().density,
                args.folioFootLength,
                0.f);
        assertEquals(SplitViewPosition.NONE, args.splitViewPosition);
        assertEquals(0, args.splitSeamInset);
    }

    private static <T> T assertSingle(List<T> argsList) {
        assertEquals(1, argsList.size());
        return argsList.get(0);
    }
}
