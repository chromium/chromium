// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.external_intents;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ResolveInfo;
import android.os.SystemClock;
import android.provider.Browser;
import android.text.TextUtils;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.ui.base.PageTransition;

import java.util.HashSet;
import java.util.List;
import java.util.function.Function;

/** This class contains the logic to determine effective navigation/redirect. */
@NullMarked
public class RedirectHandler {
    private static final String TAG = "RedirectHandler";

    // The last committed entry index when no navigations have committed.
    public static final int NO_COMMITTED_ENTRY_INDEX = -1;
    // An invalid entry index.
    private static final int INVALID_ENTRY_INDEX = -2;
    public static final long INVALID_TIME = -1;

    // Analogous to Transient User Activation in blink (See
    // https://html.spec.whatwg.org/multipage/interaction.html#tracking-user-activation). We don't
    // want an "unattended" page to redirect to an app as the user is likely not expecting that.
    // However, historically there was no timeout like this for external navigation (and instead
    // touching the screen reset the navigation chain), so this timeout is very generous and should
    // allow for redirect chains.
    public static final long NAVIGATION_CHAIN_TIMEOUT_MILLIS = 15000;

    private static long sNavigationChainTimeoutForTesting;

    private static class IntentState {
        final Intent mInitialIntent;
        final boolean mIsCustomTabIntent;
        final boolean mPreferToStayInChrome;
        final boolean mExternalIntentStartedTask;
        final boolean mCanInitialNavigationLeaveChrome;

        // A resolver list which includes all resolvers of |mInitialIntent|.
        final HashSet<ComponentName> mCachedResolvers = new HashSet<>();

        IntentState(
                Intent initialIntent,
                boolean preferToStayInChrome,
                boolean isCustomTabIntent,
                boolean externalIntentStartedTask,
                boolean canInitialNavigationLeaveChrome) {
            mInitialIntent = initialIntent;
            mPreferToStayInChrome = preferToStayInChrome;
            mIsCustomTabIntent = isCustomTabIntent;
            mExternalIntentStartedTask = externalIntentStartedTask;
            mCanInitialNavigationLeaveChrome = canInitialNavigationLeaveChrome;
        }
    }

    /** Captures the state of the initial navigation in a Navigation Chain. */
    public static class InitialNavigationState {
        public final boolean isRendererInitiated;
        public final boolean isFromReload;
        public final boolean isFromFormSubmit;
        public final boolean isFromIntent;
        public final boolean hasUserGesture;

        public InitialNavigationState(
                boolean isRendererInitiated,
                boolean hasUserGesture,
                boolean isFromReload,
                boolean isFromFormSubmit,
                boolean isFromIntent) {
            this.isRendererInitiated = isRendererInitiated;
            this.hasUserGesture = hasUserGesture;
            this.isFromReload = isFromReload;
            this.isFromFormSubmit = isFromFormSubmit;
            this.isFromIntent = isFromIntent;
        }
    }

    private static class NavigationChainState {
        final boolean mHasUserStartedNonInitialNavigation;
        boolean mIsOnFirstLoadInChain = true;
        boolean mShouldNotOverrideUrlLoadingOnCurrentNavigationChain;
        // TODO(crbug.com/40815393): Plumb through the user activation time from blink.
        long mNavigationChainStartTime = SystemClock.elapsedRealtime();
        boolean mUsedBackOrForward;
        boolean mPerformedHiddenCrossFrameNavigation;
        final InitialNavigationState mInitialNavigationState;

        NavigationChainState(
                boolean hasUserStartedNonInitialNavigation,
                InitialNavigationState initialNavigationChainState) {
            mHasUserStartedNonInitialNavigation = hasUserStartedNonInitialNavigation;
            mInitialNavigationState = initialNavigationChainState;
        }
    }

    private @Nullable IntentState mIntentState;
    private boolean mIsPrefetchLoadForIntent;
    private @Nullable NavigationChainState mNavigationChainState;

    // Not part of NavigationChainState as this should persist through resetting of the
    // NavigationChain so that the history state can be correctly set even after the tab is hidden.
    private int mLastCommittedEntryIndexBeforeStartingNavigation = INVALID_ENTRY_INDEX;

    public static RedirectHandler create() {
        return new RedirectHandler();
    }

    protected RedirectHandler() {}

    /** Resets |mIntentState| for the newly received Intent. */
    public void updateIntent(
            @Nullable Intent intent,
            boolean isCustomTabIntent,
            boolean sendToExternalApps,
            boolean externalIntentStartedTask,
            boolean canInitialNavigationLeaveChrome) {
        if (intent == null || !Intent.ACTION_VIEW.equals(intent.getAction())) {
            mIntentState = null;
            return;
        }

        boolean preferToStayInChrome = isIntentToChrome(intent);

        // A Custom Tab Intent from a Custom Tab Session will always have the package set, so the
        // Intent will always be to Chrome. Therefore, we provide an Extra to allow the initial
        // Intent navigation chain to leave Chrome.
        if (isCustomTabIntent && sendToExternalApps) preferToStayInChrome = false;

        // A sanitized copy of the initial intent for detecting if resolvers have changed.
        Intent initialIntent = new Intent(intent);
        ExternalNavigationHandler.sanitizeQueryIntentActivitiesIntent(initialIntent);
        mIntentState =
                new IntentState(
                        initialIntent,
                        preferToStayInChrome,
                        isCustomTabIntent,
                        externalIntentStartedTask,
                        canInitialNavigationLeaveChrome);
    }

    /**
     * Will cause the next FROM_API navigation to be treated as though it were coming from an Intent
     * even if an Intent even if an Intent has not yet been received.
     */
    public void setIsPrefetchLoadForIntent(boolean isPrefetchLoadForIntent) {
        mIsPrefetchLoadForIntent = isPrefetchLoadForIntent;
    }

    private static boolean isIntentToChrome(Intent intent) {
        String chromePackageName = ContextUtils.getApplicationContext().getPackageName();
        return TextUtils.equals(chromePackageName, intent.getPackage())
                || TextUtils.equals(
                        chromePackageName,
                        IntentUtils.safeGetStringExtra(intent, Browser.EXTRA_APPLICATION_ID));
    }

    /** Resets navigation and intent state. */
    public void clear() {
        mIntentState = null;
        mNavigationChainState = null;
        mIsPrefetchLoadForIntent = false;
    }

    /**
     * Will cause shouldNotOverrideUrlLoading() to return true until a new user-initiated navigation
     * occurs.
     */
    public void setShouldNotOverrideUrlLoadingOnCurrentRedirectChain() {
        assumeNonNull(mNavigationChainState).mShouldNotOverrideUrlLoadingOnCurrentNavigationChain =
                true;
    }

    /**
     * @return true if the task for the Activity was created by the most recent external intent
     *     navigation to the current tab. Note that this doesn't include cold Activity starts that
     *     re-use an existing task (eg. Chrome was killed by Android without its task being swiped
     *     away or timed out).
     */
    public boolean wasTaskStartedByExternalIntent() {
        return mIntentState != null && mIntentState.mExternalIntentStartedTask;
    }

    /**
     * Updates new url loading information to trace navigation. A time based heuristic is used to
     * determine if this loading is an effective redirect or not if core of |pageTransType| is LINK.
     *
     * <p>http://crbug.com/322567 : Trace navigation started from an external app.
     * http://crbug.com/331571 : Trace navigation started from user typing to do not override such
     * navigation. http://crbug.com/426679 : Trace every navigation and the last committed entry
     * index right before starting the navigation.
     *
     * @param pageTransType page transition type of this loading.
     * @param isRedirect whether this loading is http redirect or not.
     * @param hasUserGesture whether this loading is started by a user gesture.
     * @param lastCommittedEntryIndex the last committed entry index right before this loading.
     * @param isInitialNavigation whether this loading is for the initial navigation in a Tab.
     * @param isRendererInitiated whether the navigation was initiated by a Renderer.
     */
    public void updateNewUrlLoading(
            int pageTransType,
            boolean isRedirect,
            boolean hasUserGesture,
            int lastCommittedEntryIndex,
            boolean isInitialNavigation,
            boolean isRendererInitiated) {
        // Treat anything renderer-initiated without a gesture as part of the same navigation
        // chain. Server redirects are also part of the same navigation chain.
        boolean isSameNavigationChain = isRedirect || (isRendererInitiated && !hasUserGesture);

        if (mNavigationChainState != null && isSameNavigationChain) {
            updateNavigationChainState();
        } else {
            resetNavigationChainState(
                    pageTransType,
                    hasUserGesture,
                    lastCommittedEntryIndex,
                    isInitialNavigation,
                    isRendererInitiated);
        }
        boolean isBackOrForward = (pageTransType & PageTransition.FORWARD_BACK) != 0;
        if (isBackOrForward) mNavigationChainState.mUsedBackOrForward = true;
    }

    @RequiresNonNull({"mNavigationChainState"})
    private void updateNavigationChainState() {
        mNavigationChainState.mIsOnFirstLoadInChain = false;
    }

    @EnsuresNonNull({"mNavigationChainState"})
    private void resetNavigationChainState(
            int pageTransType,
            boolean hasUserGesture,
            int lastCommittedEntryIndex,
            boolean isInitialNavigation,
            boolean isRendererInitiated) {
        // Create the NavigationChainState for a new Navigation chain.
        int pageTransitionCore = pageTransType & PageTransition.CORE_MASK;
        boolean isFromApi = (pageTransType & PageTransition.FROM_API) != 0;
        boolean isFromIntent = isFromApi && (mIntentState != null || mIsPrefetchLoadForIntent);
        boolean isFromReload = pageTransitionCore == PageTransition.RELOAD;
        boolean isFromFormSubmit = pageTransitionCore == PageTransition.FORM_SUBMIT;

        if (!isFromIntent) {
            mIntentState = null;
            mIsPrefetchLoadForIntent = false;
        }
        InitialNavigationState initialNavigationChainState =
                new InitialNavigationState(
                        isRendererInitiated,
                        hasUserGesture,
                        isFromReload,
                        isFromFormSubmit,
                        isFromIntent);

        mNavigationChainState =
                new NavigationChainState(!isInitialNavigation, initialNavigationChainState);
        mLastCommittedEntryIndexBeforeStartingNavigation = lastCommittedEntryIndex;
    }

    /**
     * @return whether this is a navigation chain initiated by an intent that is on a noninitial
     *         navigation (eg. has followed a client or server redirect).
     */
    public boolean isOnNoninitialLoadForIntentNavigationChain() {
        assumeNonNull(mNavigationChainState);
        return mNavigationChainState.mInitialNavigationState.isFromIntent
                && !mNavigationChainState.mIsOnFirstLoadInChain;
    }

    /** @return whether we're on the first load in the current navigation chain. */
    public boolean isOnFirstLoadInNavigationChain() {
        assumeNonNull(mNavigationChainState);
        return mNavigationChainState.mIsOnFirstLoadInChain;
    }

    /** @return Whether this navigation is initiated by a Custom Tabs {@link Intent}. */
    public boolean isFromCustomTabIntent() {
        return mIntentState != null && mIntentState.mIsCustomTabIntent;
    }

    /**
     * @return whether we should stay in Chrome or not.
     */
    public boolean shouldNotOverrideUrlLoading() {
        assumeNonNull(mNavigationChainState);
        return mNavigationChainState.mShouldNotOverrideUrlLoadingOnCurrentNavigationChain;
    }

    /**
     * @return whether on navigation or not.
     */
    public boolean isOnNavigation() {
        return mNavigationChainState != null;
    }

    /** @return the last committed entry index which was saved before starting this navigation. */
    public int getLastCommittedEntryIndexBeforeStartingNavigation() {
        assert mLastCommittedEntryIndexBeforeStartingNavigation != INVALID_ENTRY_INDEX;
        return mLastCommittedEntryIndexBeforeStartingNavigation;
    }

    /** @return whether the user has started a non-initial navigation. */
    public boolean hasUserStartedNonInitialNavigation() {
        return mNavigationChainState != null
                && mNavigationChainState.mHasUserStartedNonInitialNavigation;
    }

    /** @return whether |intent| has a new resolver against |mIntentHistory| or not. */
    public boolean hasNewResolver(
            List<ResolveInfo> resolvingInfos,
            Function<Intent, List<ResolveInfo>> queryIntentActivitiesFunction) {
        if (mIntentState == null) return !resolvingInfos.isEmpty();

        if (mIntentState.mCachedResolvers.isEmpty()) {
            for (ResolveInfo r : queryIntentActivitiesFunction.apply(mIntentState.mInitialIntent)) {
                mIntentState.mCachedResolvers.add(
                        new ComponentName(r.activityInfo.packageName, r.activityInfo.name));
            }
        }
        if (resolvingInfos.size() > mIntentState.mCachedResolvers.size()) return true;
        for (ResolveInfo r : resolvingInfos) {
            if (!mIntentState.mCachedResolvers.contains(
                    new ComponentName(r.activityInfo.packageName, r.activityInfo.name))) {
                return true;
            }
        }
        return false;
    }

    /** @return The initial intent of the navigation chain, if available. */
    public @Nullable Intent getInitialIntent() {
        return mIntentState != null ? mIntentState.mInitialIntent : null;
    }

    /**
     * @return whether the navigation chain has expired, meaning {@link
     *     #NAVIGATION_CHAIN_TIMEOUT_MILLIS} milliseconds passed since a navigation initiated by the
     *     user was started.
     */
    public boolean isNavigationChainExpired() {
        assumeNonNull(mNavigationChainState);
        long timeout = NAVIGATION_CHAIN_TIMEOUT_MILLIS;
        if (sNavigationChainTimeoutForTesting != 0) timeout = sNavigationChainTimeoutForTesting;
        return SystemClock.elapsedRealtime() - mNavigationChainState.mNavigationChainStartTime
                > timeout;
    }

    public boolean navigationChainUsedBackOrForward() {
        assumeNonNull(mNavigationChainState);
        return mNavigationChainState.mUsedBackOrForward;
    }

    public InitialNavigationState getInitialNavigationState() {
        assumeNonNull(mNavigationChainState);
        return mNavigationChainState.mInitialNavigationState;
    }

    public boolean intentPrefersToStayInChrome() {
        return mIntentState != null && mIntentState.mPreferToStayInChrome;
    }

    public boolean canInitialNavigationLeaveChrome() {
        return mIntentState != null && mIntentState.mCanInitialNavigationLeaveChrome;
    }

    public void setPerformedHiddenCrossFrameNavigation() {
        assumeNonNull(mNavigationChainState);
        mNavigationChainState.mPerformedHiddenCrossFrameNavigation = true;
    }

    public boolean navigationChainPerformedHiddenCrossFrameNavigation() {
        assumeNonNull(mNavigationChainState);
        return mNavigationChainState.mPerformedHiddenCrossFrameNavigation;
    }

    // We cannot currently maintain a Redirect Chain through subframe redirects.
    // Instead we use the last time the frame received user interaction as the
    // start time of the navigation.
    public void updateNavigationStartTime(long navigationStartTime) {
        assumeNonNull(mNavigationChainState);
        mNavigationChainState.mNavigationChainStartTime = navigationStartTime;
    }

    public static void setNavigationChainTimeoutForTesting(long timeout) {
        sNavigationChainTimeoutForTesting = timeout;
        ResettersForTesting.register(
                () -> {
                    sNavigationChainTimeoutForTesting = 0;
                });
    }
}
