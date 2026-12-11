// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.os.Build.VERSION;
import android.os.Build.VERSION_CODES;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BottomOverscrollHandler;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProviderSupplier;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.gesturenav.HistoryNavigationCoordinator;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.tab.TabWebContentsUserData;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.third_party.android.swiperefresh.SwipeRefreshLayout;
import org.chromium.ui.OverscrollAction;
import org.chromium.ui.OverscrollActivationStatus;
import org.chromium.ui.OverscrollRefreshHandler;
import org.chromium.ui.OverscrollStartResult;
import org.chromium.ui.base.BackGestureEventSwipeEdge;
import org.chromium.ui.base.WindowAndroid;

/**
 * An overscroll handler implemented in terms a modified version of the Android compat library's
 * SwipeRefreshLayout effect.
 */
@NullMarked
public class SwipeRefreshHandler extends TabWebContentsUserData
        implements OverscrollRefreshHandler {

    /** Creates a {@link SwipeRefreshLayout} given a {@link Context}. */
    public interface SwipeRefreshLayoutCreator {
        /**
         * Returns a {@link SwipeRefreshLayout} given a {@link Context}.
         *
         * @param context The {@link Context} to use.
         * @return A {@link SwipeRefreshLayout} for the context.
         */
        SwipeRefreshLayout create(Context context);
    }

    private static final SwipeRefreshLayoutCreator DEFAULT_SWIPE_REFRESH_LAYOUT_CREATOR =
            SwipeRefreshLayout::new;

    private static final Class<SwipeRefreshHandler> USER_DATA_KEY = SwipeRefreshHandler.class;

    // Synthetic delay between the {@link #didStopRefreshing()} signal and the
    // call to stop the refresh animation.
    private static final int STOP_REFRESH_ANIMATION_DELAY_MS = 500;

    // Max allowed duration of the refresh animation after a refresh signal,
    // guarding against cases where the page reload fails or takes too long.
    private static final int MAX_REFRESH_ANIMATION_DURATION_MS = 7500;

    private @OverscrollAction int mSwipeType;

    // Creates new values for mSwipeRefreshLayout when mSwipeRefreshLayout needs to be non-null.
    // We allow this to be customized (instead of mSwipeRefreshLayout = new SwipeRefreshLayout()
    // directly) so that we can pass in mock values for tests.
    private final SwipeRefreshLayoutCreator mSwipeRefreshLayoutCreator;

    // The modified AppCompat version of the refresh effect, handling all core
    // logic, rendering and animation.
    private @Nullable SwipeRefreshLayout mSwipeRefreshLayout;

    // The Tab where the swipe occurs.
    private final Tab mTab;

    private final TabObserver mTabObserver;

    // Async runnable for ending the refresh animation after the page first
    // loads a frame. This is used to provide a reasonable minimum animation time.
    private @Nullable Runnable mStopRefreshingRunnable;

    // Handles removing the layout from the view hierarchy.  This is posted to ensure it does not
    // conflict with pending Android draws.
    private @Nullable Runnable mDetachRefreshLayoutRunnable;

    // Accessibility utterance used to indicate refresh activation.
    private @Nullable String mAccessibilityRefreshString;

    // Handles overscroll history navigation. Gesture events from native layer are forwarded
    // to this object. Remains null while navigation feature is disabled due to feature flag,
    // system settings (Q and forward), etc.
    private @Nullable HistoryNavigationCoordinator mNavigationCoordinator;

    // Handles overscroll PULL_FROM_BOTTOM_EDGE. This is used to track the browser controls
    // state.
    private @Nullable BottomOverscrollHandler mBottomOverscrollHandler;

    private @Nullable SideUiStateProvider mSideUiStateProvider;
    private int mLeftSideUiWidth;
    private int mRightSideUiWidth;

    private final SideUiObserver mSideUiObserver =
            new SideUiObserver() {
                @Override
                public void onSideUiSpecsChangeStarted(
                        SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
                    updateSideUiWidths(
                            sideUiSpecs.getReservedWidth(AnchorSide.LEFT),
                            sideUiSpecs.getReservedWidth(AnchorSide.RIGHT));
                }

                @Override
                public void onSideUiSpecsChangeCompleted(
                        SideUiSpecs sideUiSpecs, UiUpdateRequest request) {}
            };

    /**
     * Returns a {@link SwipeRefreshHandler} for the given {@link Tab} creating a new one if needed.
     */
    public static SwipeRefreshHandler from(Tab tab) {
        return SwipeRefreshHandler.from(tab, DEFAULT_SWIPE_REFRESH_LAYOUT_CREATOR);
    }

    @VisibleForTesting
    static SwipeRefreshHandler from(Tab tab, SwipeRefreshLayoutCreator swipeRefreshLayoutCreator) {
        assert !tab.isDestroyed();
        SwipeRefreshHandler handler = get(tab);
        if (handler == null) {
            handler =
                    attachToTab(
                            USER_DATA_KEY, new SwipeRefreshHandler(tab, swipeRefreshLayoutCreator));
        }
        return handler;
    }

    /** Returns a {@link SwipeRefreshHandler} for the given {@link Tab} if it exists. */
    public static @Nullable SwipeRefreshHandler get(Tab tab) {
        if (tab.isDestroyed()) return null;
        return tab.getUserDataHost().getUserData(USER_DATA_KEY);
    }

    /**
     * Simple constructor to use when creating an OverscrollRefresh instance from code.
     *
     * @param tab The Tab where the swipe occurs.
     * @param swipeRefreshLayoutCreator Creates {@link SwipeRefreshLayout}.
     */
    private SwipeRefreshHandler(Tab tab, SwipeRefreshLayoutCreator swipeRefreshLayoutCreator) {
        super(tab);
        mTab = tab;
        mTabObserver =
                new TabObserver() {
                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) {
                            removeSideUiStateObserver();
                            if (mSwipeRefreshLayout != null) {
                                cancelStopRefreshingRunnable();
                                detachSwipeRefreshLayoutIfNecessary();
                                mSwipeRefreshLayout.setOnRefreshListener(null);
                                mSwipeRefreshLayout.setOnResetListener(null);
                                mSwipeRefreshLayout = null;
                            }
                        }
                    }
                };
        mTab.addObserver(mTabObserver);
        mSwipeRefreshLayoutCreator = swipeRefreshLayoutCreator;
    }

    private void removeSideUiStateObserver() {
        if (mSideUiStateProvider == null) return;
        mSideUiStateProvider.removeObserver(mSideUiObserver);
        mSideUiStateProvider = null;
    }

    private void initSwipeRefreshLayout(final Context context) {
        mSwipeRefreshLayout = mSwipeRefreshLayoutCreator.create(context);
        mSwipeRefreshLayout.setLayoutParams(
                new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        mSwipeRefreshLayout.setHorizontalOffsets(mLeftSideUiWidth, mRightSideUiWidth);
        final boolean incognitoBranded = mTab.isIncognitoBranded();
        final @ColorInt int backgroundColor =
                incognitoBranded
                        ? context.getColor(R.color.incognito_swipe_refresh_layout_bg)
                        : SemanticColorUtils.getColorSurfaceContainer(context);
        mSwipeRefreshLayout.setProgressBackgroundColorSchemeColor(backgroundColor);
        final @ColorInt int iconColor =
                incognitoBranded
                        ? context.getColor(R.color.default_icon_color_blue_light)
                        : SemanticColorUtils.getDefaultIconColorAccent1(context);
        mSwipeRefreshLayout.setColorSchemeColors(iconColor);
        if (mTab.getContentView() != null) mSwipeRefreshLayout.setEnabled(true);
        mSwipeRefreshLayout.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);

        mSwipeRefreshLayout.setOnRefreshListener(
                () -> {
                    assumeNonNull(mSwipeRefreshLayout);
                    cancelStopRefreshingRunnable();
                    // Posted via the UI thread Handler (rather than PostTask) so that
                    // cancelStopRefreshingRunnable() can actually remove the pending task
                    // via Handler.removeCallbacks; otherwise the delayed runnable lingers
                    // in the MessageQueue and retains this handler (and its container
                    // Activity) until it fires.
                    ThreadUtils.getUiThreadHandler()
                            .postDelayed(
                                    getStopRefreshingRunnable(), MAX_REFRESH_ANIMATION_DURATION_MS);
                    if (mAccessibilityRefreshString == null) {
                        int resId = R.string.accessibility_swipe_refresh;
                        mAccessibilityRefreshString = context.getString(resId);
                    }
                    mSwipeRefreshLayout.setContentDescription(mAccessibilityRefreshString);
                    if (VERSION.SDK_INT >= VERSION_CODES.R) {
                        mSwipeRefreshLayout.performHapticFeedback(HapticFeedbackConstants.CONFIRM);
                    }
                    mTab.reload();
                    RecordUserAction.record("MobilePullGestureReload");
                });
        mSwipeRefreshLayout.setOnResetListener(
                () -> {
                    if (mDetachRefreshLayoutRunnable != null) return;
                    mDetachRefreshLayoutRunnable =
                            () -> {
                                mDetachRefreshLayoutRunnable = null;
                                detachSwipeRefreshLayoutIfNecessary();
                            };
                    // Posted via the UI thread Handler (rather than PostTask) so that
                    // cancelDetachLayoutRunnable() can actually remove the pending task.
                    ThreadUtils.getUiThreadHandler().post(mDetachRefreshLayoutRunnable);
                });
    }

    @SuppressLint("NewApi")
    @Override
    public void initWebContents(WebContents webContents) {
        webContents.setOverscrollRefreshHandler(this);
        setEnabled(true);
    }

    @SuppressLint("NewApi")
    @Override
    public void cleanupWebContents(WebContents webContents) {
        webContents.setOverscrollRefreshHandler(null);
        detachSwipeRefreshLayoutIfNecessary();
        // Null out mNavigationCoordinator before setEnabled(false) so that reset()
        // does not reach NavigationHandler: by this point TabImpl.initWebContents()
        // has already swapped TabAndroid's WebContents, so a forwarded cancel would
        // reach the new WebContents' animation manager, which never received
        // OnGestureStarted(). See crbug.com/530682179.
        mNavigationCoordinator = null;
        mBottomOverscrollHandler = null;
        removeSideUiStateObserver();
        updateSideUiWidths(0, 0);
        setEnabled(false);
    }

    @Override
    public void destroyInternal() {
        removeSideUiStateObserver();
        // Cancel any pending posted runnables so they do not linger in the UI thread
        // MessageQueue and retain this handler (and its Activity) after the tab is gone.
        cancelStopRefreshingRunnable();
        cancelDetachLayoutRunnable();
        if (mSwipeRefreshLayout != null) {
            mSwipeRefreshLayout.setOnRefreshListener(null);
            mSwipeRefreshLayout.setOnResetListener(null);
        }
    }

    /**
     * Notify the SwipeRefreshLayout that a refresh action has completed. Defer the notification by
     * a reasonable minimum to ensure sufficient visiblity of the animation.
     */
    public void didStopRefreshing() {
        if (mSwipeRefreshLayout == null || !mSwipeRefreshLayout.isRefreshing()) return;
        cancelStopRefreshingRunnable();
        // Use a handler rather than PostTask because we need to be able to cancel it.
        ThreadUtils.getUiThreadHandler()
                .postDelayed(getStopRefreshingRunnable(), STOP_REFRESH_ANIMATION_DELAY_MS);
    }

    @Override
    public @OverscrollStartResult int start(
            @OverscrollAction int type, @BackGestureEventSwipeEdge int initiatingEdge) {
        mSwipeType = type;
        if (type == OverscrollAction.PULL_TO_REFRESH) {
            @ControlsPosition Integer suppressedPosition = getSuppressedControlsPosition();
            if (suppressedPosition != null) {
                mSwipeType = OverscrollAction.NONE;
                if (suppressedPosition == ControlsPosition.BOTTOM) {
                    TabBrowserControlsConstraintsHelper.update(
                            mTab, BrowserControlsState.SHOWN, /* animate= */ true);
                }
                return OverscrollStartResult.SUPPRESSED;
            }
            if (mSwipeRefreshLayout == null) initSwipeRefreshLayout(mTab.getContext());
            assumeNonNull(mSwipeRefreshLayout);
            attachSwipeRefreshLayoutIfNecessary();
            return mSwipeRefreshLayout.start()
                    ? OverscrollStartResult.CONSUMED
                    : OverscrollStartResult.NOT_HANDLED;
        } else if (type == OverscrollAction.HISTORY_NAVIGATION) {
            if (mNavigationCoordinator != null) {
                mNavigationCoordinator.startGesture();
                // Note: triggerUi returns true as long as the handler is in a valid state, i.e.
                // even if the navigation direction doesn't have further history entries.
                boolean navigable = mNavigationCoordinator.triggerUi(initiatingEdge);
                return navigable
                        ? OverscrollStartResult.CONSUMED
                        : OverscrollStartResult.NOT_HANDLED;
            }
        } else if (type == OverscrollAction.PULL_FROM_BOTTOM_EDGE) {
            if (mBottomOverscrollHandler != null) {
                return mBottomOverscrollHandler.start()
                        ? OverscrollStartResult.CONSUMED
                        : OverscrollStartResult.NOT_HANDLED;
            }
        }

        mSwipeType = OverscrollAction.NONE;
        return OverscrollStartResult.NOT_HANDLED;
    }

    /**
     * Returns the {@link ControlsPosition} if pull-to-refresh should be suppressed so the first
     * downward pull reveals the Omnibox instead of reloading, or {@code null} otherwise.
     *
     * <p>Stays in sync with {@link
     * TabStateBrowserControlsVisibilityDelegate#canKeepOmniboxHiddenInTab(Tab)} so non-eligible
     * tabs keep single-step pull-to-refresh. For top controls, relies on {@code
     * BrowserControlsScrollSnapAnimation} emitting overscroll before the controls finish revealing
     * so native {@code OverscrollRefresh} suppresses pull-to-refresh and passive glow for the rest
     * of the first pull. For bottom controls, downward overscroll does not scroll the toolbar back
     * into view on its own, so {@link #start} triggers an unlocked reveal animation when this
     * returns {@link ControlsPosition#BOTTOM}.
     */
    private @Nullable @ControlsPosition Integer getSuppressedControlsPosition() {
        if (!BrowserControlsUtils.shouldSuppressPullToRefreshOnOmniboxReveal()) return null;
        if (!TabStateBrowserControlsVisibilityDelegate.canKeepOmniboxHiddenInTab(mTab)) {
            return null;
        }
        // Not cached: the provider belongs to the activity, and the tab can change windows.
        BrowserControlsStateProvider provider =
                BrowserControlsStateProviderSupplier.getValueOrNullFrom(mTab.getWindowAndroid());
        if (provider == null) return null;
        // Fullscreen video forces HIDDEN so the Omnibox cannot scroll into view; keep single-step
        // pull-to-refresh available.
        if (TabBrowserControlsConstraintsHelper.getConstraints(mTab)
                == BrowserControlsState.HIDDEN) {
            return null;
        }
        @ControlsPosition int controlsPosition = provider.getControlsPosition();
        if (controlsPosition == ControlsPosition.TOP) {
            // Top controls that cannot scroll (e.g. locked on large tablets where minHeight ==
            // height, or zero height) can briefly report a negative offset before the renderer
            // syncs.
            if (provider.getTopControlsHeight() <= provider.getTopControlsMinHeight()) return null;
            // Only a negative offset means part of the toolbar is scrolled off; a height animation
            // can produce a positive offset, whereas hidden ratio uses abs().
            return provider.getTopControlOffset() < 0 ? controlsPosition : null;
        }
        if (controlsPosition == ControlsPosition.BOTTOM) {
            // Bottom controls that cannot scroll (e.g. pinned by Read Aloud where minHeight ==
            // height, or zero height) can briefly report a positive offset before the renderer
            // syncs.
            if (provider.getBottomControlsHeight() <= provider.getBottomControlsMinHeight()) {
                return null;
            }
            // Only a positive offset means part of the toolbar is scrolled off; a height-shrink
            // animation can produce a negative offset, whereas hidden ratio uses abs().
            return provider.getBottomControlOffset() > 0 ? controlsPosition : null;
        }
        return null;
    }

    /** Sets {@link HistoryNavigationCoordinator} object. */
    public void setNavigationCoordinator(@Nullable HistoryNavigationCoordinator navigationHandler) {
        mNavigationCoordinator = navigationHandler;
    }

    /** Sets {@link BottomOverscrollHandler} instance to handle pull from bottom edge. */
    public void setBottomOverscrollHandler(
            @Nullable BottomOverscrollHandler bottomOverscrollHandler) {
        mBottomOverscrollHandler = bottomOverscrollHandler;
    }

    /** Sets the {@link SideUiStateProvider} to observe side UI width changes. */
    public void setSideUiStateProvider(@Nullable SideUiStateProvider provider) {
        removeSideUiStateObserver();
        mSideUiStateProvider = provider;
        if (mSideUiStateProvider != null) {
            mSideUiStateProvider.addObserver(mSideUiObserver);
            SideUiSpecs currentSpecs = mSideUiStateProvider.getCurrentSideUiSpecs();
            if (currentSpecs != null) {
                updateSideUiWidths(
                        currentSpecs.getReservedWidth(AnchorSide.LEFT),
                        currentSpecs.getReservedWidth(AnchorSide.RIGHT));
            } else {
                updateSideUiWidths(0, 0);
            }
        } else {
            updateSideUiWidths(0, 0);
        }
    }

    private void updateSideUiWidths(int leftWidth, int rightWidth) {
        mLeftSideUiWidth = leftWidth;
        mRightSideUiWidth = rightWidth;
        if (mSwipeRefreshLayout != null) {
            mSwipeRefreshLayout.setHorizontalOffsets(leftWidth, rightWidth);
        }
    }

    void setSideUiWidthsForTesting(int leftWidth, int rightWidth) {
        updateSideUiWidths(leftWidth, rightWidth);
    }

    @Nullable SideUiStateProvider getSideUiStateProviderForTesting() {
        return mSideUiStateProvider;
    }

    @Override
    public void pull(float xDelta, float yDelta) {
        TraceEvent.begin("SwipeRefreshHandler.pull");
        assumeNonNull(mSwipeRefreshLayout);
        if (mSwipeType == OverscrollAction.PULL_TO_REFRESH) {
            mSwipeRefreshLayout.pull(yDelta);
        } else if (mSwipeType == OverscrollAction.HISTORY_NAVIGATION) {
            if (mNavigationCoordinator != null) mNavigationCoordinator.pull(xDelta, yDelta);
        } else if (mSwipeType == OverscrollAction.PULL_FROM_BOTTOM_EDGE) {
            if (mBottomOverscrollHandler != null) mBottomOverscrollHandler.pull(yDelta);
        }
        TraceEvent.end("SwipeRefreshHandler.pull");
    }

    @Override
    public void release(@OverscrollActivationStatus int status) {
        TraceEvent.begin("SwipeRefreshHandler.release");
        assumeNonNull(mSwipeRefreshLayout);
        boolean allowRefresh =
                status == OverscrollActivationStatus.ALLOW_ACTIVATION
                        || status == OverscrollActivationStatus.FORCE_ACTIVATION;
        if (mSwipeType == OverscrollAction.PULL_TO_REFRESH) {
            mSwipeRefreshLayout.release(allowRefresh);
        } else if (mSwipeType == OverscrollAction.HISTORY_NAVIGATION) {
            if (mNavigationCoordinator != null) {
                mNavigationCoordinator.release(status);
            }
        } else if (mSwipeType == OverscrollAction.PULL_FROM_BOTTOM_EDGE) {
            if (mBottomOverscrollHandler != null) {
                mBottomOverscrollHandler.release(allowRefresh);
            }
        }
        TraceEvent.end("SwipeRefreshHandler.release");
    }

    @Override
    public void reset() {
        cancelStopRefreshingRunnable();
        if (mSwipeRefreshLayout != null) mSwipeRefreshLayout.reset();
        if (mNavigationCoordinator != null) mNavigationCoordinator.reset();
        if (mBottomOverscrollHandler != null) mBottomOverscrollHandler.reset();
    }

    @Override
    public void setEnabled(boolean enabled) {
        if (!enabled) reset();
    }

    private void cancelStopRefreshingRunnable() {
        if (mStopRefreshingRunnable != null) {
            ThreadUtils.getUiThreadHandler().removeCallbacks(mStopRefreshingRunnable);
        }
        // Reset the content description, so that if the refresh is canceled, we can set it to
        // mAccessibilityRefreshString and get an announcement.
        if (mSwipeRefreshLayout != null) mSwipeRefreshLayout.setContentDescription(null);
    }

    private void cancelDetachLayoutRunnable() {
        if (mDetachRefreshLayoutRunnable != null) {
            ThreadUtils.getUiThreadHandler().removeCallbacks(mDetachRefreshLayoutRunnable);
            mDetachRefreshLayoutRunnable = null;
        }
    }

    private Runnable getStopRefreshingRunnable() {
        if (mStopRefreshingRunnable == null) {
            mStopRefreshingRunnable =
                    () -> {
                        if (mSwipeRefreshLayout != null) {
                            mSwipeRefreshLayout.setRefreshing(false);
                        }
                    };
        }
        return mStopRefreshingRunnable;
    }

    // The animation view is attached/detached on-demand to minimize overlap
    // with composited SurfaceView content.
    private void attachSwipeRefreshLayoutIfNecessary() {
        if (mSwipeRefreshLayout == null) return;
        cancelDetachLayoutRunnable();
        if (mSwipeRefreshLayout.getParent() == null) {
            assumeNonNull(mTab.getContentView()).addView(mSwipeRefreshLayout);
        }
    }

    private void detachSwipeRefreshLayoutIfNecessary() {
        if (mSwipeRefreshLayout == null) return;
        cancelDetachLayoutRunnable();
        ViewGroup parent = (ViewGroup) mSwipeRefreshLayout.getParent();
        if (parent != null) {
            parent.removeView(mSwipeRefreshLayout);
        }
    }
}
