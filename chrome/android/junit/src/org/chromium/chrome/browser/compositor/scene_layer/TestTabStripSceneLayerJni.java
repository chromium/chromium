// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import static org.junit.Assert.assertEquals;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;

import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.overlays.strip.NtbWebUiCoordinator.NativeTabStripNtbWebUiHost;
import org.chromium.chrome.browser.compositor.scene_layer.TabStripSceneLayer.NativeTabStripSceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.resources.ResourceManager;

import java.util.ArrayList;
import java.util.List;

/** Recording test implementation of {@link TabStripSceneLayer.Natives}. */
@NullMarked
final class TestTabStripSceneLayerJni implements TabStripSceneLayer.Natives {
    static final class BeginBuildingFrameArgs {
        public final ResourceManager resourceManager;
        public final LayerTitleCache layerTitleCache;
        public boolean visible;

        BeginBuildingFrameArgs(ResourceManager resourceManager, LayerTitleCache layerTitleCache) {
            this.resourceManager = resourceManager;
            this.layerTitleCache = layerTitleCache;
        }
    }

    static final class TabStripLayerArgs {
        public float yOffset;
        public @ColorInt int scrimColor;
        public float scrimOpacity;
        public float leftPaddingPx;
        public float rightPaddingPx;
        public float topPaddingPx;
    }

    static final class ButtonArgs {
        public @DrawableRes int resourceId;
        public @DrawableRes int backgroundResourceId;
        public float x;
        public float y;
        public boolean visible;
        public boolean isHovered;
        public @ColorInt int tint;
        public @ColorInt int backgroundTint;
        public float buttonAlpha;
        public boolean isKeyboardFocused;
        public @DrawableRes int keyboardFocusRingResourceId;
        public @ColorInt int keyboardFocusRingColor;
    }

    static final class NtbWebUiArgs {
        public final JniPtr<NativeTabStripNtbWebUiHost> host;
        public float x;
        public float y;
        public float width;
        public float height;

        NtbWebUiArgs(JniPtr<NativeTabStripNtbWebUiHost> host) {
            this.host = host;
        }
    }

    static final class GlicButtonArgs {
        public boolean isKeyboardFocused;
        public @DrawableRes int keyboardFocusRingResourceId;
        public @ColorInt int keyboardFocusRingColor;
        public float buttonStartPadding;
        public float buttonTextPadding;
        public float cornerRadiusOuter;
        public float cornerRadiusInner;
    }

    static final class LinkDropIndicatorArgs {
        public @DrawableRes int resourceId;
        public float centerXPx;
        public boolean visible;
        public @ColorInt int tint;
    }

    static final class TabStripFadeArgs {
        public boolean isLeft;
        public @ColorInt int fadeColor;
        public float opacity;
        public float gradientWidthPx;
        public float opaqueWidthPx;
        public float paddingPx;
    }

    static final class TabLayerArgs {
        public int id;
        public boolean isCloseKeyboardFocused;
        public @DrawableRes int closeFocusRingResourceId;
        public boolean shouldShowTabOutline;
        public boolean closePressed;
        public float width;
        public float contentPaddingStart;
        public float contentPaddingEnd;
        public float desktopMinTabWidth;
        public boolean isKeyboardFocused;
        public @DrawableRes int keyboardFocusRingResourceId;
        public @ColorInt int keyboardFocusRingColor;
        public int keyboardFocusRingOffset;
        public int strokeWidth;
        public float folioFootLength;
        public @SplitViewPosition int splitViewPosition;
        public int splitSeamInset;
    }

    static final class GroupIndicatorArgs {
        public final TabGroupId groupId;
        public boolean isKeyboardFocused;
        public @DrawableRes int keyboardFocusRingResourceId;
        public @ColorInt int keyboardFocusRingColor;
        public int keyboardFocusRingOffset;
        public int keyboardFocusRingWidth;

        GroupIndicatorArgs(TabGroupId groupId) {
            this.groupId = groupId;
        }
    }

    private final JniRawPtr<NativeTabStripSceneLayer> mExpectedNativePtr;

    public final List<SceneLayer> contentTrees = new ArrayList<>();
    public final List<BeginBuildingFrameArgs> beginBuildingFrameArgs = new ArrayList<>();
    public final List<TabStripLayerArgs> tabStripLayerArgs = new ArrayList<>();
    public final List<ButtonArgs> newTabButtonArgs = new ArrayList<>();
    public final List<NtbWebUiArgs> ntbWebUiArgs = new ArrayList<>();
    public final List<GlicButtonArgs> glicButtonArgs = new ArrayList<>();
    public final List<GlicButtonArgs> glicActorButtonArgs = new ArrayList<>();
    public final List<ButtonArgs> modelSelectorButtonArgs = new ArrayList<>();
    public final List<LinkDropIndicatorArgs> linkDropIndicatorArgs = new ArrayList<>();
    public final List<TabStripFadeArgs> tabStripFadeArgs = new ArrayList<>();
    public final List<TabLayerArgs> tabLayerArgs = new ArrayList<>();
    public final List<GroupIndicatorArgs> groupIndicatorArgs = new ArrayList<>();
    public int finishBuildingFrameCount;

    TestTabStripSceneLayerJni(JniRawPtr<NativeTabStripSceneLayer> nativePtr) {
        mExpectedNativePtr = nativePtr;
    }

    @Override
    public JniRawPtr<NativeTabStripSceneLayer> init(TabStripSceneLayer self) {
        return mExpectedNativePtr;
    }

    @Override
    public void setConstants(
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
            long activityCreationUptimeMs) {
        assertEquals(mExpectedNativePtr, self);
    }

    @Override
    public void setProfile(JniPtr<NativeTabStripSceneLayer> self, Profile profile) {
        assertEquals(mExpectedNativePtr, self);
    }

    @Override
    public void beginBuildingFrame(
            JniPtr<NativeTabStripSceneLayer> self,
            boolean visible,
            ResourceManager resourceManager,
            LayerTitleCache layerTitleCache) {
        assertEquals(mExpectedNativePtr, self);
        BeginBuildingFrameArgs args = new BeginBuildingFrameArgs(resourceManager, layerTitleCache);
        args.visible = visible;
        beginBuildingFrameArgs.add(args);
    }

    @Override
    public void finishBuildingFrame(JniPtr<NativeTabStripSceneLayer> self) {
        assertEquals(mExpectedNativePtr, self);
        finishBuildingFrameCount++;
    }

    @Override
    public void updateOffsetTag(
            JniPtr<NativeTabStripSceneLayer> self, @Nullable OffsetTag offsetTag) {
        assertEquals(mExpectedNativePtr, self);
    }

    @Override
    public void updateTabStripLayer(
            JniPtr<NativeTabStripSceneLayer> self,
            int width,
            int height,
            float yOffset,
            int backgroundColor,
            int scrimColor,
            float scrimOpacity,
            float leftPaddingPx,
            float rightPaddingPx,
            float topPaddingPx) {
        assertEquals(mExpectedNativePtr, self);
        TabStripLayerArgs args = new TabStripLayerArgs();
        args.yOffset = yOffset;
        args.scrimColor = scrimColor;
        args.scrimOpacity = scrimOpacity;
        args.leftPaddingPx = leftPaddingPx;
        args.rightPaddingPx = rightPaddingPx;
        args.topPaddingPx = topPaddingPx;
        tabStripLayerArgs.add(args);
    }

    @Override
    public void updateNewTabButton(
            JniPtr<NativeTabStripSceneLayer> self,
            int resourceId,
            int backgroundResourceId,
            float x,
            float y,
            float touchTargetOffset,
            boolean visible,
            boolean isHovered,
            int tint,
            int backgroundTint,
            float buttonAlpha,
            boolean isKeyboardFocused,
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor) {
        assertEquals(mExpectedNativePtr, self);
        ButtonArgs args = new ButtonArgs();
        args.resourceId = resourceId;
        args.backgroundResourceId = backgroundResourceId;
        args.x = x;
        args.y = y;
        args.visible = visible;
        args.isHovered = isHovered;
        args.tint = tint;
        args.backgroundTint = backgroundTint;
        args.buttonAlpha = buttonAlpha;
        args.isKeyboardFocused = isKeyboardFocused;
        args.keyboardFocusRingResourceId = keyboardFocusRingResourceId;
        args.keyboardFocusRingColor = keyboardFocusRingColor;
        newTabButtonArgs.add(args);
    }

    @Override
    public void updateNtbWebUi(
            JniPtr<NativeTabStripSceneLayer> self,
            JniPtr<NativeTabStripNtbWebUiHost> host,
            float x,
            float y,
            float width,
            float height) {
        assertEquals(mExpectedNativePtr, self);
        NtbWebUiArgs args = new NtbWebUiArgs(host);
        args.x = x;
        args.y = y;
        args.width = width;
        args.height = height;
        ntbWebUiArgs.add(args);
    }

    @Override
    public void updateGlicButton(
            JniPtr<NativeTabStripSceneLayer> self,
            int resourceId,
            float x,
            float y,
            float buttonWidth,
            float buttonHeight,
            boolean visible,
            int tint,
            boolean shouldTint,
            int backgroundTint,
            float buttonAlpha,
            boolean isKeyboardFocused,
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor,
            float keyboardFocusRingOffset,
            int textTextureId,
            float buttonStartPadding,
            float buttonTextPadding,
            float cornerRadiusOuter,
            float cornerRadiusInner,
            int dismissResourceId,
            float dismissX,
            float dismissY,
            boolean dismissVisible,
            int dismissTint,
            boolean dismissIsKeyboardFocused,
            int dismissKeyboardFocusRingResourceId,
            int dismissKeyboardFocusRingColor) {
        assertEquals(mExpectedNativePtr, self);
        GlicButtonArgs args = new GlicButtonArgs();
        args.isKeyboardFocused = isKeyboardFocused;
        args.keyboardFocusRingResourceId = keyboardFocusRingResourceId;
        args.keyboardFocusRingColor = keyboardFocusRingColor;
        args.buttonStartPadding = buttonStartPadding;
        args.buttonTextPadding = buttonTextPadding;
        args.cornerRadiusOuter = cornerRadiusOuter;
        args.cornerRadiusInner = cornerRadiusInner;
        glicButtonArgs.add(args);
    }

    @Override
    public void updateGlicActorButton(
            JniPtr<NativeTabStripSceneLayer> self,
            int resourceId,
            float x,
            float y,
            float buttonWidth,
            float buttonHeight,
            boolean visible,
            int tint,
            boolean shouldTint,
            int backgroundTint,
            float buttonAlpha,
            boolean isKeyboardFocused,
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor,
            float keyboardFocusRingOffset,
            int textTextureId,
            float buttonStartPadding,
            float buttonTextPadding,
            float cornerRadiusOuter,
            float cornerRadiusInner) {
        assertEquals(mExpectedNativePtr, self);
        GlicButtonArgs args = new GlicButtonArgs();
        args.isKeyboardFocused = isKeyboardFocused;
        args.keyboardFocusRingResourceId = keyboardFocusRingResourceId;
        args.keyboardFocusRingColor = keyboardFocusRingColor;
        args.buttonStartPadding = buttonStartPadding;
        args.buttonTextPadding = buttonTextPadding;
        args.cornerRadiusOuter = cornerRadiusOuter;
        args.cornerRadiusInner = cornerRadiusInner;
        glicActorButtonArgs.add(args);
    }

    @Override
    public void updateModelSelectorButton(
            JniPtr<NativeTabStripSceneLayer> self,
            int resourceId,
            int backgroundResourceId,
            float x,
            float y,
            boolean visible,
            boolean isHovered,
            int tint,
            int backgroundTint,
            float buttonAlpha,
            boolean isKeyboardFocused,
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor) {
        assertEquals(mExpectedNativePtr, self);
        ButtonArgs args = new ButtonArgs();
        args.resourceId = resourceId;
        args.backgroundResourceId = backgroundResourceId;
        args.x = x;
        args.y = y;
        args.visible = visible;
        args.isHovered = isHovered;
        args.tint = tint;
        args.backgroundTint = backgroundTint;
        args.buttonAlpha = buttonAlpha;
        args.isKeyboardFocused = isKeyboardFocused;
        args.keyboardFocusRingResourceId = keyboardFocusRingResourceId;
        args.keyboardFocusRingColor = keyboardFocusRingColor;
        modelSelectorButtonArgs.add(args);
    }

    @Override
    public void updateTabSearchButton(
            JniPtr<NativeTabStripSceneLayer> self,
            int resourceId,
            int backgroundResourceId,
            float x,
            float y,
            boolean visible,
            boolean isHovered,
            int tint,
            int backgroundTint,
            float buttonAlpha,
            boolean isKeyboardFocused,
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor) {
        assertEquals(mExpectedNativePtr, self);
    }

    @Override
    public void updateLinkDropIndicator(
            JniPtr<NativeTabStripSceneLayer> self,
            int resourceId,
            float centerXPx,
            boolean visible,
            int tint) {
        assertEquals(mExpectedNativePtr, self);
        LinkDropIndicatorArgs args = new LinkDropIndicatorArgs();
        args.resourceId = resourceId;
        args.centerXPx = centerXPx;
        args.visible = visible;
        args.tint = tint;
        linkDropIndicatorArgs.add(args);
    }

    @Override
    public void updateTabStripFade(
            JniPtr<NativeTabStripSceneLayer> self,
            boolean isLeft,
            int fadeColor,
            float opacity,
            float gradientWidthPx,
            float opaqueWidthPx,
            float paddingPx) {
        assertEquals(mExpectedNativePtr, self);
        TabStripFadeArgs args = new TabStripFadeArgs();
        args.isLeft = isLeft;
        args.fadeColor = fadeColor;
        args.opacity = opacity;
        args.gradientWidthPx = gradientWidthPx;
        args.opaqueWidthPx = opaqueWidthPx;
        args.paddingPx = paddingPx;
        tabStripFadeArgs.add(args);
    }

    @Override
    public void putStripTabLayer(
            JniPtr<NativeTabStripSceneLayer> self,
            int id,
            int closeResourceId,
            int closeBackgroundResourceId,
            boolean isCloseKeyboardFocused,
            int closeFocusRingResourceId,
            int dividerResourceId,
            int handleResourceId,
            int handleOutlineResourceId,
            int closeTint,
            int closeHoverBackgroundTint,
            int dividerTint,
            int handleTint,
            int handleOutlineTint,
            boolean foreground,
            boolean shouldShowTabOutline,
            boolean closePressed,
            boolean shouldHideFavicon,
            boolean shouldShowAlertIndicator,
            int alertIndicatorResourceId,
            int alertIndicatorTint,
            float alertIndicatorWidth,
            float alertIndicatorSpacing,
            float alertIndicatorInternalPadding,
            float titleToAlertIndicatorSpacing,
            int alertIndicatorOverlayResourceId,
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
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor,
            int keyboardFocusRingOffset,
            int strokeWidth,
            float folioFootLength,
            boolean isPinned,
            @SplitViewPosition int splitViewPosition,
            int splitSeamInset,
            float underlineOpacity,
            float underlineShimmerOffset,
            int underlineStartColor,
            int underlineEndColor,
            int underlineWidthThreshold) {
        assertEquals(mExpectedNativePtr, self);
        TabLayerArgs args = new TabLayerArgs();
        args.id = id;
        args.isCloseKeyboardFocused = isCloseKeyboardFocused;
        args.closeFocusRingResourceId = closeFocusRingResourceId;
        args.shouldShowTabOutline = shouldShowTabOutline;
        args.closePressed = closePressed;
        args.width = width;
        args.contentPaddingStart = contentPaddingStart;
        args.contentPaddingEnd = contentPaddingEnd;
        args.desktopMinTabWidth = desktopMinTabWidth;
        args.isKeyboardFocused = isKeyboardFocused;
        args.keyboardFocusRingResourceId = keyboardFocusRingResourceId;
        args.keyboardFocusRingColor = keyboardFocusRingColor;
        args.keyboardFocusRingOffset = keyboardFocusRingOffset;
        args.strokeWidth = strokeWidth;
        args.folioFootLength = folioFootLength;
        args.splitViewPosition = splitViewPosition;
        args.splitSeamInset = splitSeamInset;
        tabLayerArgs.add(args);
    }

    @Override
    public void putGroupIndicatorLayer(
            JniPtr<NativeTabStripSceneLayer> self,
            boolean incognito,
            boolean foreground,
            boolean collapsed,
            boolean showBubble,
            TabGroupId groupId,
            int tint,
            int reorderBackgroundTint,
            int bubbleTint,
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
            int keyboardFocusRingResourceId,
            int keyboardFocusRingColor,
            int keyboardFocusRingOffset,
            int keyboardFocusRingWidth) {
        assertEquals(mExpectedNativePtr, self);
        GroupIndicatorArgs args = new GroupIndicatorArgs(groupId);
        args.isKeyboardFocused = isKeyboardFocused;
        args.keyboardFocusRingResourceId = keyboardFocusRingResourceId;
        args.keyboardFocusRingColor = keyboardFocusRingColor;
        args.keyboardFocusRingOffset = keyboardFocusRingOffset;
        args.keyboardFocusRingWidth = keyboardFocusRingWidth;
        groupIndicatorArgs.add(args);
    }

    @Override
    public void setContentTree(JniPtr<NativeTabStripSceneLayer> self, SceneLayer contentTree) {
        assertEquals(mExpectedNativePtr, self);
        contentTrees.add(contentTree);
    }
}
