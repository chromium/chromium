// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.chromium.build.NullUtil.assertNonNull;

import android.annotation.SuppressLint;
import android.os.Handler;
import android.os.Message;
import android.util.ArrayMap;
import android.util.ArraySet;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.DeviceInfo;
import org.chromium.base.MathUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserData;
import org.chromium.base.UserDataHost;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProviderSupplier;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.util.ChromeAccessibilityUtil;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.content_public.browser.ImeEventObserver;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Map;
import java.util.Set;

/**
 * Determines the desired visibility of the browser controls based on the current state of a given
 * tab.
 *
 * <p>Scoped to a single instance per {@link Tab} via {@link UserData} ({@link #from(Tab)}).
 * Delegate factories should compose this delegate rather than subclassing it so tab-scoped state is
 * preserved across reparenting.
 */
@NullMarked
public final class TabStateBrowserControlsVisibilityDelegate
        extends BrowserControlsVisibilityDelegate implements ImeEventObserver, UserData {
    private static final Class<TabStateBrowserControlsVisibilityDelegate> USER_DATA_KEY =
            TabStateBrowserControlsVisibilityDelegate.class;
    private static final int MSG_ID_ENABLE_FULLSCREEN_AFTER_LOAD = 1;
    private static final int MSG_ID_SHOW_CONTROLS_ON_SLOW_LOAD = 2;

    /** The maximum amount of time to wait for a page to load before entering fullscreen. */
    private static final long MAX_FULLSCREEN_LOAD_DELAY_MS = 3000;

    private static final long SECURITY_MIN_LOCKOUT_DURATION_MS = 1000;

    // Classifying if a committed main-frame navigation for the Clank Omnibox minimization
    // experiment leads to the omnibox being hidden or not. Used to only measure metrics. These
    // values are persisted to logs. Entries should not be renumbered and numeric values should
    // never be reused.
    // LINT.IfChange(SameOriginMinimizationNavigationType)
    @IntDef({
        NavigationType.CROSS_ORIGIN,
        NavigationType.SAME_ORIGIN_FROM_VISIBLE,
        NavigationType.SAME_ORIGIN_FROM_HIDDEN,
        NavigationType.SAME_ORIGIN_FALLBACK_SHOWN_ON_SLOW_LOAD,
        NavigationType.SAME_ORIGIN_NOT_CANDIDATE,
        NavigationType.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    @VisibleForTesting
    @interface NavigationType {
        int CROSS_ORIGIN = 0;
        int SAME_ORIGIN_FROM_VISIBLE = 1;
        int SAME_ORIGIN_FROM_HIDDEN = 2;
        int SAME_ORIGIN_FALLBACK_SHOWN_ON_SLOW_LOAD = 3;
        int SAME_ORIGIN_NOT_CANDIDATE = 4;

        int NUM_ENTRIES = 5;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:SameOriginMinimizationNavigationType)

    private static final String NAVIGATION_TYPE_HISTOGRAM =
            "Android.SameOriginMinimization.NavigationType";

    private static boolean sDisableLoadingCheck;

    private final Tab mTab;
    private final TabObserver mTabObserver;
    private @Nullable WebContents mWebContents;

    private boolean mIsFullscreenWaitingForLoad;
    private boolean mIsFocusedNodeEditable;

    // There shouldn't be very many outstanding navigations at once so an ArraySet should be fine.
    private final Set<Long> mOutstandingNavigations = new ArraySet<>();

    // Outstanding navigations that skipped the load lock (ClankOmniboxMinimization). They take the
    // lock if they do not finish within the slow-load fallback delay, on tab hide, detachment from
    // the activity, or a WebContents swap, or at commit when they no longer qualify to stay hidden.
    // Always a subset of mOutstandingNavigations.
    private final Set<Long> mKeepHiddenNavigationIds = new ArraySet<>();

    // Used for metrics recording only. Outstanding navigations, keyed by navigation ID, with the
    // NavigationType that each one records if it commits same-origin. CROSS_ORIGIN is never
    // stored, because only the commit knows the final origin. A navigation that starts in a tab
    // that the experiment does not cover (for example a Custom Tab) is not stored, so it records
    // nothing even if the tab moves to the browser app before it finishes.
    private final Map<Long, Integer> mPendingNavigationTypesForMetrics = new ArrayMap<>();

    @SuppressLint("HandlerLeak")
    private final Handler mHandler =
            new Handler() {
                @Override
                public void handleMessage(Message msg) {
                    if (msg == null) return;
                    if (msg.what == MSG_ID_ENABLE_FULLSCREEN_AFTER_LOAD) {
                        if (!mIsFullscreenWaitingForLoad) return;
                        updateWaitingForLoad(false);
                    } else if (msg.what == MSG_ID_SHOW_CONTROLS_ON_SLOW_LOAD) {
                        // Count only the navigations where the fallback revealed the Omnibox,
                        // not the user. If the user or another lock already shows the toolbar,
                        // the navigation stays `SAME_ORIGIN_FROM_HIDDEN`.
                        if (canHideBrowserControls(/* ignoreLoadLock= */ false)
                                && isToolbarScrolledOffScreen()) {
                            for (Long id : mKeepHiddenNavigationIds) {
                                mPendingNavigationTypesForMetrics.replace(
                                        id, NavigationType.SAME_ORIGIN_FALLBACK_SHOWN_ON_SLOW_LOAD);
                            }
                        }
                        lockKeptHiddenNavigations();
                    }
                }
            };

    /**
     * Returns the {@link TabStateBrowserControlsVisibilityDelegate} for {@code tab}, creating and
     * attaching one to its {@link UserDataHost} if not already present.
     */
    public static TabStateBrowserControlsVisibilityDelegate from(Tab tab) {
        assert !tab.isDestroyed();
        UserDataHost host = tab.getUserDataHost();
        TabStateBrowserControlsVisibilityDelegate delegate = host.getUserData(USER_DATA_KEY);
        if (delegate == null) {
            delegate =
                    host.setUserData(
                            USER_DATA_KEY, new TabStateBrowserControlsVisibilityDelegate(tab));
        }
        return delegate;
    }

    /** Use {@link #from(Tab)} to retrieve or create the delegate for a {@link Tab}. */
    private TabStateBrowserControlsVisibilityDelegate(Tab tab) {
        mTab = tab;
        mTabObserver =
                new TabObserver() {
                    @Override
                    public void onContentChanged(Tab tab) {
                        onWebContentsUpdated(tab.getWebContents());
                    }

                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        if (navigation.isSameDocument()) return;

                        boolean changed = mOutstandingNavigations.add(navigation.getNavigationId());
                        RecordHistogram.recordBooleanHistogram(
                                "Android.BrowserControls.OutstandingChangedOnStart", changed);

                        mHandler.removeMessages(MSG_ID_ENABLE_FULLSCREEN_AFTER_LOAD);

                        boolean isCandidateExceptToolbar =
                                isOmniboxMinimizationCandidateExceptToolbar(
                                        navigation, /* ignoreLoadLock= */ false);
                        boolean isCandidateToKeepOmniboxHidden =
                                isCandidateExceptToolbar && isToolbarScrolledOffScreen();

                        // The type that the navigation records if it commits same-origin.
                        // CROSS_ORIGIN is decided only at commit.
                        @NavigationType int pendingType;
                        if (isCandidateToKeepOmniboxHidden) {
                            pendingType = NavigationType.SAME_ORIGIN_FROM_HIDDEN;
                        } else if (isCandidateExceptToolbar) {
                            pendingType = NavigationType.SAME_ORIGIN_FROM_VISIBLE;
                        } else if (isOmniboxMinimizationCandidateExceptToolbar(
                                navigation, /* ignoreLoadLock= */ true)) {
                            // Metrics only. The navigation fails the candidate check only because
                            // the load lock is on, and the load lock keeps the Omnibox visible.
                            pendingType = NavigationType.SAME_ORIGIN_FROM_VISIBLE;
                        } else {
                            pendingType = NavigationType.SAME_ORIGIN_NOT_CANDIDATE;
                        }

                        // Only navigations that start in an eligible tab are tracked for metrics.
                        if (isTabEligibleForOmniboxMinimization(mTab)) {
                            mPendingNavigationTypesForMetrics.put(
                                    navigation.getNavigationId(), pendingType);
                        }

                        if (isCandidateToKeepOmniboxHidden) {
                            int fallbackShowAfterMs =
                                    BrowserControlsUtils.getSameOriginOmniboxFallbackShowAfterMs();
                            if (fallbackShowAfterMs > 0) {
                                // Greater than zero values of `fallbackShowAfterMs` mean that the
                                // feature flag for hiding of the omnibox on same origin navigations
                                // is enabled, and as such, the omnibox can be hidden. Track the
                                // navigation in `mKeepHiddenNavigationIds` to do so.
                                mKeepHiddenNavigationIds.add(navigation.getNavigationId());
                                // Keep the deadline of the first kept-hidden navigation while any
                                // kept-hidden navigation is in flight.
                                if (!mHandler.hasMessages(MSG_ID_SHOW_CONTROLS_ON_SLOW_LOAD)) {
                                    mHandler.sendEmptyMessageDelayed(
                                            MSG_ID_SHOW_CONTROLS_ON_SLOW_LOAD, fallbackShowAfterMs);
                                }
                                return;
                            }
                        }
                        boolean safe = WebDistillerUrlUtils.isDistilledPage(navigation.getUrl());
                        updateWaitingForLoad(!safe);
                    }

                    @Override
                    public void onDidFinishNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        if (navigation.isSameDocument()) return;

                        boolean changed =
                                mOutstandingNavigations.remove(navigation.getNavigationId());
                        RecordHistogram.recordBooleanHistogram(
                                "Android.BrowserControls.OutstandingChangedOnFinish", changed);

                        onKeptHiddenNavigationFinished(navigation);
                        // Null if the navigation was not stored at start.
                        @Nullable Integer typeAtStart =
                                mPendingNavigationTypesForMetrics.remove(
                                        navigation.getNavigationId());
                        recordNavigationMetrics(navigation, typeAtStart);

                        if (mOutstandingNavigations.isEmpty()) {
                            mHandler.removeMessages(MSG_ID_ENABLE_FULLSCREEN_AFTER_LOAD);
                            mHandler.sendEmptyMessageDelayed(
                                    MSG_ID_ENABLE_FULLSCREEN_AFTER_LOAD, getLoadDelayMs());
                        }
                        RecordHistogram.recordCount100Histogram(
                                "Android.BrowserControls.OutstandingNavigationsOnFinish",
                                mOutstandingNavigations.size());
                    }

                    @Override
                    public void onHidden(Tab tab, @TabHidingType int type) {
                        mHandler.removeMessages(MSG_ID_ENABLE_FULLSCREEN_AFTER_LOAD);
                        // While a main frame navigation is still in flight the controls must stay
                        // locked when the tab is shown again, otherwise hiding and showing the tab
                        // lets a page scroll the real URL away before the navigation commits. The
                        // lock is released as usual once the outstanding navigations finish.
                        // Navigations that skipped the lock take it now.
                        lockKeptHiddenNavigations();
                        if (!mOutstandingNavigations.isEmpty()) return;
                        updateWaitingForLoad(false);
                    }

                    @Override
                    public void onSSLStateUpdated(Tab tab) {
                        updateVisibilityConstraints();
                    }

                    @Override
                    public void onRendererResponsiveStateChanged(Tab tab, boolean isResponsive) {
                        updateVisibilityConstraints();
                    }

                    @Override
                    public void onShown(Tab tab, int type) {
                        updateVisibilityConstraints();
                    }

                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) {
                            // Cancel the slow-load timer and lock this delegate when the tab
                            // detaches from its activity.
                            lockKeptHiddenNavigations();
                        } else {
                            updateVisibilityConstraints();
                        }
                    }

                    @Override
                    public void onCrash(Tab tab) {
                        mIsFocusedNodeEditable = false;
                    }

                    @Override
                    public void onDestroyed(Tab tab) {
                        destroy();
                    }
                };
        mTab.addObserver(mTabObserver);
        onWebContentsUpdated(mTab.getWebContents());
        updateVisibilityConstraints();
    }

    @Override
    public void destroy() {
        mHandler.removeCallbacksAndMessages(null);
        mTab.removeObserver(mTabObserver);
        detachImeObserver();
        mWebContents = null;
    }

    private void detachImeObserver() {
        if (mWebContents != null && !mWebContents.isDestroyed()) {
            ImeAdapter adapter = ImeAdapter.fromWebContents(mWebContents);
            if (adapter != null) adapter.removeEventObserver(this);
        }
    }

    private void onWebContentsUpdated(@Nullable WebContents contents) {
        if (mWebContents == contents) return;
        detachImeObserver();
        mWebContents = contents;
        lockKeptHiddenNavigations();
        // Navigations of the previous WebContents never finish here, so drop their IDs.
        mPendingNavigationTypesForMetrics.clear();

        if (mWebContents == null) return;

        ImeAdapter adapter = assertNonNull(ImeAdapter.fromWebContents(mWebContents));

        // Gracefully handle a null adapter in non-debug builds.
        if (adapter != null) adapter.addEventObserver(this);
    }

    private void updateWaitingForLoad(boolean waiting) {
        if (mIsFullscreenWaitingForLoad == waiting) return;
        mIsFullscreenWaitingForLoad = waiting;
        updateVisibilityConstraints();
    }

    /**
     * Based on the current tab and {@link WebContents} state, returns whether the browser controls
     * can be hidden or must stay locked visible.
     *
     * @param recordMetrics Whether to record {@code Android.BrowserControls.LockedByTabState}.
     * @param ignoreLoadLock Whether to answer as if the load lock was not active. Only the
     *     NavigationType metric passes true.
     */
    private boolean enableHidingBrowserControlsDueToLockState(
            boolean recordMetrics, boolean ignoreLoadLock) {
        // LockedByTabState must include the load lock, which ignoreLoadLock leaves out.
        assert !(recordMetrics && ignoreLoadLock);

        WebContents webContents = mTab.getWebContents();
        if (webContents == null || webContents.isDestroyed()) return false;

        boolean enableHidingBrowserControls =
                !UrlUtilities.isChromeScheme(mTab.getUrl())
                        && !SecurityStateModel.isContentDangerous(webContents)
                        && !mIsFocusedNodeEditable
                        && !mTab.isShowingErrorPage()
                        && !mTab.isRendererUnresponsive()
                        && !mTab.isHidden()
                        && (ignoreLoadLock || !mIsFullscreenWaitingForLoad)
                        // TODO(tedchoc): AccessibilityUtil and DeviceClassManager checks do not
                        // belong in Tab logic. They should be moved to application level checks.
                        && !ChromeAccessibilityUtil.get().isAccessibilityEnabled()
                        && DeviceClassManager.enableFullscreen();

        if (recordMetrics) {
            RecordHistogram.recordBooleanHistogram(
                    "Android.BrowserControls.LockedByTabState", !enableHidingBrowserControls);
        }
        return enableHidingBrowserControls;
    }

    /**
     * Returns whether the browser controls are unlocked and allowed to stay hidden.
     *
     * @param ignoreLoadLock Whether to answer as if the load lock was not active. Only the
     *     NavigationType metric passes true.
     */
    private boolean canHideBrowserControls(boolean ignoreLoadLock) {
        // Require that the composed visibility constraints are not forced to SHOWN or HIDDEN (such
        // as during a transient show or fullscreen) and that no tab state locks the controls. The
        // load lock forces the constraints to SHOWN.
        boolean constraintsAllowHiding =
                (ignoreLoadLock && mIsFullscreenWaitingForLoad)
                        || TabBrowserControlsConstraintsHelper.getConstraints(mTab)
                                == BrowserControlsState.BOTH;
        return constraintsAllowHiding
                && enableHidingBrowserControlsDueToLockState(
                        /* recordMetrics= */ false, ignoreLoadLock);
    }

    private boolean enableHidingBrowserControls() {
        return enableHidingBrowserControlsDueToLockState(
                /* recordMetrics= */ true, /* ignoreLoadLock= */ false);
    }

    /**
     * Returns whether a navigation passes every check that ClankOmniboxMinimization
     * (arm=hide_on_same_origin_nav) needs to keep the Omnibox hidden, other than the toolbar
     * position: the tab and the navigation both qualify. A navigation that passes is a candidate
     * only if the toolbar is also scrolled off screen. Does not read the feature flag, so every arm
     * classifies navigations alike.
     *
     * @param ignoreLoadLock Whether to answer as if the load lock was not active. Pass true for
     *     metrics only, never to decide whether the Omnibox stays hidden.
     */
    private boolean isOmniboxMinimizationCandidateExceptToolbar(
            NavigationHandle navigation, boolean ignoreLoadLock) {
        return getBrowserControlsStateProvider() != null
                && canKeepOmniboxHiddenInTab(mTab)
                && canHideBrowserControls(ignoreLoadLock)
                && isSameOriginHttpOrHttpsNavigation(navigation)
                && isEligibleNavigationType(navigation);
    }

    /**
     * Returns whether the type of a navigation lets the Omnibox stay hidden. These navigations are
     * eligible: back and forward from the browser UI, and navigations that the page itself starts
     * in its own origin. All other navigations keep the load lock.
     *
     * <p>A same-origin iframe or another same-origin window also passes, because Java has no
     * initiator-frame signal.
     */
    private static boolean isEligibleNavigationType(NavigationHandle navigation) {
        // Session restore also sets isHistory().
        if (navigation.isRestore()) return false;
        // Browser-initiated: only UI back/forward, which includes BFCache restores. Browser
        // reloads (toolbar, pull-to-refresh) are not history, so they keep the lock.
        if (!navigation.isRendererInitiated()) return navigation.isHistory();
        // Renderer-initiated history: the initiator origin comes from the history entry, so the
        // frame that called history.back() (main frame or iframe) is unknown. Keep the lock.
        if (navigation.isHistory()) return false;
        // Defense in depth: renderer-initiated FROM_API loads today have a null, opaque, or
        // extension initiator, so isInitiatedBySameOrigin() also locks them.
        if ((navigation.pageTransition() & PageTransition.FROM_API) != 0) return false;
        // Only the page's own origin. Cross-origin, sandboxed, and data: iframes, and loads with an
        // opaque initiator (Tab Group Sync, web sign-in redirect) keep the lock. A
        // location.reload() call from the page passes, because a cross-origin frame cannot reload
        // the top frame.
        return isInitiatedBySameOrigin(navigation);
    }

    /**
     * Returns whether the Omnibox can stay hidden across navigations in {@code tab}.
     *
     * <p>Shared with {@link org.chromium.chrome.browser.SwipeRefreshHandler} so two-step
     * pull-to-refresh suppression stays in sync with the cohort of tabs where the Omnibox can stay
     * hidden across same-origin navigations.
     *
     * @param tab The tab to evaluate.
     */
    public static boolean canKeepOmniboxHiddenInTab(Tab tab) {
        if (!isTabEligibleForOmniboxMinimization(tab)) return false;
        // A hidden tab reads the controls offset of the foreground tab, and a detached tab retains
        // its previous WindowAndroid without setting isHidden(). Keep the load lock for both.
        return !tab.isHidden() && !tab.isDetachedFromActivity();
    }

    /** Returns whether the initiator origin of a navigation is the origin of its URL. */
    private static boolean isInitiatedBySameOrigin(NavigationHandle navigation) {
        Origin initiator = navigation.getInitiatorOrigin();
        if (initiator == null) return false;
        return initiator.equals(Origin.create(navigation.getUrl()));
    }

    private boolean isSameOriginHttpOrHttpsNavigation(NavigationHandle navigation) {
        WebContents webContents = mTab.getWebContents();
        if (webContents == null) return false;
        GURL targetUrl = navigation.getUrl();
        GURL currentUrl = webContents.getLastCommittedUrl();
        // Check both schemes: the origin of a filesystem: URL is its inner origin.
        return UrlUtilities.isHttpOrHttps(targetUrl)
                && UrlUtilities.isHttpOrHttps(currentUrl)
                && targetUrl.getOrigin().equals(currentUrl.getOrigin());
    }

    /**
     * Returns whether {@code tab} is of a kind that ClankOmniboxMinimization covers: a tab in the
     * browser app, not on an automotive, TV or XR device. This changes only when the tab moves
     * between a Custom Tab and the browser. {@link #canKeepOmniboxHiddenInTab(Tab)} builds on this
     * check.
     */
    private static boolean isTabEligibleForOmniboxMinimization(Tab tab) {
        // Custom Tabs, TWAs and WebAPKs are not in the browser app.
        if (!tab.isTabInBrowser()) return false;
        return !DeviceInfo.isAutomotive() && !DeviceInfo.isTV() && !DeviceInfo.isXr();
    }

    /**
     * Returns whether the toolbar and the layers that scroll with it are scrolled off screen. A
     * non-scrollable strip above them (for example the edge-to-edge top scalp) can still be
     * visible.
     */
    private boolean isToolbarScrolledOffScreen() {
        BrowserControlsStateProvider provider = getBrowserControlsStateProvider();
        return provider != null && BrowserControlsUtils.isToolbarScrolledOffScreen(provider);
    }

    private @Nullable BrowserControlsStateProvider getBrowserControlsStateProvider() {
        // Not cached: the provider belongs to the activity, and the tab can change windows.
        return BrowserControlsStateProviderSupplier.getValueOrNullFrom(mTab.getWindowAndroid());
    }

    /**
     * Records the Clank Omnibox Minimization metrics for a finished main-frame navigation. Runs in
     * every experiment arm.
     *
     * @param typeAtStart The NavigationType stored in mPendingNavigationTypesForMetrics for the
     *     navigation, or null if the navigation was not stored at start.
     */
    private void recordNavigationMetrics(
            NavigationHandle navigation, @Nullable Integer typeAtStart) {
        // An uncommitted navigation (204, download, abort) leaves the previous page on screen.
        if (!navigation.hasCommitted()) return;
        // Tabs that the experiment never covers would only add to the other buckets.
        if (!isTabEligibleForOmniboxMinimization(mTab)) return;
        // The navigation started in a tab that the experiment does not cover, and the tab moved to
        // the browser app before the finish.
        if (typeAtStart == null) return;

        // A same-origin start can redirect to another origin before commit.
        @NavigationType
        int type = navigation.isSameOrigin() ? typeAtStart : NavigationType.CROSS_ORIGIN;
        RecordHistogram.recordEnumeratedHistogram(
                NAVIGATION_TYPE_HISTOGRAM, type, NavigationType.NUM_ENTRIES);
    }

    /**
     * Finishes tracking a navigation that skipped the load lock at start, snapping the browser
     * controls to {@link BrowserControlsState#SHOWN} without animation and acquiring the load lock
     * if the committed page no longer qualifies to keep the Omnibox hidden.
     */
    private void onKeptHiddenNavigationFinished(NavigationHandle navigation) {
        if (!mKeepHiddenNavigationIds.remove(navigation.getNavigationId())) return;
        if (mKeepHiddenNavigationIds.isEmpty()) {
            mHandler.removeMessages(MSG_ID_SHOW_CONTROLS_ON_SLOW_LOAD);
        }
        // Uncommitted navigations (e.g. 204, download, abort) leave the previous document on
        // screen.
        if (!navigation.hasCommitted() || canKeepControlsHiddenOnCommit(navigation)) return;

        // TabBrowserControlsConstraintsHelper's observer runs first on navigation finish:
        // - BOTH: the helper sends (BOTH, BOTH, true) (a no-op in cc), then this
        //   (BOTH, SHOWN, false) snap sets the shown ratio to 1.0 immediately before
        //   updateWaitingForLoad(true) transitions constraints to SHOWN and sends
        //   (SHOWN, BOTH, true).
        // - SHOWN (another lock already active while controls are not fully visible): the helper
        //   animates top controls in with (SHOWN, BOTH, true) (so cc ignores this snap), or snaps
        //   bottom controls directly with (SHOWN, SHOWN, false).
        // - HIDDEN (e.g. composed fullscreen): TabBrowserControlsConstraintsHelper#update drops
        //   this SHOWN snap, while updateWaitingForLoad(true) still records the load lock here.
        if (!mTab.isFrozen() && mTab.getWebContents() != null) {
            TabBrowserControlsConstraintsHelper.update(
                    mTab, BrowserControlsState.SHOWN, /* animate= */ false);
        }
        updateWaitingForLoad(true);
    }

    /** Takes the load lock that the kept-hidden navigations skipped. */
    private void lockKeptHiddenNavigations() {
        if (mKeepHiddenNavigationIds.isEmpty()) return;
        mHandler.removeMessages(MSG_ID_SHOW_CONTROLS_ON_SLOW_LOAD);
        mKeepHiddenNavigationIds.clear();
        // Released getLoadDelayMs() after the last outstanding navigation finishes.
        updateWaitingForLoad(true);
    }

    /**
     * Returns whether a committed navigation that skipped the load lock at start still qualifies to
     * keep the browser controls hidden.
     */
    private boolean canKeepControlsHiddenOnCommit(NavigationHandle navigation) {
        // Re-check in case tab state changed while the navigation was in flight.
        if (!canKeepOmniboxHiddenInTab(mTab)) return false;
        // Re-check in case the tab moved windows, switched toolbar position, or scrolled mid-load.
        BrowserControlsStateProvider provider = getBrowserControlsStateProvider();
        if (provider == null || !BrowserControlsUtils.isToolbarScrolledOffScreen(provider)) {
            return false;
        }
        // Error pages must always display the Omnibox even when NavigationHandle#isSameOrigin() is
        // true.
        if (navigation.isErrorPage()) return false;
        // Use the committed document's security origin (not URL comparison) so cross-origin
        // redirects and opaque origins (e.g. CSP sandbox) reveal the URL.
        if (!navigation.isSameOrigin()) return false;
        return UrlUtilities.isHttpOrHttps(navigation.getUrl());
    }

    /** Returns the constraints that determine the visibility of the browser controls. */
    @VisibleForTesting
    @BrowserControlsState
    int calculateVisibilityConstraints() {
        return enableHidingBrowserControls()
                ? BrowserControlsState.BOTH
                : BrowserControlsState.SHOWN;
    }

    /** Updates the browser controls visibility constraints based on the current configuration. */
    @VisibleForTesting
    void updateVisibilityConstraints() {
        set(calculateVisibilityConstraints());
    }

    @VisibleForTesting
    static long getLoadDelayMs() {
        if (sDisableLoadingCheck) {
            return 0;
        }
        if (ChromeFeatureList.sBrowserControlsLockoutDuration.isEnabled()) {
            return MathUtils.clamp(
                    ChromeFeatureList.sBrowserControlsLockoutFullscreenLoadDelayMs.getValue(),
                    SECURITY_MIN_LOCKOUT_DURATION_MS,
                    MAX_FULLSCREEN_LOAD_DELAY_MS);
        }
        return MAX_FULLSCREEN_LOAD_DELAY_MS;
    }

    /** Disables the logic that prevents hiding the top controls during page load for testing. */
    public static void disablePageLoadDelayForTests() {
        sDisableLoadingCheck = true;
        ResettersForTesting.register(() -> sDisableLoadingCheck = false);
    }

    // ImeEventObserver

    @Override
    public void onNodeAttributeUpdated(boolean editable, boolean password) {
        mIsFocusedNodeEditable = editable;
        updateVisibilityConstraints();
    }
}
