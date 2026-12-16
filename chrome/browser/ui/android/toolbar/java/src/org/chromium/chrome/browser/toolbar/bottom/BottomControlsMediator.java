// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.bottom;

import android.content.Context;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BottomControlsLayer;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerScrollBehavior;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerVisibility;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.overlay_panel.PanelState;
import org.chromium.chrome.browser.tab.CurrentTabObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.ui.KeyboardVisibilityDelegate.KeyboardVisibilityListener;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier.ChangeObserver;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.function.Supplier;

/**
 * This class is responsible for reacting to events from the outside world, interacting with other
 * coordinators, running most of the business logic associated with the bottom controls component,
 * and updating the model accordingly.
 */
@NullMarked
class BottomControlsMediator
        implements BrowserControlsStateProvider.Observer,
                FullscreenManager.Observer,
                KeyboardVisibilityListener,
                LayoutStateObserver,
                TabObscuringHandler.Observer,
                BottomControlsLayer {
    private static final String TAG = "BotControlsMediator";

    private final CallbackController mCallbackController = new CallbackController();

    /** A {@link WindowAndroid} for watching keyboard visibility events. */
    private final WindowAndroid mWindowAndroid;

    /** The model for the bottom controls component that holds all of its view state. */
    private final PropertyModel mModel;

    /** The browser controls sizer/manager to observe browser controls events. */
    private final BottomControlsStacker mBottomControlsStacker;

    private final BrowserStateBrowserControlsVisibilityDelegate mBrowserControlsVisibilityDelegate;

    /** The fullscreen manager to observe fullscreen events. */
    private final FullscreenManager mFullscreenManager;

    /** The layer type of the bottom controls. */
    private final @LayerType int mLayerType;

    private final OneshotSupplier<BottomControlsContentDelegate> mContentDelegateSupplier;

    private final TabObscuringHandler mTabObscuringHandler;

    /** The height of the top shadow. */
    private final int mBottomControlsShadowHeight;

    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeControllerSupplier;

    private final Supplier<Boolean> mReadAloudRestoringSupplier;

    /** Requests a compositor frame; see {@link #setYOffset(int)}. */
    private final Runnable mRequestRenderRunnable;

    private final NullableObservableSupplier<Tab> mTabSupplier;

    private final ValueChangedCallback<EdgeToEdgeController> mEdgeToEdgeControllerCallback =
            new ValueChangedCallback<>(this::onEdgeToEdgeControllerChanged);

    private final ChangeObserver mEdgeToEdgeChangeObserver = this::onEdgeToEdgeChanged;

    private final Callback<@BrowserControlsState Integer> mBrowserControlsConstraintsObserver =
            this::onBrowserControlsConstraintsChanged;

    private @Nullable CurrentTabObserver mTabObserver;
    private @Nullable EdgeToEdgeController mActiveEdgeToEdgeController;
    private boolean mWasNtpScrollOffEnabled;
    private boolean mIsNtpScrollOffEnabled;

    /** The bottom controls visibility. */
    private boolean mIsBottomControlsVisible;

    /** The height of the bottom bar in pixels, not including the top shadow. */
    private int mBottomControlsHeight;

    /** The state of the overlay panel. */
    private @PanelState int mOverlayPanelState = PanelState.CLOSED;

    /** Whether the swipe layout is currently active. */
    private boolean mIsInSwipeLayout;

    /** Whether the soft keyboard is visible. */
    private boolean mIsKeyboardVisible;

    private boolean mContentViewScrolling;

    private @Nullable LayoutStateProvider mLayoutStateProvider;

    /**
     * Build a new mediator that handles events from outside the bottom controls component.
     *
     * @param windowAndroid A {@link WindowAndroid} for watching keyboard visibility events.
     * @param model The {@link BottomControlsProperties} that holds all the view state for the
     *     bottom controls component.
     * @param controlsStacker The {@link BottomControlsStacker} to manipulate browser controls.
     * @param browserControlsVisibilityDelegate Delegate to show controls transiently.
     * @param fullscreenManager A {@link FullscreenManager} for events related to the browser
     *     controls.
     * @param layerType The layer type of the bottom controls.
     * @param contentDelegateSupplier Supplier of delegate for bottom controls UI operations.
     * @param tabObscuringHandler Delegate object handling obscuring views.
     * @param bottomControlsHeight The height of the bottom bar in pixels.
     * @param bottomControlsShadowHeight The height of the top shadow.
     * @param overlayPanelStateSupplier Supplies the state of the overlay panel.
     * @param edgeToEdgeControllerSupplier Supplies an {@link EdgeToEdgeController} to adjust the
     *     height of the bottom controls when drawing all the way to the edge of the screen.
     * @param tabSupplier Supplies the current tab.
     * @param readAloudRestoringSupplier Supplier that returns true if Read Aloud is currently
     *     restoring its player, e.g. after theme change.
     * @param requestRenderRunnable Requests a new compositor frame.
     */
    BottomControlsMediator(
            WindowAndroid windowAndroid,
            PropertyModel model,
            BottomControlsStacker controlsStacker,
            BrowserStateBrowserControlsVisibilityDelegate browserControlsVisibilityDelegate,
            FullscreenManager fullscreenManager,
            @LayerType int layerType,
            OneshotSupplier<BottomControlsContentDelegate> contentDelegateSupplier,
            TabObscuringHandler tabObscuringHandler,
            int bottomControlsHeight,
            int bottomControlsShadowHeight,
            NonNullObservableSupplier<@PanelState Integer> overlayPanelStateSupplier,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier,
            NullableObservableSupplier<Tab> tabSupplier,
            Supplier<Boolean> readAloudRestoringSupplier,
            Runnable requestRenderRunnable) {
        // Watch for keyboard events so we can hide the bottom toolbar when the keyboard is showing.
        mWindowAndroid = windowAndroid;
        mWindowAndroid.getKeyboardDelegate().addKeyboardVisibilityListener(this);

        mModel = model;

        mBottomControlsStacker = controlsStacker;
        controlsStacker.getBrowserControls().addObserver(this);
        mBrowserControlsVisibilityDelegate = browserControlsVisibilityDelegate;
        mBrowserControlsVisibilityDelegate.addSyncObserver(mBrowserControlsConstraintsObserver);
        mFullscreenManager = fullscreenManager;
        mFullscreenManager.addObserver(this);
        mLayerType = layerType;
        mContentDelegateSupplier = contentDelegateSupplier;
        mTabObscuringHandler = tabObscuringHandler;
        tabObscuringHandler.addObserver(this);

        mBottomControlsHeight = bottomControlsHeight;
        mBottomControlsShadowHeight = bottomControlsShadowHeight;

        mTabSupplier = tabSupplier;
        if (ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            mIsNtpScrollOffEnabled = computeIsNtpScrollOffEnabled();
        }
        mTabObserver =
                new CurrentTabObserver(
                        tabSupplier,
                        new TabObserver() {
                            @Override
                            public void onContentChanged(Tab tab) {
                                BottomControlsMediator.this.onContentViewScrollingStateChanged(
                                        /* scrolling= */ false);
                                updateEdgeToEdgeAndPadding();
                            }

                            @Override
                            public void onUrlUpdated(Tab tab) {
                                updateEdgeToEdgeAndPadding();
                            }

                            @Override
                            public void onCrash(Tab tab) {
                                BottomControlsMediator.this.onContentViewScrollingStateChanged(
                                        /* scrolling= */ false);
                            }

                            @Override
                            public void onHidden(Tab tab, @TabHidingType int type) {
                                BottomControlsMediator.this.onContentViewScrollingStateChanged(
                                        /* scrolling= */ false);
                            }

                            @Override
                            public void onContentViewScrollingStateChanged(boolean scrolling) {
                                BottomControlsMediator.this.onContentViewScrollingStateChanged(
                                        scrolling);
                            }
                        },
                        tab -> {
                            onContentViewScrollingStateChanged(/* scrolling= */ false);
                            updateEdgeToEdgeAndPadding();
                        });

        mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
        mEdgeToEdgeControllerSupplier.addSyncObserverAndCallIfNonNull(
                mEdgeToEdgeControllerCallback);

        mReadAloudRestoringSupplier = readAloudRestoringSupplier;
        mRequestRenderRunnable = requestRenderRunnable;
        mBottomControlsStacker.addLayer(this);

        overlayPanelStateSupplier.addSyncObserverAndCallIfNonNull(
                mCallbackController.makeCancelable(
                        (state) -> {
                            mOverlayPanelState = state;
                            updateAndroidViewVisibility();
                        }));
    }

    void setLayoutStateProvider(LayoutStateProvider layoutStateProvider) {
        mLayoutStateProvider = layoutStateProvider;
        layoutStateProvider.addObserver(this);
    }

    void setBottomControlsVisible(boolean visible) {
        boolean visibilityChanged = mIsBottomControlsVisible != visible;
        mIsBottomControlsVisible = visible;
        updateCompositedViewVisibility();
        updateAndroidViewVisibility();

        // When tab group UI changed from hidden -> visible, request browser controls to show
        // transiently. This is a workaround to when tab is opened in background with a new tab
        // group, the offsets in TabBrowserControlsOffsetHelper is stale. See crbug.com/357398783
        if (visible && visibilityChanged) {
            mBrowserControlsVisibilityDelegate.showControlsTransient();
        }
    }

    void setBottomControlsHeight(@Px int height) {
        if (mBottomControlsHeight == height) return;
        mBottomControlsHeight = height;
        mModel.set(BottomControlsProperties.ANDROID_VIEW_HEIGHT_NO_PADDING, height);
        mBottomControlsStacker.requestLayerUpdate(false);
    }

    /** Clean up anything that needs to be when the bottom controls component is destroyed. */
    void destroy() {
        mCallbackController.destroy();
        getBrowserControls().removeObserver(this);
        mBottomControlsStacker.removeLayer(this);
        mBrowserControlsVisibilityDelegate.removeObserver(mBrowserControlsConstraintsObserver);
        mFullscreenManager.removeObserver(this);
        mWindowAndroid.getKeyboardDelegate().removeKeyboardVisibilityListener(this);
        if (mLayoutStateProvider != null) {
            mLayoutStateProvider.removeObserver(this);
            mLayoutStateProvider = null;
        }
        mEdgeToEdgeControllerSupplier.removeObserver(mEdgeToEdgeControllerCallback);
        if (mActiveEdgeToEdgeController != null) {
            mActiveEdgeToEdgeController.unregisterObserver(mEdgeToEdgeChangeObserver);
        }
        mActiveEdgeToEdgeController = null;
        if (mTabObserver != null) {
            mTabObserver.destroy();
            mTabObserver = null;
        }
        mTabObscuringHandler.removeObserver(this);
    }

    @Override
    public void onBottomControlsHeightChanged(
            int bottomControlsHeight, int bottomControlsMinHeight) {
        // TODO(331829509): Set position in a way that doesn't rely on browser controls size system.
        // Normally our Android view is translated at the end of bottom controls min height
        // animations to place its bottom edge at the min height. This doesn't work during theme
        // change because onControlsOffsetChanged() is never called in that case. Instead we have
        // this special case to make sure the bottom controls aren't covered by the Read Aloud
        // player when it is shown again following browser UI being recreated.
        if (mReadAloudRestoringSupplier.get()) {
            mModel.set(
                    BottomControlsProperties.ANDROID_VIEW_TRANSLATE_Y,
                    mModel.get(BottomControlsProperties.Y_OFFSET));
        }
    }

    void onContentViewScrollingStateChanged(boolean scrolling) {
        if (mContentViewScrolling == scrolling) return;
        mContentViewScrolling = scrolling;
        if (!scrolling && ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            updateAndroidViewVisibility();
        }
    }

    private void onBrowserControlsConstraintsChanged(@BrowserControlsState int constraints) {
        // Mirrors BrowserControlsManager#onConstraintsChanged -> scheduleVisibilityUpdate(). If
        // the Android view show was deferred while scrolling and the offset has already settled
        // at 0, no further onBrowserControlsOffsetUpdate() arrives when the controls become
        // locked, so re-evaluate visibility now that the BOTH deferral no longer applies.
        if (constraints != BrowserControlsState.BOTH
                && ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            updateAndroidViewVisibility();
        }
    }

    @Override
    public void keyboardObscuringChanged(boolean isShowing) {
        mIsKeyboardVisible = isShowing;
        updateCompositedViewVisibility();
        updateAndroidViewVisibility();
    }

    // FullscreenManager.Observer

    @Override
    public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
        updateCompositedViewVisibility();
        updateAndroidViewVisibility();
    }

    @Override
    public void onExitFullscreen(Tab tab) {
        updateCompositedViewVisibility();
        updateAndroidViewVisibility();
    }

    // LayoutStateObserver

    @Override
    public void onStartedShowing(@LayoutType int layoutType) {
        mIsInSwipeLayout = layoutType == LayoutType.TOOLBAR_SWIPE;
        updateAndroidViewVisibility();
    }

    private void onEdgeToEdgeChanged(
            int bottomInset, boolean isDrawingToEdge, boolean isPageOptInToEdge) {
        updateEdgeToEdgeAndPadding();
    }

    /**
     * @return Whether the browser is currently in fullscreen mode.
     */
    private boolean isInFullscreenMode() {
        return mFullscreenManager != null && mFullscreenManager.getPersistentFullscreenMode();
    }

    private void setYOffset(int yOffset) {
        int oldYOffset = mModel.get(BottomControlsProperties.Y_OFFSET);
        mModel.set(BottomControlsProperties.Y_OFFSET, yOffset);

        // Under the jank improvement Y_OFFSET is excluded from the compositor MCP's frame
        // requests because viz normally moves the bar via its OffsetTag. Without a tag the
        // browser owns the motion and nothing else is guaranteed to draw it, so request a frame,
        // unless the composited view isn't drawn, e.g. with Controls-in-Browser.
        if (oldYOffset != yOffset
                && ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()
                && mModel.get(BottomControlsProperties.OFFSET_TAG) == null
                && isCompositedViewVisible()) {
            mRequestRenderRunnable.run();
        }

        // This call also updates the view's position if the animation has just finished.
        updateAndroidViewVisibility();
    }

    private boolean shouldShowShadow() {
        if (mWindowAndroid.getContext() != null) {
            Context context = mWindowAndroid.getContext().get();
            if (context != null && BottomBarConfigUtils.isBottomBarEnabled(context)) {
                return false;
            }
        }
        return mBottomControlsStacker.isTopmostVisibleLayer(mLayerType);
    }

    /**
     * The composited view is the composited version of the Android View. It is used to be able to
     * scroll the bottom controls off-screen synchronously. Since the bottom controls live below the
     * webcontents we re-size the webcontents through {@link
     * BottomControlsStacker#requestLayerUpdate(boolean)} whenever the composited view visibility
     * changes.
     */
    private void updateCompositedViewVisibility() {
        mModel.set(BottomControlsProperties.COMPOSITED_VIEW_VISIBLE, isCompositedViewVisible());
        mBottomControlsStacker.requestLayerUpdate(false);
        mModel.set(BottomControlsProperties.SHOW_SHADOW, shouldShowShadow());
    }

    private int getAndroidViewHeight() {
        return mBottomControlsHeight;
    }

    /**
     * Returns whether the bottom controls should be shown at all. This drives the layer's
     * visibility in the {@link BottomControlsStacker} (and thus the bottom controls height), and is
     * a precondition for both the Android view and the composited view being visible.
     */
    boolean isBottomControlsShown() {
        return mIsBottomControlsVisible && !mIsKeyboardVisible && !isInFullscreenMode();
    }

    /**
     * Returns whether the composited view should be visible. When the browser positions the
     * controls (Controls-in-Browser), only the Android view is drawn.
     */
    boolean isCompositedViewVisible() {
        return isBottomControlsShown() && !BrowserControlsUtils.isBrowserPositioningControls();
    }

    private boolean computeIsNtpScrollOffEnabled() {
        if (mLayerType != LayerType.BOTTOM_APP_BAR) return false;
        Tab tab = mTabSupplier.get();
        Context context =
                mWindowAndroid.getContext() != null ? mWindowAndroid.getContext().get() : null;
        return BottomBarConfigUtils.isNtpScrollOffEnabled(tab, context);
    }

    private boolean isNtpScrollOffEnabled() {
        if (ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            return mIsNtpScrollOffEnabled;
        }
        return computeIsNtpScrollOffEnabled();
    }

    private int calculateBottomPadding() {
        if (isNtpScrollOffEnabled()
                && mActiveEdgeToEdgeController != null
                && mActiveEdgeToEdgeController.isDrawingToEdge()) {
            return mActiveEdgeToEdgeController.getBottomInsetPx();
        }
        return 0;
    }

    /**
     * The Android View is the interactive view. The composited view should always be behind the
     * Android view which means we hide the Android view whenever the composited view is hidden. We
     * also hide the Android view as we are scrolling the bottom controls off screen this is done by
     * checking if {@link BrowserControlsStateProvider#getBottomControlOffset()} is non-zero.
     */
    private void updateAndroidViewVisibility() {
        int bottomPadding = calculateBottomPadding();
        mModel.set(BottomControlsProperties.BOTTOM_PADDING, bottomPadding);

        // NOTE: For native pages (like NTP), the page itself is rendered as a Java View on top of
        // the CompositorView. If we hide the Android view during NTP scroll-off and rely on
        // compositor textures, the bottom controls will be drawn *behind* the NTP view, making
        // them invisible. Thus, we must keep the Android view visible and translate it during
        // browser-driven NTP scroll-off.
        BrowserControlsStateProvider browserControls = getBrowserControls();
        boolean offsetOverridden =
                browserControls instanceof BrowserControlsVisibilityManager manager
                        && manager.offsetOverridden();
        // When the browser positions the controls (Controls-in-Browser), there is no composited
        // view to take over during toolbar swipe, so keep the Android view shown.
        final boolean hideForSwipeLayout =
                mIsInSwipeLayout && !BrowserControlsUtils.isBrowserPositioningControls();
        final boolean visible =
                isBottomControlsShown()
                        && (mOverlayPanelState == PanelState.CLOSED
                                || mOverlayPanelState == PanelState.PEEKED)
                        && !hideForSwipeLayout
                        && (browserControls.getBottomControlOffset() == 0 || offsetOverridden);
        // Defer showing the Android view until scrolling stops, but only while the browser-level
        // constraints still allow the controls to scroll (BOTH). This mirrors
        // BrowserControlsManager#updateVisibility: when something forces the controls SHOWN
        // mid-scroll (e.g. a Message or bottom sheet), the controls animate in and the view must
        // become interactive immediately rather than at the end of the fling.
        if (visible
                && ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()
                && mContentViewScrolling
                && mBrowserControlsVisibilityDelegate.get() == BrowserControlsState.BOTH
                && !offsetOverridden
                && !mModel.get(BottomControlsProperties.ANDROID_VIEW_VISIBLE)
                && !isNtpScrollOffEnabled()) {
            return;
        }
        if (visible) {
            // Translate view so that its bottom is aligned with the "base" y_offset, or the
            // y_offset when the bottom controls aren't offset.
            int translationY;
            EdgeToEdgeController edgeToEdgeController = mActiveEdgeToEdgeController;
            if (isNtpScrollOffEnabled()
                    && edgeToEdgeController != null
                    && edgeToEdgeController.isDrawingToEdge()) {
                int chinHeight = edgeToEdgeController.getBottomInsetPx();
                translationY =
                        -chinHeight + bottomPadding + getBrowserControls().getBottomControlOffset();
            } else {
                // When the browser positions the controls, the BottomControlsStacker's Y_OFFSET
                // already includes the bottom controls offset, so don't add it again.
                int scrollOffset =
                        BrowserControlsUtils.isBrowserPositioningControls()
                                ? 0
                                : getBrowserControls().getBottomControlOffset();
                translationY =
                        mModel.get(BottomControlsProperties.Y_OFFSET)
                                + bottomPadding
                                + scrollOffset;
            }
            mModel.set(BottomControlsProperties.ANDROID_VIEW_TRANSLATE_Y, translationY);
        }
        mModel.set(BottomControlsProperties.ANDROID_VIEW_VISIBLE, visible);
    }

    private void onEdgeToEdgeControllerChanged(
            @Nullable EdgeToEdgeController newController,
            @Nullable EdgeToEdgeController oldController) {
        if (oldController != null) {
            oldController.unregisterObserver(mEdgeToEdgeChangeObserver);
        }
        mActiveEdgeToEdgeController = newController;
        if (mActiveEdgeToEdgeController != null) {
            mActiveEdgeToEdgeController.registerObserver(mEdgeToEdgeChangeObserver);
        }
        updateEdgeToEdgeAndPadding();
    }

    private void updateEdgeToEdgeAndPadding() {
        int androidViewHeight = mBottomControlsHeight;
        if (ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            mIsNtpScrollOffEnabled = computeIsNtpScrollOffEnabled();
        }
        boolean isNtpScrollOffEnabled = isNtpScrollOffEnabled();
        int bottomPadding = calculateBottomPadding();

        int oldBottomPadding = mModel.get(BottomControlsProperties.BOTTOM_PADDING);
        mModel.set(BottomControlsProperties.ANDROID_VIEW_HEIGHT_NO_PADDING, androidViewHeight);
        updateAndroidViewVisibility();
        mBottomControlsStacker.requestLayerUpdate(false);
        if (oldBottomPadding != bottomPadding || mWasNtpScrollOffEnabled != isNtpScrollOffEnabled) {
            mBrowserControlsVisibilityDelegate.showControlsTransient();
        }
        mWasNtpScrollOffEnabled = isNtpScrollOffEnabled;
    }

    @Override
    public void updateObscured(boolean obscureTabContent, boolean obscureToolbar) {
        mModel.set(BottomControlsProperties.IS_OBSCURED, obscureToolbar);
    }

    private BrowserControlsStateProvider getBrowserControls() {
        return mBottomControlsStacker.getBrowserControls();
    }

    // Implements BottomControlsLayer

    @Override
    public @LayerType int getType() {
        return mLayerType;
    }

    @Override
    public int getHeight() {
        return getAndroidViewHeight();
    }

    @Override
    public @LayerScrollBehavior int getScrollBehavior() {
        BottomControlsContentDelegate delegate = mContentDelegateSupplier.get();
        if (delegate != null) return delegate.getScrollBehavior();
        return LayerScrollBehavior.DEFAULT_SCROLL_OFF;
    }

    @Override
    public @LayerVisibility int getLayerVisibility() {
        return isBottomControlsShown() ? LayerVisibility.VISIBLE : LayerVisibility.HIDDEN;
    }

    @Override
    public @Nullable @ColorInt Integer getBackgroundColor() {
        BottomControlsContentDelegate delegate = mContentDelegateSupplier.get();
        if (delegate != null) return delegate.getBackgroundColor();
        return null;
    }

    @Override
    public void onBrowserControlsOffsetUpdate(int layerYOffset) {
        setYOffset(layerYOffset);
        mModel.set(BottomControlsProperties.SHOW_SHADOW, shouldShowShadow());
    }

    @Override
    public int updateOffsetTag(BrowserControlsOffsetTagsInfo offsetTagsInfo) {
        mModel.set(
                BottomControlsProperties.OFFSET_TAG, offsetTagsInfo.getBottomControlsOffsetTag());
        return shouldShowShadow() ? mBottomControlsShadowHeight : 0;
    }

    @Override
    public void clearOffsetTag() {
        mModel.set(BottomControlsProperties.OFFSET_TAG, null);
    }

    ChangeObserver getEdgeToEdgeChangeObserverForTesting() {
        return mEdgeToEdgeChangeObserver;
    }

    void simulateEdgeToEdgeChangeForTesting(
            int bottomInset, boolean isDrawingToEdge, boolean isPageOptedIntoEdgeToEdge) {
        mModel.set(BottomControlsProperties.ANDROID_VIEW_HEIGHT_NO_PADDING, bottomInset);
        onEdgeToEdgeChanged(bottomInset, isDrawingToEdge, isPageOptedIntoEdgeToEdge);
    }
}
