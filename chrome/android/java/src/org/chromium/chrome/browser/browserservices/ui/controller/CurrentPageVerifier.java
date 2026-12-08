// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.ui.controller;

import android.content.Intent;

import androidx.annotation.IntDef;

import org.chromium.base.IntentUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.Promise;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.content.TabCreationMode;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar.CustomTabTabObserver;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.NativeInitObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * Checks whether the currently seen web page belongs to a verified origin and notifies any
 * observers.
 */
@NullMarked
public class CurrentPageVerifier implements NativeInitObserver, DestroyObserver {
    private final CustomTabActivityTabProvider mTabProvider;
    private final BrowserServicesIntentDataProvider mIntentDataProvider;
    private final Verifier mDelegate;

    private @Nullable VerificationState mState;
    private boolean mNativeInitialized;
    private boolean mObservedDifferentTab;
    private boolean mDestroyed;
    private int mVerificationId;

    private final ObserverList<Runnable> mObservers = new ObserverList<>();

    @IntDef({VerificationStatus.PENDING, VerificationStatus.SUCCESS, VerificationStatus.FAILURE})
    @Retention(RetentionPolicy.SOURCE)
    public @interface VerificationStatus {
        int PENDING = 0;
        int SUCCESS = 1;
        int FAILURE = 2;
    }

    /** Represents the verification state of currently viewed web page. */
    public static class VerificationState {
        public final String scope;
        public final String url;
        @VerificationStatus public final int status;

        public VerificationState(String scope, String url, @VerificationStatus int status) {
            this.scope = scope;
            this.url = url;
            this.status = status;
        }
    }

    /** A {@link TabObserver} that checks whether we are on a verified page on navigation. */
    private final CustomTabTabObserver mVerifyOnPageLoadObserver =
            new CustomTabTabObserver() {
                @Override
                public void onAttachedToInitialTab(Tab tab) {
                    if (mNativeInitialized) {
                        verifyInitialTab(tab);
                        return;
                    }
                    // A live WebContents guarantees native is initialized, so verify an
                    // already-committed document immediately rather than waiting for
                    // onFinishNativeInitialization().
                    if (tab.getWebContents() == null) return;
                    String currentUrl = getCurrentCommittedUrl(tab);
                    if (currentUrl != null) {
                        verify(currentUrl);
                    }
                }

                @Override
                public void onDidFinishNavigationInPrimaryMainFrame(
                        Tab tab, NavigationHandle navigation) {
                    if (!navigation.hasCommitted() || navigation.isSameDocument()) return;
                    GURL url = navigation.getUrl();
                    verify(GURL.isEmptyOrInvalid(url) ? "" : url.getSpec());
                }

                @Override
                public void onObservingDifferentTab(Tab tab) {
                    // When a link with target="_blank" is followed and the user navigates back, we
                    // don't get the onDidFinishNavigation event (because the original page wasn't
                    // navigated away from, it was only ever hidden). https://crbug.com/41446974
                    mObservedDifferentTab = true;
                    if (isTabOrWebContentsDestroyed(tab)) return;
                    String currentUrl = getCurrentCommittedUrl(tab);
                    verify(currentUrl != null ? currentUrl : "");
                }
            };

    public CurrentPageVerifier(
            CustomTabActivityTabProvider customTabActivityTabProvider,
            BrowserServicesIntentDataProvider intentDataProvider,
            Verifier verifier,
            TabObserverRegistrar tabObserverRegistrar,
            ActivityLifecycleDispatcher lifecycleDispatcher) {
        mTabProvider = customTabActivityTabProvider;
        mIntentDataProvider = intentDataProvider;
        mDelegate = verifier;

        lifecycleDispatcher.register(this);
        tabObserverRegistrar.registerActivityTabObserver(mVerifyOnPageLoadObserver);
    }

    /**
     * @return the {@link VerificationState} of the page we are currently on. Since verification may
     *     require native, may return null before native is loaded.
     */
    public @Nullable VerificationState getState() {
        return mState;
    }

    public void addVerificationObserver(Runnable observer) {
        mObservers.addObserver(observer);
    }

    public void removeVerificationObserver(Runnable observer) {
        mObservers.removeObserver(observer);
    }

    @Override
    public void onDestroy() {
        mDestroyed = true;
        mObservers.clear();
    }

    @Override
    public void onFinishNativeInitialization() {
        if (mDestroyed) return;
        mNativeInitialized = true;
        // Re-verify even if onAttachedToInitialTab() already ran so observers registered after
        // initial tab attachment receive the current state; ChromeOriginVerifier deduplicates
        // in-flight requests for the same origin.
        verifyInitialTab(mTabProvider.getTab());
    }

    /**
     * Verifies the initial tab's committed URL when present, falling back to the launch intent URL
     * only before a document commits and when the activity will load that intent URL.
     */
    private void verifyInitialTab(@Nullable Tab tab) {
        if (isTabOrWebContentsDestroyed(tab)) return;
        String currentUrl = getCurrentCommittedUrl(tab);
        if (currentUrl != null) {
            verify(currentUrl);
            return;
        }
        String intentUrl = willLoadInitialIntentUrl() ? mIntentDataProvider.getUrlToLoad() : null;
        verify(intentUrl != null ? intentUrl : "");
    }

    /** Perform verification for the given page. */
    private void verify(String url) {
        if (mDestroyed) return;
        int verificationId = ++mVerificationId;
        Promise<Boolean> result = mDelegate.verify(url);
        String scope = mDelegate.getVerifiedScope(url);

        if (result.isFulfilled()) {
            updateState(scope, url, statusFromBoolean(result.getResult()));
        } else {
            updateState(scope, url, VerificationStatus.PENDING);
            result.then(
                    verified -> {
                        onVerificationResult(verificationId, scope, url, verified);
                    });
        }
    }

    /**
     * Is called as a result of a verification request to OriginVerifier. Is not called if the
     * client called |validateRelationship| before launching the TWA and we found that verification
     * in the cache.
     */
    private void onVerificationResult(
            int verificationId, String scope, String verifiedUrl, boolean verified) {
        if (mDestroyed || verificationId != mVerificationId) return;

        Tab tab = mTabProvider.getTab();
        if (tab == null || isTabOrWebContentsDestroyed(tab)) return;

        String currentUrl = getCurrentCommittedUrl(tab);
        if (currentUrl == null) {
            if (willLoadInitialIntentUrl()) {
                updateState(scope, verifiedUrl, statusFromBoolean(verified));
            } else {
                updateState(mDelegate.getVerifiedScope(""), "", VerificationStatus.FAILURE);
            }
            return;
        }

        if (scope.equals(mDelegate.getVerifiedScope(currentUrl))) {
            updateState(scope, currentUrl, statusFromBoolean(verified));
        } else {
            // Re-verify the committed URL if its scope no longer matches the active request, so
            // verification state does not remain pending for a previous scope.
            verify(currentUrl);
        }
    }

    private boolean willLoadInitialIntentUrl() {
        if (mObservedDifferentTab) return false;
        if (mTabProvider.getInitialTabCreationMode() == TabCreationMode.RESTORED) return false;
        Intent intent = mIntentDataProvider.getIntent();
        return intent == null
                || !IntentUtils.safeGetBooleanExtra(
                        intent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false);
    }

    private void updateState(String scope, String url, @VerificationStatus int status) {
        mState = new VerificationState(scope, url, status);
        for (Runnable observer : mObservers) {
            observer.run();
        }
    }

    private static boolean isTabOrWebContentsDestroyed(@Nullable Tab tab) {
        if (tab == null) return false;
        if (tab.isDestroyed()) return true;
        WebContents webContents = tab.getWebContents();
        return webContents != null && webContents.isDestroyed();
    }

    /**
     * Returns the tab's committed URL when available, or {@code null} if no valid URL is present.
     * Uses {@link WebContents#getLastCommittedUrl()} instead of {@link Tab#getUrl()} when a live
     * {@link WebContents} exists so uncommitted navigations do not override the displayed document.
     */
    private static @Nullable String getCurrentCommittedUrl(@Nullable Tab tab) {
        if (tab == null || isTabOrWebContentsDestroyed(tab)) return null;
        WebContents webContents = tab.getWebContents();
        GURL url = webContents != null ? webContents.getLastCommittedUrl() : tab.getUrl();
        return GURL.isEmptyOrInvalid(url) ? null : url.getSpec();
    }

    private static @VerificationStatus int statusFromBoolean(boolean success) {
        return success ? VerificationStatus.SUCCESS : VerificationStatus.FAILURE;
    }
}
