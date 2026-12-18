// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.fullscreen;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.view.View;
import android.view.animation.PathInterpolator;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ObserverList;
import org.chromium.base.TraceEvent;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsSnapHintAction;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.ActivityUtils;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsSizer;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.tab.SadTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabBrowserControlsOffsetHelper;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabObserver;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.BrowserControlsOffsetTagConstraints;
import org.chromium.ui.BrowserControlsOffsetTagDefinitions;
import org.chromium.ui.OffsetTagConstraints;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.util.TokenHolder;

/** A class that manages browser control visibility and positioning. */
@NullMarked
public class BrowserControlsManager implements ActivityStateListener, BrowserControlsSizer {
    // The amount of time to delay the control show request after returning to a once visible
    // activity.  This delay is meant to allow Android to run its Activity focusing animation and
    // have the controls scroll back in smoothly once that has finished.
    private static final long ACTIVITY_RETURN_SHOW_REQUEST_DELAY_MS = 100;

    /**
     * Maximum duration for the control container slide-in animation and the duration for the
     * browser controls height change animation. Note that this value matches the one in
     * browser_controls_offset_manager.cc.
     */
    private static final int CONTROLS_ANIMATION_DURATION_MS = 200;

    private static final class SnapHint {
        public final @BrowserControlsSnapHintAction int action;
        public final float slowness;
        public final boolean isScrollEndOrInertial;

        SnapHint(
                @BrowserControlsSnapHintAction int action,
                float slowness,
                boolean isScrollEndOrInertial) {
            this.action = action;
            this.slowness = slowness;
            this.isScrollEndOrInertial = isScrollEndOrInertial;
        }
    }

    /**
     * Minimum duration of the snap animation triggered by a snap hint with CIB, for the fastest
     * scrolls. The slowest scrolls use {@link #CONTROLS_ANIMATION_DURATION_MS}. Matches the
     * renderer-driven snap animation in browser_controls_offset_manager.cc.
     */
    private static final int SNAP_ANIMATION_MIN_DURATION_MS = 75;

    /**
     * Control points of the cubic bezier easing curve, from (0, 0) to (1, 1), for browser controls
     * animations with CIB. The Android controls and the renderer viewport both use this curve so
     * that they move together. Linear for now.
     */
    private static final float CIB_ANIMATION_CURVE_X1 = 0.f;

    private static final float CIB_ANIMATION_CURVE_Y1 = 0.f;
    private static final float CIB_ANIMATION_CURVE_X2 = 1.f;
    private static final float CIB_ANIMATION_CURVE_Y2 = 1.f;

    /** Interpolator for the Android controls following the CIB easing curve above. */
    private static final PathInterpolator CIB_ANIMATION_INTERPOLATOR =
            new PathInterpolator(
                    CIB_ANIMATION_CURVE_X1,
                    CIB_ANIMATION_CURVE_Y1,
                    CIB_ANIMATION_CURVE_X2,
                    CIB_ANIMATION_CURVE_Y2);

    private final Activity mActivity;
    private final BrowserStateBrowserControlsVisibilityDelegate mBrowserVisibilityDelegate;
    @ControlsPosition private int mControlsPosition;
    private final TokenHolder mHidingTokenHolder =
            new TokenHolder(
                    () ->
                            scheduleVisibilityUpdate(
                                    /* immediate= */ ChromeFeatureList.sBrowserControlsHidingToken
                                            .isEnabled()));

    /**
     * An observable for browser controls being at its minimum height or not. This is as good as the
     * controls being hidden when both min heights are 0.
     */
    private final SettableNonNullObservableSupplier<Boolean> mControlsAtMinHeight =
            ObservableSuppliers.createNonNull(false);

    private @Nullable TabModelSelectorTabObserver mTabControlsObserver;
    private @Nullable ControlContainer mControlContainer;
    private int mTopControlsHeight;
    private int mTopControlsMinHeight;
    private int mBottomControlsHeight;
    private int mBottomControlsMinHeight;
    private int mBottomControlsAdditionalHeight;
    private boolean mAnimateBrowserControlsHeightChanges;

    private int mRendererTopControlOffset;
    private int mRendererBottomControlOffset;
    private int mRendererTopContentOffset;
    private int mRendererTopControlsMinHeightOffset;
    private int mRendererBottomControlsMinHeightOffset;

    // With CIB, the heights of the controls when the offsets above were last applied. The offsets
    // are relative to the heights, so the controls move when the heights change even if the
    // offsets don't, and the renderer, which positions its viewport in pixels, must be told.
    private int mAppliedTopControlsHeight;
    private int mAppliedBottomControlsHeight;
    private boolean mRendererTopControlsMinHeightChanged;
    private boolean mRendererBottomControlsMinHeightChanged;

    // With CIB, the last snap hint that wasn't applied yet because an animation was running. The
    // renderer doesn't report the same hint again during a scroll, so it's applied when the
    // animation ends instead.
    // TODO(crbug.com/591869945): Polish how snap hints interact with other animations, e.g.
    // whether a hint should interrupt a running animation instead of waiting for it to end.
    private @Nullable SnapHint mSnapHint;

    // Whether a snap hint hid the controls during the current scroll.
    private boolean mDidHideThisScroll;

    // With CIB, the browser controls visible heights that the running
    // mControlsAnimator animates to.
    private int mControlsAnimatorTargetTopVisibleHeight;
    private int mControlsAnimatorTargetBottomVisibleHeight;

    // With CIB, whether the renderer was sent an animation during the current
    // browser controls state update.
    private boolean mRendererAnimationSentDuringUpdate;

    private @Nullable ActivityTabTabObserver mActiveTabObserver;

    private final ObserverList<BrowserControlsStateProvider.Observer> mControlsObservers =
            new ObserverList<>();
    private final FullscreenHtmlApiHandlerBase mHtmlApiHandler;
    private @Nullable Tab mTab;

    /** The animator for the Android browser controls. */
    private @Nullable ValueAnimator mControlsAnimator;

    private @Nullable ValueAnimator mBrowserDrivenHideAnimator;

    // Whether mControlsAnimator, if running, ends with the controls fully shown: a show or a height
    // change animation, as opposed to a hide.
    private boolean mIsAnimatingToShow;

    /**
     * Indicates if control offset is in the overridden state by animation. Stays {@code true} from
     * animation start till the next offset update from compositor arrives.
     */
    private boolean mOffsetOverridden;

    private boolean mContentViewScrolling;

    private boolean mForceRelayoutOnVisibilityChange;

    private @BrowserControlsState int mLastConstraints = BrowserControlsState.BOTH;

    private BrowserControlsOffsetTagDefinitions mOffsetTagDefinitions =
            new BrowserControlsOffsetTagDefinitions();

    // These are the renderer offsets of the controls just prior to the first frame of an animation,
    // before height changes are applied. During the animation, all offsets sent from the renderer
    // will be referencing the new height. The last frame of the animation occurs when the browser
    // receives an offset from the renderer that is equal to the initial offset.
    private int mTopAnimationInitialOffset;
    private int mBottomAnimationInitialOffset;
    private boolean mHasTopControlsHeightAnimation;
    private boolean mHasBottomControlsHeightAnimation;

    private final Runnable mUpdateVisibilityRunnable = this::updateVisibility;

    /**
     * Creates an instance of the browser controls manager.
     *
     * @param activity The activity that supports browser controls.
     * @param controlsPosition Where the browser controls are.
     * @param multiWindowDispatcher The multi-window mode observer for exiting fullscreen when the
     *     user drags the window out of edge-to-edge fullscreen
     */
    public BrowserControlsManager(
            Activity activity,
            @ControlsPosition int controlsPosition,
            MultiWindowModeStateDispatcher multiWindowDispatcher) {
        this(activity, controlsPosition, true, multiWindowDispatcher);
    }

    /**
     * Creates an instance of the browser controls manager.
     *
     * @param activity The activity that supports browser controls.
     * @param controlsPosition Where the browser controls are.
     * @param exitFullscreenOnStop Whether fullscreen mode should exit on stop - should be true for
     *     Activities that are not always fullscreen.
     * @param multiWindowDispatcher The multi-window mode observer for exiting fullscreen when the
     *     user drags the window out of edge-to-edge fullscreen
     */
    public BrowserControlsManager(
            Activity activity,
            @ControlsPosition int controlsPosition,
            boolean exitFullscreenOnStop,
            MultiWindowModeStateDispatcher multiWindowDispatcher) {
        mActivity = activity;
        mControlsPosition = controlsPosition;
        mHtmlApiHandler =
                FullscreenHtmlApiHandlerFactory.createInstance(
                        activity,
                        mControlsAtMinHeight,
                        exitFullscreenOnStop,
                        multiWindowDispatcher);
        mBrowserVisibilityDelegate =
                new BrowserStateBrowserControlsVisibilityDelegate(
                        mHtmlApiHandler.getPersistentFullscreenModeSupplier());
        mBrowserVisibilityDelegate.addSyncObserverAndPostIfNonNull(this::onConstraintsChanged);
    }

    private void updateVisibility() {
        int visibility = shouldShowAndroidControls() ? View.VISIBLE : View.INVISIBLE;
        if (mControlContainer == null
                || mControlContainer.getView().getVisibility() == visibility) {
            return;
        } else if (visibility == View.VISIBLE
                && mContentViewScrolling
                && assumeNonNull(mBrowserVisibilityDelegate.get()) == BrowserControlsState.BOTH) {
            // TODO(crbug.com/430320400): mBrowserVisibilityDelegate.get() never
            // returns null, but ObservableSupplier.get() returns @Nullable.

            // Don't make the controls visible until scrolling has stopped to avoid
            // doing it more often than we need to. onContentViewScrollingStateChanged
            // will schedule us again when scrolling ceases.
            return;
        }

        try (TraceEvent _ =
                TraceEvent.scoped("BrowserControlsManager.onAndroidVisibilityChanged")) {
            mControlContainer.getView().setVisibility(visibility);
            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onAndroidControlsVisibilityChanged(visibility);
            }
            if (mForceRelayoutOnVisibilityChange && shouldShowAndroidControls()) {
                // requestLayout is required to trigger a new gatherTransparentRegion(),
                // which only occurs together with a layout and let's SurfaceFlinger
                // trim overlays.
                // This may be almost equivalent to using View.GONE, but we still use
                // View.INVISIBLE since drawing caches etc. won't be destroyed, and the
                // layout may be less expensive. The overlay trimming optimization
                // only works pre-Android N (see https://crbug.com/41321012), so this
                // call should be removed entirely once it's confirmed to be safe.
                ViewUtils.requestLayout(
                        mControlContainer.getView(),
                        "BrowserControlsManager.mUpdateVisibilityRunnable Runnable");
                mForceRelayoutOnVisibilityChange = false;
            }
        }
    }

    /**
     * Initializes the browser controls manager with the required dependencies.
     *
     * @param controlContainer Container holding the controls (Toolbar).
     * @param activityTabProvider Provider of the current activity tab.
     * @param modelSelector The tab model selector that will be monitored for tab changes.
     * @param resControlContainerHeight The dimension resource ID for the control container height.
     */
    public void initialize(
            @Nullable ControlContainer controlContainer,
            ActivityTabProvider activityTabProvider,
            final TabModelSelector modelSelector,
            int resControlContainerHeight) {
        mHtmlApiHandler.initialize(activityTabProvider, modelSelector);
        ApplicationStatus.registerStateListenerForActivity(this, mActivity);
        mActiveTabObserver =
                new ActivityTabTabObserver(activityTabProvider) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        setTab(tab);

                        // The tab that's been switched away from is never going to update us that
                        // the scroll event stopped.
                        assumeNonNull(mTabControlsObserver);
                        mTabControlsObserver.onContentViewScrollingStateChanged(false);
                    }
                };

        mTabControlsObserver =
                new TabModelSelectorTabObserver(modelSelector) {
                    @Override
                    public void onInteractabilityChanged(Tab tab, boolean interactable) {
                        if (!interactable) return;
                        maybeSyncOffsetsFromTab(tab);
                    }

                    @Override
                    public void onContentChanged(Tab tab) {
                        if (tab.isShowingCustomView()) {
                            showAndroidControls(false);
                            return;
                        }
                        maybeSyncOffsetsFromTab(tab);
                        // E.g. a web page replaced a native page. Its renderer wasn't told where
                        // the controls are, since the state updates for the navigation arrived
                        // while the native page was showing.
                        syncRendererWithControls(tab);
                    }

                    @Override
                    public void onRendererResponsiveStateChanged(Tab tab, boolean isResponsive) {
                        if (tab == getTab() && !isResponsive) showAndroidControls(false);
                    }

                    @Override
                    public void onBrowserControlsOffsetChanged(
                            Tab tab,
                            int topControlsOffset,
                            int bottomControlsOffset,
                            int contentOffset,
                            int topControlsMinHeightOffset,
                            int bottomControlsMinHeightOffset) {
                        // This observer method responds to updates to the renderer's offsets.
                        // With CIB, the renderer's offsets aren't calculated in the renderer
                        // anymore. They are calculated and updated in the browser, so
                        // BrowserControlsManager shouldn't be notified anymore, but there is
                        // another observer, MediaCaptureOverlayController, that still needs the
                        // notification.
                        // TODO(crbug.com/592279081): Once CIB launches, have the other observers
                        // listen to BrowserControlsStateProvider.Observer instead, and remove
                        // this function from TabObserver.
                        if (BrowserControlsUtils.isBrowserPositioningControls()) return;
                        if (tab == getTab() && tab.isUserInteractable() && !tab.isNativePage()) {
                            onOffsetsChanged(
                                    topControlsOffset,
                                    bottomControlsOffset,
                                    contentOffset,
                                    topControlsMinHeightOffset,
                                    bottomControlsMinHeightOffset);
                        }
                    }

                    @Override
                    public void onBrowserControlsSnapHintChanged(
                            Tab tab,
                            @BrowserControlsSnapHintAction int action,
                            float slowness,
                            boolean isScrollEndOrInertial) {
                        if (tab == getTab() && tab.isUserInteractable() && !tab.isNativePage()) {
                            onSnapHintChanged(action, slowness, isScrollEndOrInertial);
                        }
                    }

                    @Override
                    public void onBrowserControlsStateUpdated(
                            Tab tab,
                            @BrowserControlsState int constraints,
                            @BrowserControlsState int current,
                            boolean animate) {
                        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
                        // Unlike offsets and snap hints, state updates aren't repeated, so don't
                        // drop them for a tab that isn't interactable yet, e.g. one whose view
                        // isn't attached when it's shown. Tabs in non-browsing layouts are already
                        // excluded, as getTab() is null then.
                        if (tab == getTab() && !tab.isNativePage()) {
                            applyConstraintsToControlsAndRenderer(constraints, current, animate);
                        }
                    }

                    @Override
                    public void onOffsetTagsInfoChanged(
                            Tab tab,
                            BrowserControlsOffsetTagsInfo oldOffsetTagsInfo,
                            BrowserControlsOffsetTagsInfo offsetTagsInfo,
                            @BrowserControlsState int constraints) {
                        int hairlineHeight = getTopControlsHairlineHeight();
                        offsetTagsInfo.mTopControlsAdditionalHeight = hairlineHeight;
                        offsetTagsInfo.mContentConstraints =
                                new OffsetTagConstraints(0, 0, -mTopControlsHeight, 0);
                        if (!BrowserControlsUtils.isBrowserPositioningControls()) {
                            offsetTagsInfo.mTopControlsConstraints =
                                    new OffsetTagConstraints(
                                            0, 0, -(mTopControlsHeight + hairlineHeight), 0);
                        }

                        onConstraintsChanged(constraints);
                        // Notify observers of changes before passing tags to native so observers
                        // can set their relevant fields in offsetTagsInfo.
                        notifyOffsetTagsChanged(oldOffsetTagsInfo, offsetTagsInfo, constraints);

                        offsetTagsInfo
                                .getConstraints()
                                .assertAndFixConstraints(
                                        "BrowserControlsManager constraints changed ");
                        updateOffsetTagDefinitions(
                                new BrowserControlsOffsetTagDefinitions(
                                        offsetTagsInfo.getTags(), offsetTagsInfo.getConstraints()));
                    }

                    @Override
                    public void onContentViewScrollingStateChanged(boolean scrolling) {
                        mContentViewScrolling = scrolling;
                        // A new scroll may hide the controls again.
                        if (scrolling) mDidHideThisScroll = false;
                        if (!scrolling
                                && shouldShowAndroidControls()
                                && mControlContainer.getView().getVisibility() != View.VISIBLE) {
                            scheduleVisibilityUpdate();
                        }
                    }
                };
        assert controlContainer != null;
        mControlContainer = controlContainer;
        int controlContainerHeight =
                mActivity.getResources().getDimensionPixelSize(resControlContainerHeight);

        switch (mControlsPosition) {
            case ControlsPosition.TOP:
                assert resControlContainerHeight != ActivityUtils.NO_RESOURCE_ID;
                mTopControlsHeight = controlContainerHeight;
                break;
            case ControlsPosition.BOTTOM:
                assert resControlContainerHeight != ActivityUtils.NO_RESOURCE_ID;
                mBottomControlsHeight = controlContainerHeight;
                break;
        }
        mRendererTopContentOffset = mTopControlsHeight;
        mAppliedTopControlsHeight = mTopControlsHeight;
        mAppliedBottomControlsHeight = mBottomControlsHeight;
        scheduleVisibilityUpdate();
    }

    /**
     * @return {@link FullscreenManager} object.
     */
    public FullscreenManager getFullscreenManager() {
        return mHtmlApiHandler;
    }

    @Override
    public BrowserStateBrowserControlsVisibilityDelegate getBrowserVisibilityDelegate() {
        return mBrowserVisibilityDelegate;
    }

    /**
     * @return The currently selected tab for fullscreen.
     */
    @VisibleForTesting
    public @Nullable Tab getTab() {
        return mTab;
    }

    private void onSnapHintChanged(
            @BrowserControlsSnapHintAction int action,
            float slowness,
            boolean isScrollEndOrInertial) {
        mSnapHint = new SnapHint(action, slowness, isScrollEndOrInertial);
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;

        // Like the renderer-driven snap animation in BrowserControlsOffsetManager, don't interrupt
        // a running animation. Unlike the renderer, which applies the latest hint on every scroll
        // update, the browser is only sent each hint once per scroll, so keep it in mSnapHint and
        // apply it when the animation ends, see onControlsAnimatorEnded().
        if (mControlsAnimator != null) return;
        applySnapHint();
    }

    /**
     * Snaps the controls fully shown or hidden as {@link #mSnapHint} suggests, following the same
     * rules as the renderer-driven snap animation in BrowserControlsOffsetManager. The animation
     * also animates the renderer viewport, see startControlsAnimator().
     */
    private void applySnapHint() {
        SnapHint snapHint = mSnapHint;
        if (snapHint == null) return;
        mSnapHint = null;
        assert mControlsAnimator == null;

        boolean hide = snapHint.action == BrowserControlsSnapHintAction.CAN_HIDE;
        // Hide at most once per scroll until the user lifts their finger.
        if (hide && mDidHideThisScroll && !snapHint.isScrollEndOrInertial) return;

        // Respect the visibility constraints, e.g. the controls locked shown while a page loads.
        @BrowserControlsState
        int constraints = TabBrowserControlsConstraintsHelper.getConstraints(getTab());
        if (hide && constraints == BrowserControlsState.SHOWN) return;
        if (!hide && constraints == BrowserControlsState.HIDDEN) return;

        // A faster scroll animates the controls faster.
        long fullDurationMs =
                Math.round(
                        SNAP_ANIMATION_MIN_DURATION_MS
                                + snapHint.slowness
                                        * (CONTROLS_ANIMATION_DURATION_MS
                                                - SNAP_ANIMATION_MIN_DURATION_MS));
        if (hide) {
            runBrowserDrivenHideAnimation(fullDurationMs);
            if (mControlsAnimator != null) mDidHideThisScroll = true;
        } else {
            runBrowserDrivenShowAnimation(fullDurationMs, /* scaleDuration= */ true);
        }
    }

    /**
     * Called when a browser-driven controls animation ends. With CIB, applies the snap hint that
     * arrived while it was running, if any.
     */
    private void onControlsAnimatorEnded() {
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
        // Don't interrupt an animation that started in the meantime.
        if (mControlsAnimator != null) return;
        // The animation that moved the controls into place, e.g. after a position change, is over,
        // so are the height change animations.
        endBrowserDrivenHeightChangeAnimations();
        applySnapHint();
    }

    private void applyConstraintsToControlsAndRenderer(
            @BrowserControlsState int constraints,
            @BrowserControlsState int current,
            boolean animate) {
        if (constraints == BrowserControlsState.BOTH && current == BrowserControlsState.BOTH) {
            return;
        }
        // The state update decides where the controls go, so drop the snap hint that is waiting
        // for a running animation to end.
        mSnapHint = null;
        // An animation that was already running before this update, as opposed to one this update
        // starts, which startControlsAnimator() sends to the renderer.
        ValueAnimator runningAnimator = mControlsAnimator;
        mRendererAnimationSentDuringUpdate = false;
        boolean hide =
                constraints == BrowserControlsState.HIDDEN
                        || current == BrowserControlsState.HIDDEN;
        // A non-animated change replaces any running animation without letting it move the
        // controls.
        if (!animate) cancelControlsAnimator();
        if (hide) {
            hideAndroidControlsInternal(animate);
        } else {
            showAndroidControls(animate);
        }

        // If no animation is running because the Android controls were already in place, the
        // renderer might not be. This happens during every cross process navigation, where we
        // create a new renderer with default heights and shown ratios. If this happens, snap the
        // renderer to the browser's position, unless moving the Android controls above already did.
        if (mControlsAnimator == null) {
            if (!mRendererAnimationSentDuringUpdate) {
                startRendererControlsAnimation(
                        getTopControlsHeight() + getTopControlOffset(),
                        getBottomControlsHeight() - getBottomControlOffset(),
                        /* durationMs= */ 0);
            }
        } else if (mControlsAnimator == runningAnimator) {
            // An animation is already running, e.g. a show started when a navigation began. The
            // renderer it was sent to might have been replaced since, e.g. by the new document's
            // after the navigation commits, so send the animation to the renderer again for the
            // time left. The Android controls keep animating as they are.
            sendControlsAnimatorToRenderer();
        }
    }

    /** Cancels {@link #mControlsAnimator} without letting it move the controls. */
    private void cancelControlsAnimator() {
        if (mControlsAnimator == null) return;
        mControlsAnimator.removeAllListeners();
        mControlsAnimator.cancel();
        mControlsAnimator = null;
        mBrowserDrivenHideAnimator = null;
        // Its onAnimationEnd() isn't called.
        endBrowserDrivenHeightChangeAnimations();
    }

    /**
     * With CIB, ends the height change animations, which the browser runs with {@link
     * #mControlsAnimator}, when it ends or is cancelled.
     */
    private void endBrowserDrivenHeightChangeAnimations() {
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
        if (mHasTopControlsHeightAnimation) topControlsAnimationEnded();
        if (mHasBottomControlsHeightAnimation) bottomControlsAnimationEnded();
    }

    private void setTab(@Nullable Tab tab) {
        Tab previousTab = getTab();
        // With CIB, stop the previous tab's animation without letting it move the controls. Its
        // cancel listeners would otherwise record its end position for the new tab before
        // restoreControlsPositions() reads the new tab's offsets.
        if (BrowserControlsUtils.isBrowserPositioningControls() && previousTab != tab) {
            cancelControlsAnimator();
        }
        mTab = tab;
        if (previousTab != tab) {
            mSnapHint = null;
            if (tab != null) {
                mBrowserVisibilityDelegate.showControlsTransient();
                if (tab.isUserInteractable()) restoreControlsPositions();
                // With CIB, state updates for this tab that arrived before it became the current
                // tab were dropped, see onBrowserControlsStateUpdated(). Nothing else hides the
                // controls again, e.g. for a Trusted Web Activity that verified its origin before
                // its tab became current, so apply HIDDEN constraints now. SHOWN and BOTH are
                // handled by showControlsTransient() and the updates that follow the tab being
                // shown.
                if (BrowserControlsUtils.isBrowserPositioningControls()
                        && !tab.isNativePage()
                        && TabBrowserControlsConstraintsHelper.getConstraints(tab)
                                == BrowserControlsState.HIDDEN) {
                    // This also tells the renderer where the controls are.
                    applyConstraintsToControlsAndRenderer(
                            BrowserControlsState.HIDDEN,
                            BrowserControlsState.BOTH,
                            /* animate= */ false);
                } else {
                    // The tab's renderer might not know where the controls are, e.g. if its state
                    // updates arrived before the tab became the current tab.
                    syncRendererWithControls(tab);
                }
            }
        }

        if (tab == null
                && assumeNonNull(mBrowserVisibilityDelegate.get()) != BrowserControlsState.HIDDEN) {
            setPositionsForTabToNonFullscreen();
        }
    }

    // ActivityStateListener

    @Override
    public void onActivityStateChange(Activity activity, int newState) {
        if (newState == ActivityState.STARTED) {
            PostTask.postDelayedTask(
                    TaskTraits.UI_DEFAULT,
                    mBrowserVisibilityDelegate::showControlsTransient,
                    ACTIVITY_RETURN_SHOW_REQUEST_DELAY_MS);
        } else if (newState == ActivityState.DESTROYED) {
            ApplicationStatus.unregisterActivityStateListener(this);
        }
    }

    @Override
    public float getBrowserControlHiddenRatio() {
        return mControlsPosition == ControlsPosition.TOP
                ? getTopControlHiddenRatio()
                : getBottomControlHiddenRatio();
    }

    @Override
    public float getTopControlHiddenRatio() {
        return getTopControlsHeight() == 0
                ? 1.0f
                : Math.abs((float) getTopControlOffset() / getTopControlsHeight());
    }

    @Override
    public float getBottomControlHiddenRatio() {
        return getBottomControlsHeight() == 0
                ? 1.0f
                : Math.abs((float) getBottomControlOffset() / getBottomControlsHeight());
    }

    /**
     * @return True if the browser controls are showing as much as the min height. Note that this is
     *     the same as {@link
     *     BrowserControlsUtils#areBrowserControlsOffScreen(BrowserControlsStateProvider)} when both
     *     min-heights are 0.
     */
    @VisibleForTesting
    public boolean areBrowserControlsAtMinHeight() {
        return mControlsAtMinHeight.get();
    }

    /**
     * Returns whether the height change that was just made is animated. With CIB, the browser
     * animates it, so only if it started {@link #mControlsAnimator}: it moves hidden controls to
     * the new heights without animation, and the animator ends right away if animators are
     * disabled. Otherwise, nothing would end the height change animation.
     */
    private boolean isHeightChangeAnimationRunning() {
        if (!shouldAnimateBrowserControlsHeightChanges()) return false;
        return !BrowserControlsUtils.isBrowserPositioningControls() || mControlsAnimator != null;
    }

    private void bottomControlsAnimationMaybeStarted(
            int oldHeight, int oldMinHeight, int newHeight, int newMinHeight) {
        bottomControlsAnimationMaybeStarted(
                oldHeight, oldMinHeight, newHeight, newMinHeight, getBottomControlOffset());
    }

    private void bottomControlsAnimationMaybeStarted(
            int oldHeight, int oldMinHeight, int newHeight, int newMinHeight, int initialOffset) {
        mHasBottomControlsHeightAnimation = isHeightChangeAnimationRunning();
        if (mHasBottomControlsHeightAnimation) {
            mBottomAnimationInitialOffset = initialOffset;
            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onBottomControlsHeightAnimationStarted();
            }
        }
        if (!isVisibilityForced()) {
            updateBottomControlsOffsetTagConstraints(
                    oldHeight, oldMinHeight, newHeight, newMinHeight);
        }
    }

    @Override
    public boolean hasBottomControlsHeightAnimation() {
        return mHasBottomControlsHeightAnimation;
    }

    boolean hasTopControlsHeightAnimationForTesting() {
        return mHasTopControlsHeightAnimation;
    }

    private void bottomControlsAnimationEnded() {
        mHasBottomControlsHeightAnimation = false;
        for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
            obs.onBottomControlsHeightAnimationEnded();
        }
        if (!isVisibilityForced()) {
            updateBottomControlsOffsetTagConstraints(
                    mBottomControlsHeight,
                    mBottomControlsMinHeight,
                    mBottomControlsHeight,
                    mBottomControlsMinHeight);
        }
    }

    @Override
    public void setBottomControlsHeight(int bottomControlsHeight, int bottomControlsMinHeight) {
        if (mBottomControlsHeight == bottomControlsHeight
                && mBottomControlsMinHeight == bottomControlsMinHeight) {
            return;
        }
        try (TraceEvent _ = TraceEvent.scoped("BrowserControlsManager.setBottomControlsHeight")) {
            final int oldBottomControlsHeight = mBottomControlsHeight;
            final int oldBottomControlsMinHeight = mBottomControlsMinHeight;
            mBottomControlsHeight = bottomControlsHeight;
            mBottomControlsMinHeight = bottomControlsMinHeight;

            if (browserAnimatesHeightChanges()) {
                if (shouldAnimateBrowserControlsHeightChanges()) {
                    runBrowserDrivenBottomControlsHeightChangeAnimation(
                            oldBottomControlsHeight, oldBottomControlsMinHeight);
                } else if (BrowserControlsUtils.isBrowserPositioningControls()) {
                    snapControlsToNewHeights(
                            shouldHideControlsOnHeightChange(
                                    getTopControlsHeight(), oldBottomControlsHeight));
                } else {
                    updateBrowserControlsOffsets(
                            /* toNonFullscreen= */ false,
                            0,
                            0,
                            getTopControlsHeight(),
                            getTopControlsMinHeight(),
                            getBottomControlsMinHeight());
                }
            }

            // Signal that the animation started even if canAnimateNativeBrowserControls() returns
            // false in the previous block, in case the browser driven animation changes to a
            // renderer driven animation. With CIB, an animation that the browser runs already did.
            if (!BrowserControlsUtils.isBrowserPositioningControls() || mControlsAnimator == null) {
                bottomControlsAnimationMaybeStarted(
                        oldBottomControlsHeight,
                        oldBottomControlsMinHeight,
                        bottomControlsHeight,
                        bottomControlsMinHeight);
            }

            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onBottomControlsHeightChanged(mBottomControlsHeight, mBottomControlsMinHeight);
            }
        }
    }

    @Override
    public void setBottomControlsAdditionalHeight(int height) {
        mBottomControlsAdditionalHeight = height;
    }

    private void topControlsAnimationMaybeStarted(
            int oldHeight, int oldMinHeight, int newHeight, int newMinHeight) {
        topControlsAnimationMaybeStarted(
                oldHeight, oldMinHeight, newHeight, newMinHeight, getTopControlOffset());
    }

    private void topControlsAnimationMaybeStarted(
            int oldHeight, int oldMinHeight, int newHeight, int newMinHeight, int initialOffset) {
        boolean wasAnimating = mHasTopControlsHeightAnimation;
        mHasTopControlsHeightAnimation =
                isHeightChangeAnimationRunning()
                        && (oldHeight != newHeight || oldMinHeight != newMinHeight);
        if (mHasTopControlsHeightAnimation) {
            mTopAnimationInitialOffset = initialOffset;
            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onTopControlsHeightAnimationStarted();
            }
        } else if (wasAnimating) {
            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onTopControlsHeightAnimationEnded();
            }
        }
        if (!isVisibilityForced()) {
            updateTopControlsOffsetTagConstraints(oldHeight, oldMinHeight, newHeight, newMinHeight);
        }
    }

    private void topControlsAnimationEnded() {
        mHasTopControlsHeightAnimation = false;
        for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
            obs.onTopControlsHeightAnimationEnded();
        }
        if (!isVisibilityForced()) {
            updateTopControlsOffsetTagConstraints(
                    mTopControlsHeight,
                    mTopControlsMinHeight,
                    mTopControlsHeight,
                    mTopControlsMinHeight);
        }
    }

    @Override
    public void setTopControlsHeight(int topControlsHeight, int topControlsMinHeight) {
        if (mTopControlsHeight == topControlsHeight
                && mTopControlsMinHeight == topControlsMinHeight) {
            return;
        }
        try (TraceEvent _ = TraceEvent.scoped("BrowserControlsManager.setTopControlsHeight")) {
            final int oldTopHeight = mTopControlsHeight;
            final int oldTopMinHeight = mTopControlsMinHeight;
            mTopControlsHeight = topControlsHeight;
            mTopControlsMinHeight = topControlsMinHeight;

            if (shouldAnimateBrowserControlsHeightChanges()) {
                // The renderer animates the change when it can; otherwise animate here.
                if (browserAnimatesHeightChanges()) {
                    runBrowserDrivenTopControlsHeightChangeAnimation(oldTopHeight, oldTopMinHeight);
                }
            } else if (BrowserControlsUtils.isBrowserPositioningControls()) {
                snapControlsToNewHeights(
                        shouldHideControlsOnHeightChange(oldTopHeight, getBottomControlsHeight()));
            } else if (!canAnimateNativeBrowserControls() || canSnapToNewHeight()) {
                showAndroidControls(false);
            }

            // Signal that the animation started even if canAnimateNativeBrowserControls() returns
            // false in the previous block, in case the browser driven animation changes to a
            // renderer driven animation. With CIB, an animation that the browser runs already did.
            if (!BrowserControlsUtils.isBrowserPositioningControls() || mControlsAnimator == null) {
                topControlsAnimationMaybeStarted(
                        oldTopHeight, oldTopMinHeight, topControlsHeight, topControlsMinHeight);
            }

            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onTopControlsHeightChanged(mTopControlsHeight, mTopControlsMinHeight);
            }
        }
    }

    @Override
    public void setAnimateBrowserControlsHeightChanges(
            boolean animateBrowserControlsHeightChanges) {
        mAnimateBrowserControlsHeightChanges = animateBrowserControlsHeightChanges;
    }

    @Override
    public int getTopControlsHeight() {
        return mTopControlsHeight;
    }

    @Override
    public int getTopControlsHairlineHeight() {
        if (mControlContainer == null) {
            return 0;
        } else {
            return mControlContainer.getToolbarHairlineHeight();
        }
    }

    @Override
    public int getTopControlsMinHeight() {
        return mTopControlsMinHeight;
    }

    @Override
    public int getBottomControlsHeight() {
        return mBottomControlsHeight;
    }

    @Override
    public int getBottomControlsMinHeight() {
        return mBottomControlsMinHeight;
    }

    @Override
    public boolean shouldAnimateBrowserControlsHeightChanges() {
        return mAnimateBrowserControlsHeightChanges;
    }

    private boolean shouldUpdateOffsetsWhenConstraintsChange(
            @BrowserControlsState int constraints) {
        // With BCIV enabled, scrolls will not update the offsets in the browser's property models
        // anymore. The browser compositor frame will always show the controls in their fully
        // visible state. When the controls become locked, their offset tags will be removed, which
        // means the offset tag values won't be applied anymore, which means the controls will be
        // drawn at their fully visible positions. If the controls were not at their fully visible
        // positions before their offset tags were removed, then we need to update the property
        // models with the correct offsets to avoid visible jumps.
        // More specifically, there are two cases where this happens when the controls become locked
        // after being scrolled off screen:
        // - If we transition to a HIDDEN state, then the renderer sees the controls are already not
        // visible, so it will not notify the browser to hide them. So the browser needs to update
        // the offsets to hide the controls.
        // - If we transition to a SHOWN state, the browser also needs to update the offsets,
        // otherwise the animation to show the controls will start with a frame where the controls
        // are fully visible.
        if (constraints == BrowserControlsState.HIDDEN) {
            return true;
        }

        boolean areControlsOffscreen = false;
        if (getControlsPosition() == ControlsPosition.TOP) {
            areControlsOffscreen = getContentOffset() == getTopControlsMinHeight();
        } else if (getControlsPosition() == ControlsPosition.BOTTOM) {
            areControlsOffscreen = getBottomContentOffset() == getBottomControlsMinHeight();
        }

        return (areControlsOffscreen && constraints == BrowserControlsState.SHOWN);
    }

    @Override
    public int getContentOffset() {
        return mRendererTopContentOffset;
    }

    @Override
    public int getTopControlOffset() {
        // If the height is currently 0, the offset generated by the top controls should be too.
        // TODO(crbug.com/40112494): Send a offset update from the browser controls manager when the
        // height changes to ensure correct offsets (removing the need for max()).
        return Math.max(mRendererTopControlOffset, -mTopControlsHeight);
    }

    @Override
    public int getTopControlsMinHeightOffset() {
        // With CIB, the min height part of the controls never scrolls off, so it is fully shown
        // outside of height animations. The stored offset is only updated when the browser moves
        // the controls, so it can be outdated then, e.g. after a tab switch.
        if (BrowserControlsUtils.isBrowserPositioningControls()
                && !mHasTopControlsHeightAnimation) {
            return mTopControlsMinHeight;
        }
        return mRendererTopControlsMinHeightOffset;
    }

    private int getBottomContentOffset() {
        return BrowserControlsUtils.getBottomContentOffset(this);
    }

    @Override
    public int getBottomControlOffset() {
        // If the height is currently 0, the offset generated by the bottom controls should be too.
        // TODO(crbug.com/40112494): Send a offset update from the browser controls manager when the
        // height changes to ensure correct offsets (removing the need for min()).
        return Math.min(mRendererBottomControlOffset, mBottomControlsHeight);
    }

    @Override
    public int getBottomControlsMinHeightOffset() {
        // See getTopControlsMinHeightOffset().
        if (BrowserControlsUtils.isBrowserPositioningControls()
                && !mHasBottomControlsHeightAnimation) {
            return mBottomControlsMinHeight;
        }
        return mRendererBottomControlsMinHeightOffset;
    }

    @Override
    public float getTopVisibleContentOffset() {
        return getTopControlsHeight() + getTopControlOffset();
    }

    @Override
    public int getAndroidControlsVisibility() {
        return mControlContainer == null
                ? View.INVISIBLE
                : mControlContainer.getView().getVisibility();
    }

    @Override
    public int getControlsPosition() {
        return mControlsPosition;
    }

    @Override
    public boolean isVisibilityForced() {
        Tab tab = getTab();

        // If the tab gets destroyed, we should be transitioning to a state
        // where there are no tabs (in which case we show the grid tab
        // switcher) or we change to another tab (in which case we force the
        // controls to be visible for a while.)
        if (tab != null && tab.isDestroyed()) {
            return true;
        }

        @BrowserControlsState
        int constraints = TabBrowserControlsConstraintsHelper.getConstraints(tab);
        return constraints == BrowserControlsState.HIDDEN
                || constraints == BrowserControlsState.SHOWN;
    }

    @Override
    public void setControlsPosition(
            @ControlsPosition int controlsPosition,
            int newTopControlsHeight,
            int newTopControlsMinHeight,
            int newRendererTopControlsOffset,
            int newBottomControlsHeight,
            int newBottomControlsMinHeight,
            int newRendererBottomControlsOffset) {
        assert controlsPosition == ControlsPosition.TOP
                        || controlsPosition == ControlsPosition.BOTTOM
                : "Cannot change to ControlPosition.NONE after initialization";
        if (mControlsPosition == controlsPosition) return;
        try (TraceEvent _ = TraceEvent.scoped("BrowserControlsManager.setControlsPosition")) {
            final int oldBottomVisibleHeight = mBottomControlsHeight - getBottomControlOffset();
            // With CIB on web pages, the browser animates the position change, see below.
            final boolean browserAnimatesPositionChange =
                    BrowserControlsUtils.isBrowserPositioningControls()
                            && canAnimateNativeBrowserControls();
            final int oldTopControlsHeight = mTopControlsHeight;
            final int oldTopControlsMinHeight = mTopControlsMinHeight;
            final int oldTopControlOffset = getTopControlOffset();
            final int oldBottomControlsHeight = mBottomControlsHeight;
            final int oldBottomControlsMinHeight = mBottomControlsMinHeight;
            final int oldBottomControlOffset = getBottomControlOffset();

            // Only one pending update to browser controls params can be in-flight at once, so we
            // need to fully update all params before notifying that the params have changed via
            // observer methods. If we don't, a partial update will get pushed that delays the final
            // state from being recognized and prevents animations from running correctly.
            mControlsPosition = controlsPosition;
            mTopControlsHeight = newTopControlsHeight;
            mTopControlsMinHeight = newTopControlsMinHeight;
            mRendererTopContentOffset = newRendererTopControlsOffset + newTopControlsHeight;
            mBottomControlsHeight = newBottomControlsHeight;
            mBottomControlsMinHeight = newBottomControlsMinHeight;
            // If the controls position changes concurrently with a change to renderer offset(s),
            // the control container will be invisible during the subsequent layout pass. This
            // causes it to fail to draw when it returns to visible, so we force a relayout upon
            // returning to visibility via this flag.
            mForceRelayoutOnVisibilityChange =
                    newRendererTopControlsOffset != 0 || newRendererBottomControlsOffset != 0;
            if (canAnimateNativeBrowserControls()) {
                mRendererTopControlOffset = newRendererTopControlsOffset;
                mRendererBottomControlOffset = newRendererBottomControlsOffset;
            } else {
                mRendererTopControlOffset = 0;
                mRendererBottomControlOffset = 0;
            }

            if (browserAnimatesPositionChange) {
                // Stop the running animation, which also ends its height change animations.
                cancelControlsAnimator();
            } else {
                topControlsAnimationMaybeStarted(
                        oldTopControlsHeight,
                        oldTopControlsMinHeight,
                        newTopControlsHeight,
                        newTopControlsMinHeight,
                        oldTopControlOffset);
                bottomControlsAnimationMaybeStarted(
                        oldBottomControlsHeight,
                        oldBottomControlsMinHeight,
                        newBottomControlsHeight,
                        newBottomControlsMinHeight,
                        oldBottomControlOffset);
            }

            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onTopControlsHeightChanged(newTopControlsHeight, newTopControlsMinHeight);
                obs.onBottomControlsHeightChanged(
                        newBottomControlsHeight, newBottomControlsMinHeight);
            }

            if (browserAnimatesPositionChange) {
                // With CIB the renderer doesn't animate height changes and its offsets are
                // ignored, so move the controls from the initial offsets now, then animate them
                // into place from the browser. The animation also animates the renderer viewport.
                // Start the bottom controls at their old visible height, so that the layers that
                // stay at the bottom, e.g. the tab group bar, move with the toolbar when the bottom
                // controls shrink. This is negative when they shrink. Without an animation, the
                // controls stay at the new offsets.
                mRendererAnimationSentDuringUpdate = false;
                if (shouldAnimateBrowserControlsHeightChanges()) {
                    mRendererBottomControlOffset = newBottomControlsHeight - oldBottomVisibleHeight;
                    // Animate for the full duration in both directions. Scaling by how hidden the
                    // controls are, as for snaps, would depend on the heights of the other
                    // controls, e.g. a bottom controls offset well above the height of the bottom
                    // chin.
                    runBrowserDrivenShowAnimation(
                            CONTROLS_ANIMATION_DURATION_MS, /* scaleDuration= */ false);
                }
                // Only now that the animation, if any, is running: the height change animations
                // start with it, and end with it, see onControlsAnimatorEnded(). The new offsets
                // also aren't taken for their last frame, see notifyControlOffsetChanged().
                topControlsAnimationMaybeStarted(
                        oldTopControlsHeight,
                        oldTopControlsMinHeight,
                        newTopControlsHeight,
                        newTopControlsMinHeight);
                bottomControlsAnimationMaybeStarted(
                        oldBottomControlsHeight,
                        oldBottomControlsMinHeight,
                        newBottomControlsHeight,
                        newBottomControlsMinHeight);
                notifyControlOffsetChanged();
                notifyControlsPositionChanged();
                // Without an animation, snap the renderer to the controls, unless moving them
                // already did.
                if (mControlsAnimator == null && !mRendererAnimationSentDuringUpdate) {
                    startRendererControlsAnimation(
                            getTopControlsHeight() + getTopControlOffset(),
                            getBottomControlsHeight() - getBottomControlOffset(),
                            /* durationMs= */ 0);
                }
                recordBrowserOffsetsForTab();
                return;
            }

            // With BCIV, if there's an animation, updating offsets here causes incorrect animation
            // frames because the browser submits a frame with the height update before the offsets
            // in the renderer and browser are updated.
            // Without a renderer-driven animation (e.g. native pages), push offsets now. Otherwise
            // wait for renderer frames; notifying here would end the height animation on frame 0.
            if (!shouldAnimateBrowserControlsHeightChanges()
                    || !canAnimateNativeBrowserControls()) {
                notifyControlOffsetChanged();
            }
            notifyControlsPositionChanged();
            recordBrowserOffsetsForTab();
        }
    }

    @Override
    public void notifyBackgroundColor(@ColorInt int color) {
        for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
            obs.onBottomControlsBackgroundColorChanged(color);
        }
    }

    @Override
    public void addObserver(BrowserControlsStateProvider.Observer obs) {
        mControlsObservers.addObserver(obs);
    }

    @Override
    public void removeObserver(BrowserControlsStateProvider.Observer obs) {
        mControlsObservers.removeObserver(obs);
    }

    /**
     * Utility routine for updating controls container visibility.
     *
     * <p>When driven by scrolling, visibility updates are synchronized with animation via {@link
     * View#postOnAnimation} to prevent message loop stalls due to untimely invalidation. When
     * explicitly requested via `immediate` (e.g. when hiding via hiding tokens), updates are
     * applied immediately to avoid a flash of the Android view before the next animation frame.
     *
     * @param immediate Whether the update should be run immediately.
     */
    private void scheduleVisibilityUpdate(boolean immediate) {
        if (mControlContainer == null) {
            return;
        }
        final int desiredVisibility = shouldShowAndroidControls() ? View.VISIBLE : View.INVISIBLE;
        if (mControlContainer.getView().getVisibility() == desiredVisibility) {
            return;
        }
        mControlContainer.getView().removeCallbacks(mUpdateVisibilityRunnable);
        if (immediate) {
            mUpdateVisibilityRunnable.run();
        } else {
            mControlContainer.getView().postOnAnimation(mUpdateVisibilityRunnable);
        }
    }

    private void scheduleVisibilityUpdate() {
        scheduleVisibilityUpdate(/* immediate= */ false);
    }

    /**
     * Forces the Android controls to hide. While there are acquired tokens the browser controls
     * Android view will always be hidden, otherwise they will show/hide based on position.
     *
     * <p>NB: this only affects the Android controls. For controlling composited toolbar visibility,
     * implement {@link BrowserControlsVisibilityDelegate#canShowBrowserControls()}.
     */
    private int hideAndroidControls() {
        return mHidingTokenHolder.acquireToken();
    }

    @Override
    public int hideAndroidControlsAndClearOldToken(int oldToken) {
        int newToken = hideAndroidControls();
        mHidingTokenHolder.releaseToken(oldToken);
        return newToken;
    }

    @Override
    public void releaseAndroidControlsHidingToken(int token) {
        mHidingTokenHolder.releaseToken(token);
    }

    @VisibleForTesting
    public boolean hasHidingTokens() {
        return mHidingTokenHolder.hasTokens();
    }

    @EnsuresNonNullIf({"mControlContainer"})
    private boolean shouldShowAndroidControls() {
        if (mControlContainer == null) return false;
        if (mHidingTokenHolder.hasTokens()) {
            return false;
        }
        if (offsetOverridden()) return true;

        return !BrowserControlsUtils.drawControlsAsTexture(this);
    }

    /**
     * Updates the positions of the browser controls and content to the default non fullscreen
     * values.
     */
    private void setPositionsForTabToNonFullscreen() {
        Tab tab = getTab();
        if (tab == null
                || !tab.isInitialized()
                || TabBrowserControlsConstraintsHelper.getConstraints(tab)
                        != BrowserControlsState.HIDDEN) {
            setPositionsForTabInternal(
                    0,
                    0,
                    getTopControlsHeight(),
                    getTopControlsMinHeight(),
                    getBottomControlsMinHeight());
        } else {
            // Tab isn't null and the BrowserControlsState is HIDDEN. In this case, set the offsets
            // to values that will position the browser controls at the min-height.
            setPositionsForTabInternal(
                    getTopControlsMinHeight() - getTopControlsHeight(),
                    getBottomControlsHeight() - getBottomControlsMinHeight(),
                    getTopControlsMinHeight(),
                    getTopControlsMinHeight(),
                    getBottomControlsMinHeight());
        }
    }

    /**
     * Programmatically updates the browser controls offsets. Primarily used on native pages (such
     * as NTP) where compositor-driven scrolling offsets are absent.
     */
    public void setPositionsForTab(
            int topControlsOffset,
            int bottomControlsOffset,
            int topContentOffset,
            int topControlsMinHeightOffset,
            int bottomControlsMinHeightOffset) {
        setOffsetOverridden(true);
        setPositionsForTabInternal(
                topControlsOffset,
                bottomControlsOffset,
                topContentOffset,
                topControlsMinHeightOffset,
                bottomControlsMinHeightOffset);
    }

    /**
     * With CIB, the browser owns the controls position, so record it for the current tab in place
     * of the renderer offsets. TabBrowserControlsOffsetHelper ignores unchanged offsets.
     */
    private void recordBrowserOffsetsForTab() {
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
        Tab tab = getTab();
        if (tab == null || tab.isDestroyed()) return;
        TabBrowserControlsOffsetHelper.get(tab)
                .setOffsets(
                        getTopControlOffset(),
                        getContentOffset(),
                        getTopControlsMinHeightOffset(),
                        getBottomControlOffset(),
                        getBottomControlsMinHeightOffset());
    }

    /**
     * Updates the positions of the browser controls and content based on the desired position of
     * the current tab.
     *
     * @param topControlsOffset The Y offset of the top controls in px.
     * @param bottomControlsOffset The Y offset of the bottom controls in px.
     * @param topContentOffset The Y offset for the content in px.
     * @param topControlsMinHeightOffset The Y offset for the top controls min-height in px.
     * @param bottomControlsMinHeightOffset The Y offset for the bottom controls min-height in px.
     */
    private void setPositionsForTabInternal(
            int topControlsOffset,
            int bottomControlsOffset,
            int topContentOffset,
            int topControlsMinHeightOffset,
            int bottomControlsMinHeightOffset) {
        // Live renderer offsets are already bounded by the browser's control heights in
        // RenderWidgetHostViewAndroid. This path is also reached with a tab's last-known offsets
        // (e.g. when switching back to it), which may predate a change to the control heights,
        // so bound them again here: a height of 0 must yield offsets of 0.
        int rendererTopControlOffset = Math.max(topControlsOffset, -getTopControlsHeight());
        int rendererBottomControlOffset = Math.min(bottomControlsOffset, getBottomControlsHeight());

        int rendererTopContentOffset =
                Math.min(topContentOffset, rendererTopControlOffset + getTopControlsHeight());

        if (rendererTopControlOffset == mRendererTopControlOffset
                && rendererBottomControlOffset == mRendererBottomControlOffset
                && rendererTopContentOffset == mRendererTopContentOffset
                && topControlsMinHeightOffset == mRendererTopControlsMinHeightOffset
                && bottomControlsMinHeightOffset == mRendererBottomControlsMinHeightOffset
                && !(BrowserControlsUtils.isBrowserPositioningControls()
                        && haveControlsHeightsChangedSinceApplied())) {
            // The window's offsets didn't change, but the current tab's recorded offsets might be
            // stale, e.g. after returning from the tab switcher, or for a new tab.
            recordBrowserOffsetsForTab();
            return;
        }
        mAppliedTopControlsHeight = getTopControlsHeight();
        mAppliedBottomControlsHeight = getBottomControlsHeight();

        mRendererTopControlsMinHeightChanged =
                mRendererTopControlsMinHeightOffset != topControlsMinHeightOffset;
        mRendererBottomControlsMinHeightChanged =
                mRendererBottomControlsMinHeightOffset != bottomControlsMinHeightOffset;
        mRendererTopControlOffset = rendererTopControlOffset;
        mRendererBottomControlOffset = rendererBottomControlOffset;
        mRendererTopControlsMinHeightOffset = topControlsMinHeightOffset;
        mRendererBottomControlsMinHeightOffset = bottomControlsMinHeightOffset;
        mRendererTopContentOffset = rendererTopContentOffset;

        mControlsAtMinHeight.set(
                getContentOffset() == getTopControlsMinHeight()
                        && getBottomContentOffset() == getBottomControlsMinHeight());
        notifyControlOffsetChanged();
        recordBrowserOffsetsForTab();

        // With CIB, a change that is not part of an animation snaps the renderer
        // viewport to the new position too. Animations tell the renderer once when they start, in
        // startControlsAnimator(), instead of on every frame.
        if (BrowserControlsUtils.isBrowserPositioningControls() && mControlsAnimator == null) {
            startRendererControlsAnimation(
                    getTopControlsHeight() + getTopControlOffset(),
                    getBottomControlsHeight() - getBottomControlOffset(),
                    /* durationMs= */ 0);
        }
    }

    /**
     * Returns whether the heights of the controls changed since the offsets were last applied, so
     * the controls moved even if the offsets didn't.
     */
    private boolean haveControlsHeightsChangedSinceApplied() {
        return getTopControlsHeight() != mAppliedTopControlsHeight
                || getBottomControlsHeight() != mAppliedBottomControlsHeight;
    }

    private void notifyControlOffsetChanged() {
        try (TraceEvent _ =
                TraceEvent.scoped("BrowserControlsManager.notifyControlOffsetChanged")) {
            scheduleVisibilityUpdate();
            if (shouldShowAndroidControls() && mControlsPosition == ControlsPosition.TOP) {
                mControlContainer.getView().setTranslationY(getTopControlOffset());
            }

            // Explicitly tell the compositor to draw again. Should be |true| only when the android
            // views for the browser controls are visible, or when the android browser controls are
            // being moved by a browser driven animation. Browser driven animations refer to
            // situations where composited views do not exist. Note: requestNewFrame can be false,
            // and a new browser compositor frame could still be produced if other observers make
            // changes to the layer tree.
            boolean requestNewFrame = shouldShowAndroidControls() || mControlsAnimator != null;

            // With BCIV enabled, renderer scrolling will not update the control offsets of the
            // browser's compositor frame, but we still want this update to happen if the browser
            // is controlling the controls.
            for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
                obs.onControlsOffsetChanged(
                        getTopControlOffset(),
                        getTopControlsMinHeightOffset(),
                        mRendererTopControlsMinHeightChanged,
                        getBottomControlOffset(),
                        getBottomControlsMinHeightOffset(),
                        mRendererBottomControlsMinHeightChanged,
                        requestNewFrame,
                        isVisibilityForced());
            }

            // Detect the last frame of a renderer-driven height change animation. With CIB,
            // browser-driven animations end the height change animations themselves when they end,
            // see endBrowserDrivenHeightChangeAnimations(), as their frames, or other moves of the
            // controls during them, could look like the last one.
            boolean mustGuessLastFrame =
                    !BrowserControlsUtils.isBrowserPositioningControls()
                            || mControlsAnimator == null;
            boolean atTopInitialOffset = getTopControlOffset() == mTopAnimationInitialOffset;
            boolean atFinalTopMinHeightOffset =
                    mRendererTopControlsMinHeightChanged
                            && (mTopControlsMinHeight == mRendererTopControlsMinHeightOffset);
            boolean topControlsLastAnimationFrame =
                    mHasTopControlsHeightAnimation
                            && mustGuessLastFrame
                            && (atTopInitialOffset || atFinalTopMinHeightOffset);
            if (topControlsLastAnimationFrame) {
                topControlsAnimationEnded();
            }

            boolean atBottomInitialOffset =
                    getBottomControlOffset() == mBottomAnimationInitialOffset;
            boolean atFinalBottomMinHeightOffset =
                    mRendererBottomControlsMinHeightChanged
                            && (mBottomControlsMinHeight == mRendererBottomControlsMinHeightOffset);
            boolean bottomControlsLastAnimationFrame =
                    mHasBottomControlsHeightAnimation
                            && mustGuessLastFrame
                            && (atBottomInitialOffset || atFinalBottomMinHeightOffset);
            if (bottomControlsLastAnimationFrame) {
                bottomControlsAnimationEnded();
            }
        }
    }

    private void onConstraintsChanged(@BrowserControlsState int constraints) {
        if (constraints == BrowserControlsState.SHOWN) {
            // When the renderer can drive the show animation, do not call
            // setPositionsForTabToNonFullscreen, or the control offset is forced to 0 before the
            // render-driven animation kicks in. Otherwise the browser resets the offsets itself.
            // Field data for crbug.com/449011189 showed about a third of SHOWN constraint changes
            // take this fallback (e.g. the tab is a native page or not user-interactable, or the
            // renderer offsets are already zero), so it must stay.
            boolean renderDrivenShowConstraint =
                    canAnimateNativeBrowserControls() && hasNonZeroRendererOffsets();
            if (!renderDrivenShowConstraint) {
                // Cancel any in-flight hide animation to prevent it from continuing to
                // interpolate or snapping offsets to hidden after we restore them.
                cancelBrowserDrivenHideAnimation();
                setPositionsForTabToNonFullscreen();
            }

            // If controls become locked, it's possible we've previously delayed
            // actually setting visibility until a touch event is over. In this case, we
            // need to trigger an update again now, which should go through due to
            // constraints.
            scheduleVisibilityUpdate();
        }

        // From https://crbug.com/452885338, https://crbug.com/461532432: When changing
        // controls visibility when exiting fullscreen, the visibility change might not
        // honor a redraw. We do this through forcing a relayout to avoid the toolbar
        // remains hidden.
        boolean shouldForceRelayout =
                !ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()
                        || mLastConstraints == BrowserControlsState.HIDDEN;
        mLastConstraints = constraints;
        if (shouldForceRelayout
                && (constraints == BrowserControlsState.SHOWN
                        || constraints == BrowserControlsState.BOTH)
                && getAndroidControlsVisibility() != View.VISIBLE) {
            mForceRelayoutOnVisibilityChange = true;
            scheduleVisibilityUpdate();
        }
    }

    private void notifyOffsetTagsChanged(
            BrowserControlsOffsetTagsInfo oldOffsetTagsInfo,
            BrowserControlsOffsetTagsInfo offsetTagsInfo,
            @BrowserControlsState int constraints) {
        for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
            obs.onOffsetTagsInfoChanged(
                    oldOffsetTagsInfo,
                    offsetTagsInfo,
                    constraints,
                    shouldUpdateOffsetsWhenConstraintsChange(constraints));
        }
    }

    private void notifyControlsPositionChanged() {
        for (BrowserControlsStateProvider.Observer obs : mControlsObservers) {
            obs.onControlsPositionChanged(mControlsPosition);
        }
    }

    private boolean hasNonZeroRendererOffsets() {
        Tab tab = getTab();
        if (tab == null || tab.isDestroyed()) return false;
        TabBrowserControlsOffsetHelper offsetHelper = TabBrowserControlsOffsetHelper.get(tab);
        return offsetHelper.offsetInitialized()
                && (offsetHelper.topControlsOffset() != 0
                        || offsetHelper.bottomControlsOffset() != 0);
    }

    /**
     * With Controls-in-Browser, moves the tab's renderer viewport to the position of the controls,
     * or sends it the running animation for the time left. The renderer is otherwise only told
     * about changes to the position, so a renderer that missed them would keep the wrong viewport.
     */
    private void syncRendererWithControls(Tab tab) {
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
        if (tab != getTab() || tab.isNativePage()) return;
        if (mControlsAnimator != null) {
            sendControlsAnimatorToRenderer();
            return;
        }
        startRendererControlsAnimation(
                getTopControlsHeight() + getTopControlOffset(),
                getBottomControlsHeight() - getBottomControlOffset(),
                /* durationMs= */ 0);
    }

    /**
     * With Controls-in-Browser, sends the running {@link #mControlsAnimator} to the renderer for
     * the time left, e.g. if the renderer it was sent to was replaced since.
     */
    private void sendControlsAnimatorToRenderer() {
        assert mControlsAnimator != null;
        long remainingMs =
                Math.max(
                        0,
                        mControlsAnimator.getDuration() - mControlsAnimator.getCurrentPlayTime());
        startRendererControlsAnimation(
                mControlsAnimatorTargetTopVisibleHeight,
                mControlsAnimatorTargetBottomVisibleHeight,
                getRendererAnimationDurationMs(remainingMs));
    }

    private void maybeSyncOffsetsFromTab(Tab tab) {
        // With CIB, the tab's offsets were recorded by this class, so there is
        // nothing to sync, and replaying them would cancel a running animation.
        if (BrowserControlsUtils.isBrowserPositioningControls()) return;
        if (tab != getTab() || !tab.isUserInteractable()) return;
        TabBrowserControlsOffsetHelper helper = TabBrowserControlsOffsetHelper.get(tab);
        if (!helper.offsetInitialized()) return;

        onOffsetsChanged(
                helper.topControlsOffset(),
                helper.bottomControlsOffset(),
                helper.contentOffset(),
                helper.topControlsMinHeightOffset(),
                helper.bottomControlsMinHeightOffset());
    }

    /**
     * Called when offset values related with fullscreen functionality has been changed by the
     * compositor.
     *
     * @param topControlsOffsetY The Y offset of the top controls in physical pixels.
     * @param bottomControlsOffsetY The Y offset of the bottom controls in physical pixels.
     * @param contentOffsetY The Y offset of the content in physical pixels.
     * @param topControlsMinHeightOffsetY The current offset of the top controls min-height.
     * @param bottomControlsMinHeightOffsetY The current offset of the bottom controls min-height.
     */
    private void onOffsetsChanged(
            int topControlsOffsetY,
            int bottomControlsOffsetY,
            int contentOffsetY,
            int topControlsMinHeightOffsetY,
            int bottomControlsMinHeightOffsetY) {
        // Cancel any animation on the Android controls and let compositor drive the offset updates.
        resetControlsOffsetOverridden();

        Tab tab = getTab();
        assert tab != null;
        if (SadTab.isShowing(tab) || tab.isNativePage()) {
            showAndroidControls(false);
        } else {
            updateBrowserControlsOffsets(
                    false,
                    topControlsOffsetY,
                    bottomControlsOffsetY,
                    contentOffsetY,
                    topControlsMinHeightOffsetY,
                    bottomControlsMinHeightOffsetY);
        }
    }

    @Override
    public void showAndroidControls(boolean animate) {
        if (animate) {
            runBrowserDrivenShowAnimation();
        } else {
            updateBrowserControlsOffsets(
                    true,
                    0,
                    0,
                    getTopControlsHeight(),
                    getTopControlsMinHeight(),
                    getBottomControlsMinHeight());
        }
    }

    @Override
    public void restoreControlsPositions() {
        resetControlsOffsetOverridden();

        // Make sure the dominant control offsets have been set.
        Tab tab = getTab();
        TabBrowserControlsOffsetHelper offsetHelper = null;
        if (tab != null) offsetHelper = TabBrowserControlsOffsetHelper.get(tab);

        // Browser controls should always be shown on native pages and restoring offsets might cause
        // the controls to get stuck in an invalid position.
        if (offsetHelper != null
                && offsetHelper.offsetInitialized()
                && tab != null
                && !tab.isNativePage()) {
            updateBrowserControlsOffsets(
                    false,
                    offsetHelper.topControlsOffset(),
                    offsetHelper.bottomControlsOffset(),
                    offsetHelper.contentOffset(),
                    offsetHelper.topControlsMinHeightOffset(),
                    offsetHelper.bottomControlsMinHeightOffset());
        } else {
            showAndroidControls(false);
        }
        TabBrowserControlsConstraintsHelper.updateEnabledState(tab);
    }

    /** Helper method to update offsets and notify offset changes to observers if necessary. */
    private void updateBrowserControlsOffsets(
            boolean toNonFullscreen,
            int topControlsOffset,
            int bottomControlsOffset,
            int topContentOffset,
            int topControlsMinHeightOffset,
            int bottomControlsMinHeightOffset) {
        if (toNonFullscreen) {
            setPositionsForTabToNonFullscreen();
        } else {
            setPositionsForTabInternal(
                    topControlsOffset,
                    bottomControlsOffset,
                    topContentOffset,
                    topControlsMinHeightOffset,
                    bottomControlsMinHeightOffset);
        }
    }

    @Override
    public boolean offsetOverridden() {
        if (BrowserControlsUtils.isBrowserPositioningControls()) return true;
        return mOffsetOverridden;
    }

    /**
     * Sets the flat indicating if browser control offset is overridden by animation.
     *
     * @param flag Boolean flag of the new offset overridden state.
     */
    private void setOffsetOverridden(boolean flag) {
        mOffsetOverridden = flag;
    }

    /** Helper method to cancel overridden offset on Android browser controls. */
    private void resetControlsOffsetOverridden() {
        if (!offsetOverridden()) return;
        if (mControlsAnimator != null) {
            // Clear the animator before cancelling it, so the move made by its cancel listeners
            // isn't treated as an animation frame. With CIB, setPositionsForTabInternal() then
            // snaps the renderer to the new position like any other non-animated change.
            ValueAnimator animator = mControlsAnimator;
            mControlsAnimator = null;
            mBrowserDrivenHideAnimator = null;
            // The new position replaces the animation, so don't apply the snap hint waiting for it
            // to end.
            mSnapHint = null;
            animator.cancel();
        }
        setOffsetOverridden(/* flag= */ false);
    }

    private void runBrowserDrivenShowAnimation() {
        runBrowserDrivenShowAnimation(CONTROLS_ANIMATION_DURATION_MS, /* scaleDuration= */ true);
    }

    /**
     * @param durationMs Duration of the animation, or when {@code scaleDuration}, of the animation
     *     when the controls start fully hidden.
     * @param scaleDuration Whether to scale the duration by how much of the controls is hidden.
     */
    private void runBrowserDrivenShowAnimation(long durationMs, boolean scaleDuration) {
        if (mControlsAnimator != null) {
            if (mIsAnimatingToShow) return;
            mControlsAnimator.removeAllListeners();
            mControlsAnimator.cancel();
            mControlsAnimator = null;
            mBrowserDrivenHideAnimator = null;
        }

        final int startTopOffset = getTopControlOffset();
        final int startBottomOffset = getBottomControlOffset();
        if (startTopOffset == 0 && startBottomOffset == 0) {
            resetControlsOffsetOverridden();
            return;
        }

        mIsAnimatingToShow = true;
        setOffsetOverridden(true);

        final float hiddenRatio =
                Math.max(
                        startTopOffset != 0 ? getTopControlHiddenRatio() : 0.f,
                        startBottomOffset != 0 ? getBottomControlHiddenRatio() : 0.f);

        mControlsAnimator = ValueAnimator.ofFloat(1.f, 0.f);
        mControlsAnimator.setDuration(
                scaleDuration ? (long) Math.abs(hiddenRatio * durationMs) : durationMs);
        mControlsAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        mControlsAnimator = null;
                        onControlsAnimatorEnded();
                    }

                    @Override
                    public void onAnimationCancel(Animator animation) {
                        updateBrowserControlsOffsets(
                                false,
                                0,
                                0,
                                getTopControlsHeight(),
                                getTopControlsMinHeight(),
                                getBottomControlsMinHeight());
                    }
                });
        mControlsAnimator.addUpdateListener(
                (animator) -> {
                    float fraction = (float) animator.getAnimatedValue();
                    updateBrowserControlsOffsets(
                            false,
                            Math.round(fraction * startTopOffset),
                            Math.round(fraction * startBottomOffset),
                            getTopControlsHeight(),
                            getTopControlsMinHeight(),
                            getBottomControlsMinHeight());
                });
        startControlsAnimator(getTopControlsHeight(), getBottomControlsHeight());
    }

    private void runBrowserDrivenHideAnimation() {
        runBrowserDrivenHideAnimation(CONTROLS_ANIMATION_DURATION_MS);
    }

    /**
     * @param fullDurationMs Duration of the animation when the controls start fully shown. The
     *     actual duration is scaled by how much of the controls is still shown.
     */
    private void runBrowserDrivenHideAnimation(long fullDurationMs) {
        if (mControlsAnimator != null) {
            if (!mIsAnimatingToShow) return;
            cancelControlsAnimator();
        }
        mIsAnimatingToShow = false;

        boolean isNtpScrollOffEnabled =
                BottomBarConfigUtils.isNtpScrollOffEnabled(getTab(), mActivity);

        final int bottomControlHeight = getBottomControlsHeight();
        final int bottomControlOffset = getBottomControlOffset();
        final int targetBottomOffset = bottomControlHeight - getBottomControlsMinHeight();

        final int topControlHeight = getTopControlsHeight();
        final int topControlOffset = getTopControlOffset();
        final int targetTopOffset =
                isNtpScrollOffEnabled
                        ? topControlOffset
                        : getTopControlsMinHeight() - topControlHeight;

        final int startContentOffset =
                isNtpScrollOffEnabled ? getTopControlsHeight() : getContentOffset();
        final int targetContentOffset =
                isNtpScrollOffEnabled ? getTopControlsHeight() : getTopControlsMinHeight();

        if (topControlOffset == targetTopOffset
                && bottomControlOffset == targetBottomOffset
                && startContentOffset == targetContentOffset) {
            return;
        }

        setOffsetOverridden(true);

        final float remaining =
                isNtpScrollOffEnabled
                        ? 1.f - getBottomControlHiddenRatio()
                        : Math.max(
                                topControlOffset != targetTopOffset
                                        ? 1.f - getTopControlHiddenRatio()
                                        : 0.f,
                                bottomControlOffset != targetBottomOffset
                                        ? 1.f - getBottomControlHiddenRatio()
                                        : 0.f);

        mControlsAnimator = ValueAnimator.ofFloat(0.f, 1.f);
        mBrowserDrivenHideAnimator = mControlsAnimator;
        mControlsAnimator.setDuration((long) Math.abs(remaining * fullDurationMs));
        mControlsAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        mControlsAnimator = null;
                        mBrowserDrivenHideAnimator = null;
                        onControlsAnimatorEnded();
                    }

                    @Override
                    public void onAnimationCancel(Animator animation) {
                        updateBrowserControlsOffsets(
                                false,
                                targetTopOffset,
                                targetBottomOffset,
                                targetContentOffset,
                                getTopControlsMinHeight(),
                                getBottomControlsMinHeight());
                    }
                });
        mControlsAnimator.addUpdateListener(
                (animator) -> {
                    float fraction = (float) animator.getAnimatedValue();
                    int currentTopOffset =
                            (int) interpolate(fraction, topControlOffset, targetTopOffset);
                    int currentBottomOffset =
                            (int) interpolate(fraction, bottomControlOffset, targetBottomOffset);
                    int currentContentOffset =
                            (int) interpolate(fraction, startContentOffset, targetContentOffset);

                    updateBrowserControlsOffsets(
                            false,
                            currentTopOffset,
                            currentBottomOffset,
                            currentContentOffset,
                            getTopControlsMinHeight(),
                            getBottomControlsMinHeight());
                });
        startControlsAnimator(
                topControlHeight + targetTopOffset, bottomControlHeight - targetBottomOffset);
    }

    private void cancelBrowserDrivenHideAnimation() {
        if (mControlsAnimator != null && mControlsAnimator == mBrowserDrivenHideAnimator) {
            // Cancel the in-flight hide animation without notifying listeners so
            // onAnimationCancel does not snap the offsets back to the hidden target.
            mControlsAnimator.removeAllListeners();
            mControlsAnimator.cancel();
            mControlsAnimator = null;
            mBrowserDrivenHideAnimator = null;
            setOffsetOverridden(/* flag= */ false);
        }
    }

    /**
     * Hides the Android browser controls view.
     *
     * @param animate Whether a slide-out animation should be run.
     */
    @Override
    public void hideAndroidControls(boolean animate) {
        // Do not hide controls if they are persistently locked in the SHOWN state.
        if (assumeNonNull(mBrowserVisibilityDelegate.get()) == BrowserControlsState.SHOWN) {
            return;
        }
        hideAndroidControlsInternal(animate);
    }

    private void hideAndroidControlsInternal(boolean animate) {
        if (animate) {
            runBrowserDrivenHideAnimation();
        } else {
            updateBrowserControlsOffsets(
                    false,
                    getTopControlsMinHeight() - getTopControlsHeight(),
                    getBottomControlsHeight() - getBottomControlsMinHeight(),
                    getTopControlsMinHeight(),
                    getTopControlsMinHeight(),
                    getBottomControlsMinHeight());
        }
    }

    private void runBrowserDrivenTopControlsHeightChangeAnimation(
            int oldTopControlsHeight, int oldTopControlsMinHeight) {
        runBrowserDrivenControlsAnimation(
                oldTopControlsHeight,
                oldTopControlsMinHeight,
                getBottomControlsHeight(),
                getBottomControlsMinHeight());
    }

    private void runBrowserDrivenBottomControlsHeightChangeAnimation(
            int oldBottomControlsHeight, int oldBottomControlsMinHeight) {
        runBrowserDrivenControlsAnimation(
                getTopControlsHeight(),
                getTopControlsMinHeight(),
                oldBottomControlsHeight,
                oldBottomControlsMinHeight);
    }

    /**
     * With CIB, returns whether the controls should be hidden after their heights change, like
     * BrowserControlsOffsetManager decides without CIB: hidden if they are constrained hidden, or
     * where the running animation was taking them, or otherwise unless they were fully shown.
     *
     * @param oldTopControlsHeight The top controls height before the change.
     * @param oldBottomControlsHeight The bottom controls height before the change.
     */
    private boolean shouldHideControlsOnHeightChange(
            int oldTopControlsHeight, int oldBottomControlsHeight) {
        if (TabBrowserControlsConstraintsHelper.getConstraints(getTab())
                == BrowserControlsState.HIDDEN) {
            return true;
        }
        if (mControlsAnimator != null) return !mIsAnimatingToShow;
        // Whether the controls were fully shown before the change. This uses the old heights, as
        // getTopControlOffset() and getBottomControlOffset() clamp the offsets to the new ones,
        // which would e.g. make hidden controls that shrink to a height of 0 look fully shown.
        boolean wereFullyShown =
                Math.max(mRendererTopControlOffset, -oldTopControlsHeight) == 0
                        && Math.min(mRendererBottomControlOffset, oldBottomControlsHeight) == 0;
        return !wereFullyShown;
    }

    /**
     * With CIB, moves the controls to their new heights without animation, and the renderer with
     * them.
     *
     * @param hidden Whether to move the controls to their min-heights rather than fully shown.
     */
    private void snapControlsToNewHeights(boolean hidden) {
        // Stop the running animation, so that it doesn't move the controls based on the old
        // heights, and so that setPositionsForTabInternal() snaps the renderer. The snap hint
        // waiting for it to end is dropped, as the controls move to the new heights instead.
        cancelControlsAnimator();
        mSnapHint = null;
        setOffsetOverridden(true);
        if (hidden) {
            // On the NTP with scroll off, only the bottom controls hide and the top controls stay
            // fully shown, as in runBrowserDrivenHideAnimation().
            boolean keepTopControlsShown =
                    BottomBarConfigUtils.isNtpScrollOffEnabled(getTab(), mActivity);
            updateBrowserControlsOffsets(
                    false,
                    keepTopControlsShown ? 0 : getTopControlsMinHeight() - getTopControlsHeight(),
                    getBottomControlsHeight() - getBottomControlsMinHeight(),
                    keepTopControlsShown ? getTopControlsHeight() : getTopControlsMinHeight(),
                    getTopControlsMinHeight(),
                    getBottomControlsMinHeight());
        } else {
            updateBrowserControlsOffsets(
                    false,
                    0,
                    0,
                    getTopControlsHeight(),
                    getTopControlsMinHeight(),
                    getBottomControlsMinHeight());
        }
    }

    private void runBrowserDrivenControlsAnimation(
            int oldTopControlsHeight,
            int oldTopControlsMinHeight,
            int oldBottomControlsHeight,
            int oldBottomControlsMinHeight) {
        if (BrowserControlsUtils.isBrowserPositioningControls()) {
            // With CIB the controls can be hidden or animating on web pages when the heights
            // change. Height change animations are only implemented for fully shown controls, so
            // move hidden controls to the new heights without animation.
            if (shouldHideControlsOnHeightChange(oldTopControlsHeight, oldBottomControlsHeight)) {
                snapControlsToNewHeights(/* hidden= */ true);
                return;
            }
            // Replace a running animation, e.g. a show, with the height change animation.
            cancelControlsAnimator();
        }
        if (mControlsAnimator != null) return;
        assert BrowserControlsUtils.isBrowserPositioningControls()
                        || getContentOffset() == oldTopControlsHeight
                : "Height change animations are implemented for fully shown controls only!";

        setOffsetOverridden(true);
        // Height change animations end with the controls fully shown.
        mIsAnimatingToShow = true;

        final int newTopControlsHeight = getTopControlsHeight();
        final int newTopControlsMinHeight = getTopControlsMinHeight();
        final int newBottomControlsHeight = getBottomControlsHeight();
        final int newBottomControlsMinHeight = getBottomControlsMinHeight();

        final boolean isBrowserPositioningControls =
                BrowserControlsUtils.isBrowserPositioningControls();
        mControlsAnimator = ValueAnimator.ofFloat(0.f, 1.f);
        mControlsAnimator.addUpdateListener(
                (animator) -> {
                    final float topValue = (float) animator.getAnimatedValue();
                    final float topControlsMinHeightOffset =
                            interpolate(topValue, oldTopControlsMinHeight, newTopControlsMinHeight);
                    final float topContentOffset =
                            interpolate(topValue, oldTopControlsHeight, newTopControlsHeight);
                    final float topControlsOffset = topContentOffset - newTopControlsHeight;

                    final float bottomControlsMinHeightOffset;
                    final float bottomControlsOffset;
                    if (isBrowserPositioningControls) {
                        // The bottom controls offset is how much of them is hidden, so derive it
                        // from their visible height, like the top content offset above.
                        bottomControlsMinHeightOffset =
                                interpolate(
                                        topValue,
                                        oldBottomControlsMinHeight,
                                        newBottomControlsMinHeight);
                        final float bottomContentOffset =
                                interpolate(
                                        topValue, oldBottomControlsHeight, newBottomControlsHeight);
                        bottomControlsOffset = newBottomControlsHeight - bottomContentOffset;
                    } else {
                        // Bottom controls offsets need to change in the opposite direction, so use
                        // the same calculations but with animation progress going from 1 to 0
                        // instead of 0 to 1.
                        final float bottomValue = 1.f - topValue;
                        bottomControlsMinHeightOffset =
                                interpolate(
                                        bottomValue,
                                        oldBottomControlsMinHeight,
                                        newBottomControlsMinHeight);
                        bottomControlsOffset =
                                interpolate(
                                        bottomValue,
                                        oldBottomControlsHeight,
                                        newBottomControlsHeight);
                    }

                    updateBrowserControlsOffsets(
                            false,
                            (int) topControlsOffset,
                            (int) bottomControlsOffset,
                            (int) topContentOffset,
                            (int) topControlsMinHeightOffset,
                            (int) bottomControlsMinHeightOffset);
                });
        mControlsAnimator.setDuration(CONTROLS_ANIMATION_DURATION_MS);
        mControlsAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        updateBrowserControlsOffsets(
                                false,
                                0,
                                0,
                                getTopControlsHeight(),
                                getTopControlsMinHeight(),
                                getBottomControlsMinHeight());
                        mControlsAnimator = null;
                        endBrowserDrivenHeightChangeAnimations();
                        onControlsAnimatorEnded();
                    }
                });
        if (isBrowserPositioningControls) {
            // Starting the animator runs its first frame right away, so notify that the height
            // change animations started first. The callers do it after the animation otherwise.
            if (oldTopControlsHeight != newTopControlsHeight
                    || oldTopControlsMinHeight != newTopControlsMinHeight) {
                topControlsAnimationMaybeStarted(
                        oldTopControlsHeight,
                        oldTopControlsMinHeight,
                        newTopControlsHeight,
                        newTopControlsMinHeight);
            }
            if (oldBottomControlsHeight != newBottomControlsHeight
                    || oldBottomControlsMinHeight != newBottomControlsMinHeight) {
                bottomControlsAnimationMaybeStarted(
                        oldBottomControlsHeight,
                        oldBottomControlsMinHeight,
                        newBottomControlsHeight,
                        newBottomControlsMinHeight);
            }
        }
        startControlsAnimator(newTopControlsHeight, newBottomControlsHeight);
    }

    /**
     * Starts {@link #mControlsAnimator}. With CIB, also starts the same animation of the viewport
     * in the renderer: the renderer animates to the same visible heights with the same duration and
     * easing curve as the Android controls, so they move together.
     *
     * @param targetTopVisibleHeight Top controls visible height at the end of the animation.
     * @param targetBottomVisibleHeight Bottom controls visible height at the end of the animation.
     */
    private void startControlsAnimator(int targetTopVisibleHeight, int targetBottomVisibleHeight) {
        assert mControlsAnimator != null;
        if (BrowserControlsUtils.isBrowserPositioningControls()) {
            mControlsAnimatorTargetTopVisibleHeight = targetTopVisibleHeight;
            mControlsAnimatorTargetBottomVisibleHeight = targetBottomVisibleHeight;
            mControlsAnimator.setInterpolator(CIB_ANIMATION_INTERPOLATOR);
            startRendererControlsAnimation(
                    targetTopVisibleHeight,
                    targetBottomVisibleHeight,
                    getRendererAnimationDurationMs(mControlsAnimator.getDuration()));
        }
        mControlsAnimator.start();
    }

    /**
     * Returns the duration of the renderer's animation that matches an Android controls animation
     * of {@code durationMs}. When animations are disabled, e.g. with "Remove animations", Android
     * animators end right away even though their duration isn't 0, so the renderer must jump too.
     */
    private static long getRendererAnimationDurationMs(long durationMs) {
        return ValueAnimator.areAnimatorsEnabled() ? durationMs : 0;
    }

    /**
     * With CIB, tells the renderer to animate its viewport to the given browser controls visible
     * heights, using the same easing curve as the Android controls.
     */
    private void startRendererControlsAnimation(
            int targetTopVisibleHeight, int targetBottomVisibleHeight, long durationMs) {
        Tab tab = getTab();
        if (tab == null || tab.isNativePage()) return;
        mRendererAnimationSentDuringUpdate = true;
        TabBrowserControlsConstraintsHelper.startBrowserControlsAnimation(
                tab,
                targetTopVisibleHeight,
                targetBottomVisibleHeight,
                durationMs,
                CIB_ANIMATION_CURVE_X1,
                CIB_ANIMATION_CURVE_Y1,
                CIB_ANIMATION_CURVE_X2,
                CIB_ANIMATION_CURVE_Y2);
    }

    private static float interpolate(float progress, float oldValue, float newValue) {
        return oldValue + progress * (newValue - oldValue);
    }

    /** Top controls are fully shown; the renderer last reported no scroll offset for them. */
    private boolean areTopControlsFullyShown() {
        return mRendererTopControlOffset == 0;
    }

    /** An instant height change can be applied directly when the controls are fully shown. */
    private boolean canSnapToNewHeight() {
        return ChromeFeatureList.sBrowserControlsSnapOnHeightChange.isEnabled()
                && areTopControlsFullyShown();
    }

    private boolean canAnimateNativeBrowserControls() {
        final Tab tab = getTab();
        return tab != null && tab.isUserInteractable() && !tab.isNativePage();
    }

    /**
     * Returns whether the browser animates browser controls height changes itself, instead of the
     * renderer. With Controls-in-Browser the renderer doesn't animate height changes and its
     * offsets are ignored, so the browser animates them for web pages too.
     */
    private boolean browserAnimatesHeightChanges() {
        return !canAnimateNativeBrowserControls()
                || BrowserControlsUtils.isBrowserPositioningControls();
    }

    private void updateOffsetTagDefinitions(BrowserControlsOffsetTagDefinitions newDefinitions) {
        mOffsetTagDefinitions = newDefinitions;

        Tab tab = getTab();
        WebContents webContents = tab != null ? tab.getWebContents() : null;
        if (webContents != null) {
            webContents.updateOffsetTagDefinitions(mOffsetTagDefinitions);
        }
    }

    private void updateTopControlsOffsetTagConstraints(
            int oldHeight, int oldMinHeight, int newHeight, int newMinHeight) {
        // These constraints allow the top controls to move within the new scrollable range.
        int minY = -(newHeight - newMinHeight);
        int maxY = 0;

        // Sometimes, the constraints need to be adjusted to allow for a wider range of movement
        // during an animation. This is because all offsets during an animation are applied with
        // respect to the new height, and the controls could be animating from a position that is
        // outside of the new scrollable range.
        if (mHasTopControlsHeightAnimation) {
            // If the controls are shrinking in height while they are fully visible, the offsets
            // will be greater than 0 throughout the animation.
            if (oldHeight > newHeight) {
                maxY = oldHeight - newHeight;
            }

            // If the controls are growing in min height while they are fully hidden, the offsets
            // will be smaller than lower end of the scrollable range throughout the animation.
            if (newMinHeight > oldMinHeight) {
                minY -= newMinHeight - oldMinHeight;
            }
        }

        // With CIB the browser moves the top controls, so they don't need OffsetTag constraints.
        // The content OffsetTag is still registered, so its constraints are still updated.
        OffsetTagConstraints newTopConstraints =
                BrowserControlsUtils.isBrowserPositioningControls()
                        ? null
                        : new OffsetTagConstraints(
                                0, 0, minY - getTopControlsHairlineHeight(), maxY);
        OffsetTagConstraints newContentConstraints = new OffsetTagConstraints(0, 0, minY, maxY);
        BrowserControlsOffsetTagConstraints constraints =
                new BrowserControlsOffsetTagConstraints(
                        newTopConstraints,
                        newContentConstraints,
                        mOffsetTagDefinitions.getConstraints().getBottomControlsConstraints());
        constraints.assertAndFixConstraints("BrowserControlsManager updating top constraints ");
        updateOffsetTagDefinitions(
                new BrowserControlsOffsetTagDefinitions(
                        mOffsetTagDefinitions.getTags(), constraints));
    }

    private void updateBottomControlsOffsetTagConstraints(
            int oldHeight, int oldMinHeight, int newHeight, int newMinHeight) {
        if (BrowserControlsUtils.isBrowserPositioningControls()) {
            return;
        }

        int minY = 0;
        int maxY = newHeight - newMinHeight;

        // crbug.com/406429149: unlike other browser controls, the height for the custom tabs bottom
        // controls is inclusive of the shadow's height, so newHeight can be negative.
        maxY = Math.max(0, maxY);

        // See comment in updateTopControlsOffsetTagConstraints(), the logic is similar.
        if (mHasBottomControlsHeightAnimation) {
            if (oldHeight > newHeight) {
                minY = -(oldHeight - newHeight);
            }

            if (newMinHeight > oldMinHeight) {
                maxY += newMinHeight - oldMinHeight;
            }
        }

        OffsetTagConstraints newBottomConstraints =
                new OffsetTagConstraints(0, 0, minY, maxY + mBottomControlsAdditionalHeight);
        BrowserControlsOffsetTagConstraints constraints =
                new BrowserControlsOffsetTagConstraints(
                        mOffsetTagDefinitions.getConstraints().getTopControlsConstraints(),
                        mOffsetTagDefinitions.getConstraints().getContentConstraints(),
                        newBottomConstraints);
        constraints.assertAndFixConstraints("BrowserControlsManager updating bottom constraints ");
        updateOffsetTagDefinitions(
                new BrowserControlsOffsetTagDefinitions(
                        mOffsetTagDefinitions.getTags(), constraints));
    }

    /** Destroys the BrowserControlsManager */
    public void destroy() {
        mTab = null;
        mHtmlApiHandler.destroy();
        if (mActiveTabObserver != null) mActiveTabObserver.destroy();
        mBrowserVisibilityDelegate.destroy();
        if (mTabControlsObserver != null) mTabControlsObserver.destroy();
    }

    @NullUnmarked
    public TabModelSelectorTabObserver getTabControlsObserverForTesting() {
        return mTabControlsObserver;
    }

    @NullUnmarked
    ValueAnimator getControlsAnimatorForTesting() {
        return mControlsAnimator;
    }

    @NullUnmarked
    ValueAnimator getBrowserDrivenHideAnimatorForTesting() {
        return mBrowserDrivenHideAnimator;
    }

    int getControlsAnimationDurationMsForTesting() {
        return CONTROLS_ANIMATION_DURATION_MS;
    }
}
