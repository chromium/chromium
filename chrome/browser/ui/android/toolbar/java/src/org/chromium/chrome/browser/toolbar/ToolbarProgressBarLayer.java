// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar;

import android.os.Handler;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;

import androidx.coordinatorlayout.widget.CoordinatorLayout;

import org.chromium.base.MathUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.TopControlLayer;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlVisibility;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.toolbar.top.ToolbarLayout;
import org.chromium.components.browser_ui.widget.ClipDrawableProgressBar.DrawingInfo;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.function.Supplier;

/**
 * Browser control presentation of the toolbar progress bar. This class manages the progress bar
 * drawing position based on its relative position in the top controls and the toolbar.
 */
@NullMarked
public class ToolbarProgressBarLayer implements TopControlLayer {

    private final ToolbarControlContainer mControlContainer;
    private final View mProgressBarContainer;
    private final ToolbarProgressBar mProgressBarView;
    private final View mToolbarHairline;
    private final Supplier<@ControlsPosition Integer> mControlsPositionSupplier;
    private final Supplier<Integer> mTopAnchorViewIdSupplier;
    private final TopControlsStacker mTopControlsStacker;
    private final BottomControlsStacker mBottomControlsStacker;
    private final boolean mIsToolbarPositionCustomizationEnabled;
    private final ToolbarLayout mToolbarLayout;
    private final Handler mHandler = new Handler();
    // Supplies the customization-path anchor update. When non-null, it is invoked reactively (via
    // TopControlsStacker -> onTopControlLayerHeightChanged) to apply the customization-path anchor
    // update; only used when toolbar-position customization is enabled.
    private @Nullable Runnable mCustomizationAnchorUpdater;

    private @Nullable LayoutStateProvider mLayoutStateProvider;

    /**
     * When the browser positions the controls (Controls-in-Browser), the Android browser controls
     * aren't hidden during the toolbar swipe (no hiding token is taken), so the progress bar would
     * stay visible. It lives outside the control container, so it also doesn't slide with the
     * toolbar. Hide its container while the toolbar swipe layout is active instead.
     */
    private final LayoutStateObserver mLayoutStateObserver =
            new LayoutStateObserver() {
                @Override
                public void onStartedShowing(@LayoutType int layoutType) {
                    if (layoutType == LayoutType.TOOLBAR_SWIPE) {
                        updateVisibilityForToolbarSwipe(/* isToolbarSwipeActive= */ true);
                    }
                }

                @Override
                public void onFinishedHiding(@LayoutType int layoutType) {
                    if (layoutType == LayoutType.TOOLBAR_SWIPE) {
                        updateVisibilityForToolbarSwipe(/* isToolbarSwipeActive= */ false);
                    }
                }
            };

    /**
     * Construct the browser control layer that represents the toolbar progress bar.
     *
     * @param controlContainer The control container instance.
     * @param progressBarContainer The parent view of ToolbarProgressBar
     * @param toolbarProgressBar The ToolbarProgressBar view instance.
     * @param hairlineView The view for toolbar hairline.
     * @param controlsPositionSupplier The supplier for the current ControlsPosition.
     * @param topAnchorViewIdSupplier Supplier for the view Id the progress bar should be anchored
     *     to (the bottom of the top controls).
     * @param topControlStacker The TopControlStacker instance.
     * @param bottomControlsStacker The BottomControlsStacker instance.
     * @param isToolbarPositionCustomizationEnabled Whether the toolbar position is customizable.
     * @param toolbarLayout The toolbar layout instance.
     */
    public ToolbarProgressBarLayer(
            ToolbarControlContainer controlContainer,
            View progressBarContainer,
            ToolbarProgressBar toolbarProgressBar,
            View hairlineView,
            Supplier<@ControlsPosition Integer> controlsPositionSupplier,
            Supplier<Integer> topAnchorViewIdSupplier,
            TopControlsStacker topControlStacker,
            BottomControlsStacker bottomControlsStacker,
            boolean isToolbarPositionCustomizationEnabled,
            ToolbarLayout toolbarLayout) {
        mControlContainer = controlContainer;
        mProgressBarContainer = progressBarContainer;
        mProgressBarView = toolbarProgressBar;
        mToolbarHairline = hairlineView;
        mControlsPositionSupplier = controlsPositionSupplier;
        mTopAnchorViewIdSupplier = topAnchorViewIdSupplier;
        mTopControlsStacker = topControlStacker;
        mBottomControlsStacker = bottomControlsStacker;
        mIsToolbarPositionCustomizationEnabled = isToolbarPositionCustomizationEnabled;
        mToolbarLayout = toolbarLayout;

        mTopControlsStacker.addControl(this);
        updateTopAnchorView();
    }

    public void destroy() {
        mTopControlsStacker.removeControl(this);
        if (mLayoutStateProvider != null) {
            mLayoutStateProvider.removeObserver(mLayoutStateObserver);
            mLayoutStateProvider = null;
        }
    }

    /**
     * Sets the {@link LayoutStateProvider} used to hide the progress bar during the toolbar swipe.
     * Only observed when the browser positions the controls (Controls-in-Browser).
     *
     * @param layoutStateProvider The provider for the active layout.
     */
    public void setLayoutStateProvider(LayoutStateProvider layoutStateProvider) {
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
        assert mLayoutStateProvider == null : "The LayoutStateProvider should be set at most once.";
        mLayoutStateProvider = layoutStateProvider;
        mLayoutStateProvider.addObserver(mLayoutStateObserver);
        updateVisibilityForToolbarSwipe(
                mLayoutStateProvider.isLayoutVisible(LayoutType.TOOLBAR_SWIPE));
    }

    private void updateVisibilityForToolbarSwipe(boolean isToolbarSwipeActive) {
        mProgressBarContainer.setVisibility(isToolbarSwipeActive ? View.INVISIBLE : View.VISIBLE);
    }

    // TopControlLayer implementation:

    @Override
    public @TopControlType int getTopControlType() {
        return TopControlType.PROGRESS_BAR;
    }

    @Override
    public int getTopControlHeight() {
        // The height likely isn't relevant to the TopControlsStacker since the progress bar does
        // not contribute to the total height of the top controls, but we add it for consistency.
        return mProgressBarView.getDefaultHeight();
    }

    @Override
    public int getTopControlVisibility() {
        // TODO(crbug.com/417238089): Possibly add way to notify stacker of visibility changes.
        return mProgressBarView.isStarted()
                        && mControlsPositionSupplier.get() == ControlsPosition.TOP
                ? TopControlVisibility.VISIBLE
                : TopControlVisibility.HIDDEN;
    }

    @Override
    public boolean contributesToTotalHeight() {
        // The progress bar draws over other views, so it does not add height to the top controls.
        return false;
    }

    @Override
    public void onTopControlLayerHeightChanged(int topControlsHeight, int topControlsMinHeight) {
        updateTopAnchorView();
    }

    /**
     * Progress the progress bar info based on the current browser control positioning.
     *
     * @param drawingInfo The DrawingInfo to be modified.
     */
    public void onProgressBarInfoUpdate(DrawingInfo drawingInfo) {
        mControlContainer.getProgressBarDrawingInfo(drawingInfo);

        int toolbarPosition = mControlsPositionSupplier.get();
        int yOffset;
        if (ChromeFeatureList.sAndroidAnimatedProgressBarInBrowser.isEnabled()) {
            // TODO(peilinwang) update these calculations and move them to the stackers
            // when the progress bar gets decoupled from the toolbar and when top
            // stacker is complete. Note: the hairline is a TopControlsLayer, but is not
            // integrated with the TopControlsStacker yet, which is why we have to
            // explicitly account for its height after calling getHeightFromLayerToX.
            int hairlineHeight =
                    ChromeFeatureList.sAndroidApb144Patch4.isEnabled()
                            ? mToolbarHairline.getHeight()
                            : 0;
            if (toolbarPosition == ControlsPosition.TOP) {
                yOffset =
                        mTopControlsStacker.getHeightFromLayerToTop(TopControlType.PROGRESS_BAR)
                                - mTopControlsStacker.getHeightFromLayerToTop(
                                        TopControlType.TOOLBAR)
                                + hairlineHeight;

                int captureHeight = mControlContainer.getToolbarCaptureHeight();
                if (captureHeight > 0) {
                    int captureHeightDiff =
                            captureHeight
                                    - mControlContainer.getToolbarHeight()
                                    - mControlContainer.getToolbarHairlineHeight();
                    yOffset += captureHeightDiff;
                } else if (shouldAdjustForTabletTabStripStartupCapture()) {
                    // TODO(peilinwang): This is a temporary fix for https://crbug.com/504438014.
                    // See TopToolbarCoordinator.updateSceneLayerYOffset for more details. Remove
                    // when ToolbarSnapshotRefactor launches.
                    // Since we're shifting the tabstrip up, we need to shift the progress bar down
                    // by the same amount so that it's still in the correct place. The position of
                    // the progress bar is relative to the toolbar, and isn't effected by the
                    // capture, so when the bug happens, the progress bar should still be in the
                    // correct place.
                    yOffset += mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR);
                }
            } else {
                assert toolbarPosition == ControlsPosition.BOTTOM;
                yOffset =
                        -(mBottomControlsStacker.getHeightFromLayerToBottom(LayerType.PROGRESS_BAR)
                                        - mBottomControlsStacker.getHeightFromLayerToBottom(
                                                LayerType.BOTTOM_TOOLBAR))
                                - mProgressBarContainer.getHeight()
                                - hairlineHeight;
            }
        } else if (toolbarPosition == ControlsPosition.TOP) {
            yOffset = computeTopProgressBarYOffset(drawingInfo);
        } else {
            // Control container / progress bar container can have a non-zero translation
            // when sitting at the bottom / during animation.
            // TODO(crbug.com/466162772): This calculation is based on the fact that the progress
            // bar lives with toolbar in the scene layer. As a result, the yOffset for the progress
            // bar needs to be based on the control container's position.
            final float controlContainerY = mControlContainer.getView().getY();
            final float progressBarContainerY = mProgressBarContainer.getY();
            yOffset =
                    (int)
                            MathUtils.clamp(
                                    progressBarContainerY - controlContainerY,
                                    0,
                                    mControlContainer.getView().getHeight());
        }
        drawingInfo.progressBarRect.offset(0, yOffset);
        drawingInfo.progressBarBackgroundRect.offset(0, yOffset);
        drawingInfo.progressBarStaticBackgroundRect.offset(0, yOffset);
    }

    /**
     * Returns the {@link Gravity} used to align the top-anchored progress bar relative to the
     * bottom of its anchor view.
     */
    public static int getTopAnchoredProgressBarGravity() {
        return ChromeFeatureList.sAndroidAnimatedProgressBarInBrowser.isEnabled()
                        && ChromeFeatureList.sAndroidApb144Patch4.isEnabled()
                ? Gravity.BOTTOM
                : Gravity.CENTER;
    }

    private int computeTopProgressBarYOffset(DrawingInfo drawingInfo) {
        int hairlineHeight =
                mToolbarHairline.getVisibility() == View.VISIBLE ? mToolbarHairline.getHeight() : 0;
        int gravityOffset =
                getTopAnchoredProgressBarGravity() == Gravity.CENTER
                        ? -drawingInfo.progressBarRect.height() / 2
                        : 0;
        int toolbarTop = mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR);
        int toolbarSceneLayerY;
        if (mControlContainer.getToolbarCaptureHeight() > 0) {
            toolbarSceneLayerY = toolbarTop - mControlContainer.getToolbarTopOffsetInCapture();
        } else if (shouldAdjustForTabletTabStripStartupCapture()) {
            // Before the first tablet capture, the toolbar scene layer is shifted upward to y = 0.
            toolbarSceneLayerY = 0;
        } else {
            toolbarSceneLayerY = toolbarTop;
        }
        return mTopControlsStacker.getHeightFromLayerToTop(TopControlType.PROGRESS_BAR)
                + hairlineHeight
                + gravityOffset
                - toolbarSceneLayerY;
    }

    private boolean shouldAdjustForTabletTabStripStartupCapture() {
        return ChromeFeatureList.sAndroidTabstripStartupCaptureBugFix.isEnabled()
                && !ChromeFeatures.ToolbarSnapshotRefactor.isEnabled()
                && DeviceFormFactor.isNonMultiDisplayContextOnTablet(mToolbarLayout.getContext());
    }

    /**
     * Supplies the customization-path anchor update. When set, it is invoked whenever the stacker
     * notifies this layer of a height change, so the update is driven by TopControlsStacker instead
     * of manual calls.
     */
    void setCustomizationAnchorUpdater(Runnable updater) {
        mCustomizationAnchorUpdater = updater;
    }

    // Progress bar should anchor at the bottom of the top controls.
    // TODO(crbug.com/417238089): The progress bar should become its own offset-positioned
    // TopControlLayer, removing CoordinatorLayout anchoring (setAnchorId) entirely.
    void updateTopAnchorView() {
        // In the customization path, delegate to the controller-supplied updater. This keeps the
        // gravity/anchorGravity ownership in ToolbarPositionController while making the update
        // reactive (driven by TopControlsStacker) instead of via manual calls.
        if (mIsToolbarPositionCustomizationEnabled) {
            if (mCustomizationAnchorUpdater != null) mCustomizationAnchorUpdater.run();
            return;
        }

        if (mProgressBarContainer.getParent() == null) return;

        Runnable progressBarChangeRunnable =
                () -> {
                    if (mControlsPositionSupplier.get() != ControlsPosition.TOP) return;
                    CoordinatorLayout.LayoutParams lp =
                            (CoordinatorLayout.LayoutParams)
                                    mProgressBarContainer.getLayoutParams();
                    lp.setAnchorId(mTopAnchorViewIdSupplier.get());
                    mProgressBarContainer.setLayoutParams(lp);
                };

        // Anchor ID cannot be changed during a layout pass. Post the runnable instead.
        if (((ViewGroup) mProgressBarContainer.getParent()).isInLayout()) {
            mHandler.post(progressBarChangeRunnable);
        } else {
            progressBarChangeRunnable.run();
        }
    }
}
