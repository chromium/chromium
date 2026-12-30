// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import static org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil.FOLIO_FOOT_LENGTH_DP;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.RectF;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorTextButton;
import org.chromium.chrome.browser.compositor.overlays.strip.NtbWebUiCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutGroupTitle;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTab;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTrailingButtonsCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneOverlayLayer;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.util.StyleUtils;

/**
 * The Java component of what is basically a CC Layer that manages drawing the Tab Strip (which is
 * composed of {@link StripLayoutTab}s) to the screen. This object keeps the layers up to date and
 * removes/creates children as necessary. This object is built by its native counterpart.
 */
@JNINamespace("android")
@NullMarked
public class TabStripSceneLayer extends SceneOverlayLayer {
    @JniType("::android::TabStripSceneLayer")
    interface NativeTabStripSceneLayer extends JniTypeToken {}

    private static boolean sTestFlag;

    /**
     * Typed, non-owning alias of the native object. The native object is owned by {@link
     * SceneLayer} and freed in {@link SceneLayer#destroy()}; this handle must be released first.
     */
    private @Nullable JniRawPtr<NativeTabStripSceneLayer> mNativePtr;

    private final float mDpToPx;

    // Resolved once in the constructor since ChromeActivity recreates on night-mode and density
    // changes (except automotive, where mDpToPx is already final).
    private final @Px int mFocusRingOffsetPx;
    private final @Px int mLineWidthPx;
    private final @ColorInt int mFocusRingColorNormal;
    private final @ColorInt int mFocusRingColorIncognito;
    private final @Px int mGlicStartPaddingPx;
    private final @Px int mGlicIconTextPaddingPx;
    private final @Px int mGlicCornerRadiusPx;
    private final @Px int mGlicInnerCornerRadiusPx;
    private final @ColorInt int mUnderlineStartColor;
    private final @ColorInt int mUnderlineEndColor;
    private final @ColorInt int mLinkDropColorNormal;
    private final @ColorInt int mLinkDropColorIncognito;

    /**
     * Creates a {@link TabStripSceneLayer}.
     *
     * @param context The {@link Context} for resolving theme colors and dimensions.
     * @param activityCreationUptimeMs The {@code SystemClock.uptimeMillis()} timestamp when the
     *     hosting activity was created, or 0 if unavailable.
     */
    public TabStripSceneLayer(Context context, long activityCreationUptimeMs) {
        Resources res = context.getResources();
        mDpToPx = res.getDisplayMetrics().density;
        mFocusRingOffsetPx = TabUiThemeUtil.getFocusRingOffset(context);
        mLineWidthPx = TabUiThemeUtil.getLineWidth(context);
        mFocusRingColorNormal =
                ChromeColors.getKeyboardFocusRingColor(context, /* isIncognito= */ false);
        mFocusRingColorIncognito =
                ChromeColors.getKeyboardFocusRingColor(context, /* isIncognito= */ true);
        mGlicStartPaddingPx =
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_start_padding);
        mGlicIconTextPaddingPx =
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_icon_text_padding);
        mGlicCornerRadiusPx =
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_corner_radius);
        mGlicInnerCornerRadiusPx =
                res.getDimensionPixelSize(R.dimen.tab_strip_glic_button_inner_corner_radius);
        mUnderlineStartColor = TabUiThemeUtil.getTabUnderlineGradientStart(context);
        mUnderlineEndColor = TabUiThemeUtil.getTabUnderlineGradientEnd(context);
        mLinkDropColorNormal =
                TabUiThemeUtil.getLinkDropIndicatorColor(context, /* isIncognito= */ false);
        mLinkDropColorIncognito =
                TabUiThemeUtil.getLinkDropIndicatorColor(context, /* isIncognito= */ true);
        if (mNativePtr == null) return;
        TabStripSceneLayerJni.get()
                .setConstants(
                        mNativePtr,
                        Math.round(StripLayoutGroupTitle.REORDER_BACKGROUND_TOP_MARGIN * mDpToPx),
                        Math.round(
                                StripLayoutGroupTitle.REORDER_BACKGROUND_BOTTOM_MARGIN * mDpToPx),
                        Math.round(
                                StripLayoutGroupTitle.REORDER_BACKGROUND_PADDING_START * mDpToPx),
                        Math.round(StripLayoutGroupTitle.REORDER_BACKGROUND_PADDING_END * mDpToPx),
                        Math.round(
                                StripLayoutGroupTitle.REORDER_BACKGROUND_CORNER_RADIUS * mDpToPx),
                        StripLayoutTab.TAB_UNDERLINE_THICKNESS_DP * mDpToPx,
                        StripLayoutTab.TAB_UNDERLINE_CORNER_RADIUS_DP * mDpToPx,
                        StripLayoutTab.TAB_UNDERLINE_BOTTOM_MARGIN_DP * mDpToPx,
                        StripLayoutTab.SPLIT_SEAM_DIVIDER_WIDTH_DP * mDpToPx,
                        activityCreationUptimeMs);
    }

    public static void setTestFlag(boolean testFlag) {
        sTestFlag = testFlag;
    }

    /**
     * Registers this window's profile with the per-profile window count used to partition the new
     * tab button first-paint metric. Only called when the native new tab button is used.
     *
     * @param profile The {@link Profile} of the window's current tab model.
     */
    public void setProfile(Profile profile) {
        if (mNativePtr == null) return;
        TabStripSceneLayerJni.get().setProfile(mNativePtr, profile);
    }

    @Override
    protected void initializeNative() {
        if (mNativePtr == null) {
            mNativePtr = TabStripSceneLayerJni.get().init(this);
        }
        // Set flag for testing
        if (!sTestFlag) {
            assert mNativePtr != null;
        }
    }

    @Override
    public void setContentTree(SceneLayer contentTree) {
        if (mNativePtr == null) return;
        TabStripSceneLayerJni.get().setContentTree(mNativePtr, contentTree);
    }

    /**
     * Pushes all relevant {@link StripLayoutTab}s to the CC Layer tree. This also pushes any other
     * assets required to draw the Tab Strip. This should only be called when the Compositor has
     * disabled ScheduleComposite calls as this will change the tree and could subsequently cause
     * unnecessary follow up renders.
     *
     * @param layoutHelper A layout helper for the tab strip.
     * @param trailingButtonsCoordinator The coordinator for trailing buttons like Glic.
     * @param layerTitleCache A layer title cache.
     * @param resourceManager A resource manager.
     * @param stripLayoutTabsToRender Array of strip layout tabs.
     * @param stripLayoutGroupTitlesToRender Array of strip layout group titles.
     * @param yOffset Current browser controls offset in dp.
     * @param scrimColor The color of the scrim overlay that covers the tab strip.
     * @param scrimOpacity The opacity of the scrim overlay that covers the tab strip.
     * @param leftPaddingDp The left padding for the tab strip in dp.
     * @param rightPaddingDp The right padding for the tab strip in dp.
     * @param topPaddingDp The top padding for the tab strip in dp.
     */
    public void pushAndUpdateStrip(
            StripLayoutHelperManager layoutHelper,
            StripLayoutTrailingButtonsCoordinator trailingButtonsCoordinator,
            LayerTitleCache layerTitleCache,
            ResourceManager resourceManager,
            StripLayoutTab[] stripLayoutTabsToRender,
            StripLayoutGroupTitle[] stripLayoutGroupTitlesToRender,
            float yOffset,
            @ColorInt int scrimColor,
            float scrimOpacity,
            float leftPaddingDp,
            float rightPaddingDp,
            float topPaddingDp) {

        if (mNativePtr == null) return;
        final boolean visible = yOffset > -layoutHelper.getHeight();

        // This will hide the tab strips if necessary.
        TabStripSceneLayerJni.get()
                .beginBuildingFrame(mNativePtr, visible, resourceManager, layerTitleCache);
        // When strip tabs are completely off screen, we don't need to update it.
        if (visible) {
            // Ceil the padding to avoid off-by-one issues similar to crbug/329722454. This is
            // required since these values are originated from Android UI.
            float leftPaddingPx = (float) Math.ceil(leftPaddingDp * mDpToPx);
            float rightPaddingPx = (float) Math.ceil(rightPaddingDp * mDpToPx);
            float topPaddingPx = (float) Math.ceil(topPaddingDp * mDpToPx);

            pushButtonsAndBackground(
                    layoutHelper,
                    trailingButtonsCoordinator,
                    yOffset,
                    scrimColor,
                    scrimOpacity,
                    leftPaddingPx,
                    rightPaddingPx,
                    topPaddingPx);
            // Populate missing title layers in Java before pushing so native LayerTitleCache does
            // not need to retain a Java reference for cache-miss callbacks.
            for (StripLayoutGroupTitle gt : stripLayoutGroupTitlesToRender) {
                layerTitleCache.ensureGroupTitleBuilt(gt.getTabGroupId(), gt.isIncognito());
            }
            pushGroupIndicators(stripLayoutGroupTitlesToRender);
            for (StripLayoutTab st : stripLayoutTabsToRender) {
                layerTitleCache.ensureTitleBuilt(st.getTabId());
            }
            pushStripTabs(layoutHelper, stripLayoutTabsToRender);
            pushLinkDropIndicator(layoutHelper);
        }
        TabStripSceneLayerJni.get().finishBuildingFrame(mNativePtr);
    }

    public void updateOffsetTag(@Nullable OffsetTag offsetTag) {
        if (mNativePtr == null) return;
        TabStripSceneLayerJni.get().updateOffsetTag(mNativePtr, offsetTag);
    }

    private @ColorInt int getKeyboardFocusRingColor(boolean isIncognito) {
        return isIncognito ? mFocusRingColorIncognito : mFocusRingColorNormal;
    }

    @VisibleForTesting
    /* package */ void pushButtonsAndBackground(
            StripLayoutHelperManager layoutHelper,
            StripLayoutTrailingButtonsCoordinator trailingButtonsCoordinator,
            float yOffset,
            @ColorInt int scrimColor,
            float scrimOpacity,
            float leftPaddingPx,
            float rightPaddingPx,
            float topPaddingPx) {
        if (mNativePtr == null) return;
        final int width = Math.round(layoutHelper.getWidth() * mDpToPx);
        final int height = Math.round(layoutHelper.getHeight() * mDpToPx);
        @ColorInt int backgroundColor = layoutHelper.getBackgroundColor();
        TabStripSceneLayerJni.get()
                .updateTabStripLayer(
                        mNativePtr,
                        width,
                        height,
                        Math.round(yOffset * mDpToPx),
                        backgroundColor,
                        scrimColor,
                        scrimOpacity,
                        leftPaddingPx,
                        rightPaddingPx,
                        topPaddingPx);

        TintedCompositorButton newTabButton = layoutHelper.getNewTabButton();
        JniPtr<NtbWebUiCoordinator.NativeTabStripNtbWebUiHost> ntbWebUiHost =
                layoutHelper.getNtbWebUiNativePtr();
        if (ntbWebUiHost != null) {
            RectF touchTarget = newTabButton.getTouchTargetBounds();
            // touchTarget is relative to the ControlContainer (where touchTarget.top includes
            // topPadding via setTouchTargetInsets), whereas updateNtbWebUi accepts coordinates
            // relative to tab_strip_layer_, which is already offset by y = topPaddingPx.
            // TODO(crbug.com/565326385): Apply layoutHelper.getNewTabBtnVisualOffset() in the
            // WebUI CSS while keeping mInputView and the WebUI scene layer aligned.
            TabStripSceneLayerJni.get()
                    .updateNtbWebUi(
                            mNativePtr,
                            ntbWebUiHost,
                            Math.round(touchTarget.left * mDpToPx),
                            Math.round(touchTarget.top * mDpToPx - topPaddingPx),
                            Math.round(touchTarget.width() * mDpToPx),
                            Math.round(touchTarget.height() * mDpToPx));
        } else {
            TabStripSceneLayerJni.get()
                    .updateNewTabButton(
                            mNativePtr,
                            newTabButton.getResourceId(),
                            newTabButton.getBackgroundResourceId(),
                            Math.round(newTabButton.getDrawX() * mDpToPx),
                            Math.round(newTabButton.getDrawY() * mDpToPx),
                            Math.round(layoutHelper.getNewTabBtnVisualOffset() * mDpToPx),
                            newTabButton.isVisible(),
                            newTabButton.getShouldApplyHoverBackground(),
                            newTabButton.getTint(),
                            newTabButton.getBackgroundTint(),
                            newTabButton.getOpacity(),
                            newTabButton.isKeyboardFocused(),
                            TabUiThemeUtil.getCircularButtonKeyboardFocusDrawableRes(),
                            getKeyboardFocusRingColor(newTabButton.isIncognito()));
        }

        TintedCompositorTextButton glicButton = trailingButtonsCoordinator.getGlicButton();
        TintedCompositorTextButton glicActorButton =
                trailingButtonsCoordinator.getGlicActorButton();
        boolean glicActorVisible = glicActorButton != null && glicActorButton.isVisible();
        if (glicButton != null && glicButton.getDismissButton() != null) {
            TintedCompositorButton dismissNudge = glicButton.getDismissButton();
            boolean glicButtonVisible = glicButton.isVisible();
            boolean dismissVisible = dismissNudge.isVisible() && glicButtonVisible;

            TabStripSceneLayerJni.get()
                    .updateGlicButton(
                            mNativePtr,
                            glicButton.getResourceId(),
                            Math.round(glicButton.getDrawX() * mDpToPx),
                            Math.round(glicButton.getDrawY() * mDpToPx),
                            Math.round(glicButton.getWidth() * mDpToPx),
                            Math.round(glicButton.getHeight() * mDpToPx),
                            glicButtonVisible,
                            glicButton.getTint(),
                            glicButton.isHighlighted() || layoutHelper.isIncognito(),
                            glicButton.getBackgroundTint(),
                            glicButton.getOpacity(),
                            glicButton.isKeyboardFocused(),
                            TabUiThemeUtil.getGlicButtonKeyboardFocusDrawableRes(glicActorVisible),
                            getKeyboardFocusRingColor(glicButton.isIncognito()),
                            mFocusRingOffsetPx,
                            glicButton.getTextResourceId(),
                            mGlicStartPaddingPx,
                            mGlicIconTextPaddingPx,
                            mGlicCornerRadiusPx,
                            glicActorVisible ? mGlicInnerCornerRadiusPx : mGlicCornerRadiusPx,
                            dismissNudge.getResourceId(),
                            Math.round(dismissNudge.getDrawX() * mDpToPx),
                            Math.round(dismissNudge.getDrawY() * mDpToPx),
                            dismissVisible,
                            dismissNudge.getTint(),
                            dismissNudge.isKeyboardFocused(),
                            TabUiThemeUtil.getCircularButtonKeyboardFocusDrawableRes(),
                            getKeyboardFocusRingColor(dismissNudge.isIncognito()));
        }

        if (glicActorButton != null) {
            boolean glicActorButtonVisible = glicActorVisible;

            TabStripSceneLayerJni.get()
                    .updateGlicActorButton(
                            mNativePtr,
                            glicActorButton.getResourceId(),
                            Math.round(glicActorButton.getDrawX() * mDpToPx),
                            Math.round(glicActorButton.getDrawY() * mDpToPx),
                            Math.round(glicActorButton.getWidth() * mDpToPx),
                            Math.round(glicActorButton.getHeight() * mDpToPx),
                            glicActorButtonVisible,
                            glicActorButton.getTint(),
                            /* shouldTint= */ true,
                            glicActorButton.getBackgroundTint(),
                            glicActorButton.getOpacity(),
                            glicActorButton.isKeyboardFocused(),
                            TabUiThemeUtil.getGlicButtonKeyboardFocusDrawableRes(
                                    /* isSplit= */ true),
                            getKeyboardFocusRingColor(glicActorButton.isIncognito()),
                            mFocusRingOffsetPx,
                            glicActorButton.getTextResourceId(),
                            mGlicStartPaddingPx,
                            mGlicIconTextPaddingPx,
                            mGlicInnerCornerRadiusPx,
                            mGlicCornerRadiusPx);
        }

        TintedCompositorButton modelSelectorButton =
                trailingButtonsCoordinator.getModelSelectorButton();
        if (modelSelectorButton != null) {
            boolean modelSelectorButtonVisible = modelSelectorButton.isVisible();
            TabStripSceneLayerJni.get()
                    .updateModelSelectorButton(
                            mNativePtr,
                            modelSelectorButton.getResourceId(),
                            modelSelectorButton.getBackgroundResourceId(),
                            Math.round(modelSelectorButton.getDrawX() * mDpToPx),
                            Math.round(modelSelectorButton.getDrawY() * mDpToPx),
                            modelSelectorButtonVisible,
                            modelSelectorButton.getShouldApplyHoverBackground(),
                            modelSelectorButton.getTint(),
                            modelSelectorButton.getBackgroundTint(),
                            modelSelectorButton.getOpacity(),
                            modelSelectorButton.isKeyboardFocused(),
                            TabUiThemeUtil.getCircularButtonKeyboardFocusDrawableRes(),
                            getKeyboardFocusRingColor(modelSelectorButton.isIncognito()));
        }

        TintedCompositorButton tabSearchButton =
                (TintedCompositorButton)
                        layoutHelper.getActiveStripLayoutHelper().getTabSearchButton();
        if (tabSearchButton != null) {
            boolean tabSearchButtonVisible = tabSearchButton.isVisible();
            TabStripSceneLayerJni.get()
                    .updateTabSearchButton(
                            mNativePtr,
                            tabSearchButton.getResourceId(),
                            tabSearchButton.getBackgroundResourceId(),
                            Math.round(tabSearchButton.getDrawX() * mDpToPx),
                            Math.round(tabSearchButton.getDrawY() * mDpToPx),
                            tabSearchButtonVisible,
                            tabSearchButton.getShouldApplyHoverBackground(),
                            tabSearchButton.getTint(),
                            tabSearchButton.getBackgroundTint(),
                            tabSearchButton.getOpacity(),
                            tabSearchButton.isKeyboardFocused(),
                            TabUiThemeUtil.getCircularButtonKeyboardFocusDrawableRes(),
                            getKeyboardFocusRingColor(tabSearchButton.isIncognito()));
        }

        TabStripSceneLayerJni.get()
                .updateTabStripFade(
                        mNativePtr,
                        /* isLeft= */ true,
                        backgroundColor,
                        layoutHelper.getLeftFadeOpacity(),
                        Math.round(layoutHelper.getLeftFadeGradientWidth() * mDpToPx),
                        Math.round(layoutHelper.getLeftFadeOpaqueWidth() * mDpToPx),
                        leftPaddingPx);

        TabStripSceneLayerJni.get()
                .updateTabStripFade(
                        mNativePtr,
                        /* isLeft= */ false,
                        backgroundColor,
                        layoutHelper.getRightFadeOpacity(),
                        Math.round(layoutHelper.getRightFadeGradientWidth() * mDpToPx),
                        Math.round(layoutHelper.getRightFadeOpaqueWidth() * mDpToPx),
                        rightPaddingPx);
    }

    @VisibleForTesting
    /* package */ void pushStripTabs(
            StripLayoutHelperManager layoutHelper, StripLayoutTab[] stripTabs) {
        if (mNativePtr == null) return;
        if (stripTabs.length == 0) return;
        final int tabsCount = stripTabs.length;

        final int toolbarWidthPx = Math.round(layoutHelper.getWidth() * mDpToPx);
        final boolean applyDesktopDensity = StyleUtils.shouldApplyDesktopDensity();
        final int desktopMinTabWidthPx =
                Math.round(StripLayoutUtils.MIN_TAB_WIDTH_DESKTOP_DP * mDpToPx);
        final int contentOffsetYPx = Math.round(StripLayoutTab.getContentOffsetY() * mDpToPx);
        final int topMarginPx = Math.round(StripLayoutTab.getTopMargin() * mDpToPx);
        final int closeButtonPaddingPx =
                Math.round(StripLayoutTab.getCloseButtonPadding() * mDpToPx);
        final int closeButtonExtraOffsetPx =
                Math.round(StripLayoutTab.getCloseButtonExtraOffset() * mDpToPx);
        final int folioFootLengthPx = Math.round(FOLIO_FOOT_LENGTH_DP * mDpToPx);
        final int underlineWidthThresholdPx =
                Math.round(StripLayoutTab.FAVICON_WIDTH * 2 * mDpToPx);

        boolean isRtl = LocalizationUtils.isLayoutRtl();
        // TODO(crbug.com/40270147): Cleanup params, as some don't change and others are now
        //  unused.
        for (int i = 0; i < tabsCount; i++) {
            final StripLayoutTab st = stripTabs[i];
            boolean shouldShowOutline = layoutHelper.shouldShowTabOutline(st);
            @DrawableRes
            int focusBackground =
                    shouldShowOutline
                            ? TabUiThemeUtil.getSelectedTabInTabGroupKeyboardFocusDrawableRes()
                            : TabUiThemeUtil.getTabKeyboardFocusDrawableRes();
            TintedCompositorButton closeButton = st.getCloseButton();
            @ColorInt int closeButtonTint = closeButton.getTint();

            boolean shouldShowAlertIndicator = st.shouldShowAlertIndicator();

            boolean isPinned = st.getIsPinned();
            float paddingReduction = st.getHorizontalPaddingReduction();
            int adjustedDesktopMinTabWidthPx =
                    paddingReduction == 0.f
                            ? desktopMinTabWidthPx
                            : Math.round(
                                    (StripLayoutUtils.MIN_TAB_WIDTH_DESKTOP_DP - paddingReduction)
                                            * mDpToPx);
            int tabDesktopMinWidthPx = applyDesktopDensity ? adjustedDesktopMinTabWidthPx : 0;

            @SplitViewPosition int splitViewPosition = st.getSplitViewPosition();
            int drawXPx = Math.round(st.getDrawX() * mDpToPx);
            int widthPx = Math.round(st.getWidth() * mDpToPx);
            int splitSeamInsetPx = computeSplitSeamInsetPx(st, drawXPx, widthPx, isRtl);

            TabStripSceneLayerJni.get()
                    .putStripTabLayer(
                            mNativePtr,
                            st.getTabId(),
                            closeButton.getResourceId(),
                            closeButton.getBackgroundResourceId(),
                            closeButton.isKeyboardFocused(),
                            TabUiThemeUtil.getCircularButtonKeyboardFocusDrawableRes(),
                            st.getDividerResourceId(),
                            st.getResourceId(),
                            st.getOutlineResourceId(),
                            closeButtonTint,
                            closeButton.getBackgroundTint(),
                            st.getDividerTint(),
                            st.getTint(),
                            layoutHelper.getSelectedOutlineGroupTint(
                                    st.getTabId(), shouldShowOutline),
                            st.isForegrounded(),
                            shouldShowOutline,
                            st.getClosePressed(),
                            st.shouldHideFavicon(shouldShowAlertIndicator),
                            shouldShowAlertIndicator,
                            st.getAlertIndicatorRes(),
                            st.getAlertIndicatorTint(),
                            Math.round(st.getAlertIndicatorWidth() * mDpToPx),
                            Math.round(st.getAlertIndicatorToCloseButtonSpacing() * mDpToPx),
                            Math.round(st.getAlertIndicatorInternalPadding() * mDpToPx),
                            Math.round(st.getTitleToAlertIndicatorSpacing() * mDpToPx),
                            st.getAlertIndicatorOverlayRes(),
                            st.getAlertIndicatorOverlayRotation(),
                            Math.round(st.getAlertIndicatorOverlayWidth() * mDpToPx),
                            toolbarWidthPx,
                            drawXPx,
                            Math.round(st.getDrawY() * mDpToPx),
                            widthPx,
                            Math.round(st.getHeight() * mDpToPx),
                            contentOffsetYPx,
                            Math.round(st.getDividerOffsetX() * mDpToPx),
                            Math.round(st.getBottomMargin() * mDpToPx),
                            topMarginPx,
                            Math.round(st.getContentPaddingStart() * mDpToPx),
                            Math.round(st.getContentPaddingEnd() * mDpToPx),
                            closeButtonPaddingPx,
                            closeButtonExtraOffsetPx,
                            closeButton.getOpacity(),
                            tabDesktopMinWidthPx,
                            st.isStartDividerVisible(),
                            st.isEndDividerVisible(),
                            st.isLoading(),
                            st.getLoadingSpinnerRotation(),
                            st.getContainerOpacity(),
                            st.isKeyboardFocused(),
                            focusBackground,
                            getKeyboardFocusRingColor(st.isIncognito()),
                            mFocusRingOffsetPx,
                            mLineWidthPx,
                            folioFootLengthPx,
                            isPinned,
                            splitViewPosition,
                            splitSeamInsetPx,
                            st.getUnderlineOpacity(),
                            st.getUnderlineShimmerOffset(),
                            mUnderlineStartColor,
                            mUnderlineEndColor,
                            underlineWidthThresholdPx);
        }
    }

    /**
     * Computes each split half's inner-seam clip inset relative to its independently rounded {@code
     * drawXPx} and {@code widthPx}. Both halves snap to the same rounded strip-space seam
     * coordinate ({@code seamXPx}) rather than rounding {@link StripLayoutTab#SPLIT_SEAM_INSET_DP}
     * directly, preventing a 1px gap, translucent double-blending, or the START half painting over
     * the END half's seam hairline at fractional coordinates.
     */
    private int computeSplitSeamInsetPx(
            StripLayoutTab tab, int drawXPx, int widthPx, boolean isRtl) {
        @SplitViewPosition int splitViewPosition = tab.getSplitViewPosition();
        if (splitViewPosition == SplitViewPosition.NONE) return 0;
        boolean isSeamOnRight = (splitViewPosition == SplitViewPosition.START) != isRtl;
        float seamXDp =
                isSeamOnRight
                        ? tab.getDrawX() + tab.getWidth() - StripLayoutTab.SPLIT_SEAM_INSET_DP
                        : tab.getDrawX() + StripLayoutTab.SPLIT_SEAM_INSET_DP;
        int seamXPx = Math.round(seamXDp * mDpToPx);
        // The math here appears to cancel out, but we need to do so to ensure that rounding does
        // not cause an overlap or a gap between two split partners.
        return Math.max(0, isSeamOnRight ? (drawXPx + widthPx - seamXPx) : (seamXPx - drawXPx));
    }

    /* package */ void pushGroupIndicators(StripLayoutGroupTitle[] groupTitles) {
        if (mNativePtr == null) return;
        if (groupTitles.length == 0) return;
        final int titlesCount = groupTitles.length;

        for (int i = 0; i < titlesCount; i++) {
            final StripLayoutGroupTitle gt = groupTitles[i];

            TabStripSceneLayerJni.get()
                    .putGroupIndicatorLayer(
                            mNativePtr,
                            gt.isForegrounded(),
                            gt.isCollapsed(),
                            gt.getNotificationBubbleShown(),
                            gt.getTabGroupId(),
                            gt.getTint(),
                            gt.getReorderBackgroundTint(),
                            gt.getBubbleTint(),
                            Math.round(gt.getPaddedX() * mDpToPx),
                            Math.round(gt.getPaddedY() * mDpToPx),
                            Math.round(gt.getPaddedWidth() * mDpToPx),
                            Math.round(gt.getPaddedHeight() * mDpToPx),
                            Math.round(gt.getTitleStartPadding() * mDpToPx),
                            Math.round(gt.getTitleEndPadding() * mDpToPx),
                            Math.round(gt.getCornerRadius() * mDpToPx),
                            Math.round(gt.getBottomIndicatorWidth() * mDpToPx),
                            Math.round(gt.getBottomIndicatorHeight() * mDpToPx),
                            Math.round(gt.getBubblePadding() * mDpToPx),
                            Math.round(gt.getBubbleSize() * mDpToPx),
                            gt.isKeyboardFocused(),
                            TabUiThemeUtil.getTabGroupIndicatorKeyboardFocusDrawableRes(),
                            getKeyboardFocusRingColor(gt.isIncognito()),
                            mFocusRingOffsetPx,
                            mLineWidthPx);
        }
    }

    @VisibleForTesting
    /* package */ void pushLinkDropIndicator(StripLayoutHelperManager layoutHelper) {
        if (mNativePtr == null) return;
        @ColorInt
        int indicatorColor =
                layoutHelper.isIncognito() ? mLinkDropColorIncognito : mLinkDropColorNormal;
        StripLayoutHelper activeHelper = layoutHelper.getActiveStripLayoutHelper();
        TabStripSceneLayerJni.get()
                .updateLinkDropIndicator(
                        mNativePtr,
                        R.drawable.ic_tab_strip_drop_arrow,
                        activeHelper.getLinkDropIndicatorXDp() * mDpToPx,
                        activeHelper.isLinkDropIndicatorVisible(),
                        indicatorColor);
    }

    @Override
    public void destroy() {
        if (mNativePtr != null) {
            mNativePtr.release();
            mNativePtr = null;
        }
        super.destroy();
    }

    @NativeMethods
    public interface Natives {
        JniRawPtr<NativeTabStripSceneLayer> init(TabStripSceneLayer self);

        void setConstants(
                JniPtr<NativeTabStripSceneLayer> self,
                int reorderBackgroundTopMargin,
                int reorderBackgroundBottomMargin,
                int reorderBackgroundPaddingShort,
                int reorderBackgroundPaddingLong,
                int reorderBackgroundCornerRadius,
                float tabUnderlineThickness,
                float tabUnderlineCornerRadius,
                float tabUnderlineBottomMargin,
                float splitSeamWidth,
                long activityCreationUptimeMs);

        void setProfile(
                JniPtr<NativeTabStripSceneLayer> self, @JniType("Profile*") Profile profile);

        void beginBuildingFrame(
                JniPtr<NativeTabStripSceneLayer> self,
                boolean visible,
                @JniType("ui::ResourceManager*") ResourceManager resourceManager,
                @JniType("android::LayerTitleCache*") LayerTitleCache layerTitleCache);

        void finishBuildingFrame(JniPtr<NativeTabStripSceneLayer> self);

        void updateOffsetTag(
                JniPtr<NativeTabStripSceneLayer> self,
                @JniType("viz::OffsetTag") @Nullable OffsetTag offsetTag);

        void updateTabStripLayer(
                JniPtr<NativeTabStripSceneLayer> self,
                int width,
                int height,
                float yOffset,
                @ColorInt int backgroundColor,
                @ColorInt int scrimColor,
                float scrimOpacity,
                float leftPaddingPx,
                float rightPaddingPx,
                float topPaddingPx);

        void updateNewTabButton(
                JniPtr<NativeTabStripSceneLayer> self,
                @DrawableRes int resourceId,
                @DrawableRes int backgroundResourceId,
                float x,
                float y,
                float touchTargetOffset,
                boolean visible,
                boolean isHovered,
                @ColorInt int tint,
                @ColorInt int backgroundTint,
                float buttonAlpha,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor);

        void updateNtbWebUi(
                JniPtr<NativeTabStripSceneLayer> self,
                JniPtr<NtbWebUiCoordinator.NativeTabStripNtbWebUiHost> host,
                float x,
                float y,
                float width,
                float height);

        void updateGlicButton(
                JniPtr<NativeTabStripSceneLayer> self,
                @DrawableRes int resourceId,
                float x,
                float y,
                float buttonWidth,
                float buttonHeight,
                boolean visible,
                @ColorInt int tint,
                boolean shouldTint,
                @ColorInt int backgroundTint,
                float buttonAlpha,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor,
                float keyboardFocusRingOffset,
                int textTextureId,
                float buttonStartPadding,
                float buttonTextPadding,
                float cornerRadiusOuter,
                float cornerRadiusInner,
                @DrawableRes int dismissResourceId,
                float dismissX,
                float dismissY,
                boolean dismissVisible,
                @ColorInt int dismissTint,
                boolean dismissIsKeyboardFocused,
                @DrawableRes int dismissKeyboardFocusRingResourceId,
                @ColorInt int dismissKeyboardFocusRingColor);

        void updateGlicActorButton(
                JniPtr<NativeTabStripSceneLayer> self,
                @DrawableRes int resourceId,
                float x,
                float y,
                float buttonWidth,
                float buttonHeight,
                boolean visible,
                @ColorInt int tint,
                boolean shouldTint,
                @ColorInt int backgroundTint,
                float buttonAlpha,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor,
                float keyboardFocusRingOffset,
                int textTextureId,
                float buttonStartPadding,
                float buttonTextPadding,
                float cornerRadiusOuter,
                float cornerRadiusInner);

        void updateModelSelectorButton(
                JniPtr<NativeTabStripSceneLayer> self,
                @DrawableRes int resourceId,
                @DrawableRes int backgroundResourceId,
                float x,
                float y,
                boolean visible,
                boolean isHovered,
                @ColorInt int tint,
                @ColorInt int backgroundTint,
                float buttonAlpha,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor);

        void updateTabSearchButton(
                JniPtr<NativeTabStripSceneLayer> self,
                @DrawableRes int resourceId,
                @DrawableRes int backgroundResourceId,
                float x,
                float y,
                boolean visible,
                boolean isHovered,
                @ColorInt int tint,
                @ColorInt int backgroundTint,
                float buttonAlpha,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor);

        void updateLinkDropIndicator(
                JniPtr<NativeTabStripSceneLayer> self,
                @DrawableRes int resourceId,
                float centerXPx,
                boolean visible,
                @ColorInt int tint);

        void updateTabStripFade(
                JniPtr<NativeTabStripSceneLayer> self,
                boolean isLeft,
                @ColorInt int fadeColor,
                float opacity,
                float gradientWidthPx,
                float opaqueWidthPx,
                float paddingPx);

        void putStripTabLayer(
                JniPtr<NativeTabStripSceneLayer> self,
                @TabId int id,
                @DrawableRes int closeResourceId,
                @DrawableRes int closeBackgroundResourceId,
                boolean isCloseKeyboardFocused,
                @DrawableRes int closeFocusRingResourceId,
                @DrawableRes int dividerResourceId,
                @DrawableRes int handleResourceId,
                @DrawableRes int handleOutlineResourceId,
                @ColorInt int closeTint,
                @ColorInt int closeHoverBackgroundTint,
                @ColorInt int dividerTint,
                @ColorInt int handleTint,
                @ColorInt int handleOutlineTint,
                boolean foreground,
                boolean shouldShowTabOutline,
                boolean closePressed,
                boolean shouldHideFavicon,
                boolean shouldShowAlertIndicator,
                @DrawableRes int alertIndicatorResourceId,
                @ColorInt int alertIndicatorTint,
                float alertIndicatorWidth,
                float alertIndicatorSpacing,
                float alertIndicatorInternalPadding,
                float titleToAlertIndicatorSpacing,
                @DrawableRes int alertIndicatorOverlayResourceId,
                float alertIndicatorOverlayRotation,
                float alertIndicatorOverlayWidth,
                float toolbarWidth,
                float x,
                float y,
                float width,
                float height,
                float contentOffsetY,
                float dividerOffsetX,
                float bottomMargin,
                float topMargin,
                float contentPaddingStart,
                float contentPaddingEnd,
                float closeButtonPadding,
                float closeButtonExtraOffset,
                float closeButtonAlpha,
                float desktopMinTabWidth,
                boolean isStartDividerVisible,
                boolean isEndDividerVisible,
                boolean isLoading,
                float spinnerRotation,
                float opacity,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor,
                int keyboardFocusRingOffset,
                int strokeWidth,
                float folioFootLength,
                boolean isPinned,
                @SplitViewPosition @JniType("tabs::SplitViewPosition") int splitViewPosition,
                int splitSeamInset,
                float underlineOpacity,
                float underlineShimmerOffset,
                @ColorInt int underlineStartColor,
                @ColorInt int underlineEndColor,
                int underlineWidthThreshold);

        void putGroupIndicatorLayer(
                JniPtr<NativeTabStripSceneLayer> self,
                boolean foreground,
                boolean collapsed,
                boolean showBubble,
                @JniType("tab_groups::TabGroupId") TabGroupId groupId,
                @TabGroupColorId int tint,
                @ColorInt int reorderBackgroundTint,
                @ColorInt int bubbleTint,
                float x,
                float y,
                float width,
                float height,
                float titleStartPadding,
                float titleEndPadding,
                float cornerRadius,
                float bottomIndicatorWidth,
                float bottomIndicatorHeight,
                float bubblePadding,
                float bubbleSize,
                boolean isKeyboardFocused,
                @DrawableRes int keyboardFocusRingResourceId,
                @ColorInt int keyboardFocusRingColor,
                int keyboardFocusRingOffset,
                int keyboardFocusRingWidth);

        void setContentTree(
                JniPtr<NativeTabStripSceneLayer> self,
                @JniType("android::SceneLayer*") SceneLayer contentTree);
    }
}
