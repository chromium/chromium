// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.browserservices.TwaValidator;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider.AppInstallState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link WebappRegistryAppInstalledDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebappRegistryAppInstalledDelegateUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebappRegistry mWebappRegistry;
    @Mock private Tab mTab;
    @Mock private Runnable mObserver;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;

    /** Callbacks of the install-state queries sent to mWebappRegistry, in order. */
    private final List<Callback<Boolean>> mInstallQueries = new ArrayList<>();

    /** What mWebappRegistry.areStoragesLoaded() returns. */
    private boolean mAreStoragesLoaded = true;

    private WebappRegistryAppInstalledDelegate mDelegate;

    /** Sets up {@link #mDelegate} on a mock {@link WebappRegistry}. */
    private void setUpDelegateWithMockRegistry() {
        WebappRegistry.setInstanceForTests(mWebappRegistry);
        when(mWebappRegistry.areStoragesLoaded()).thenAnswer(invocation -> mAreStoragesLoaded);
        // By default every URL is its own key. Tests override keys with setInstallStateKey().
        when(mWebappRegistry.getAppInstallStateKeyForUrl(any()))
                .thenAnswer(invocation -> ((GURL) invocation.getArgument(0)).getSpec());
        // Lenient, because no query starts when the key is null.
        lenient()
                .doAnswer(
                        invocation -> {
                            mInstallQueries.add(invocation.getArgument(1));
                            return null;
                        })
                .when(mWebappRegistry)
                .queryIsAppInstalledForUrl(any(), any());
        navigateTabTo(JUnitTestGURLs.URL_1);
        mDelegate = new WebappRegistryAppInstalledDelegate(mActivityLifecycleDispatcher);
        mDelegate.addObserver(mObserver);
    }

    private void navigateTabTo(GURL url) {
        // No WebContents, so WebappRegistry.getManifestIdOrUrl() falls back to the URL (no JNI).
        when(mTab.getUrl()).thenReturn(url);
    }

    private void setInstallStateKey(GURL url, String key) {
        when(mWebappRegistry.getAppInstallStateKeyForUrl(url)).thenReturn(key);
    }

    private @AppInstallState int getInstallState() {
        return mDelegate.getAppInstallState(mTab);
    }

    private void resolveInstallQuery(int index, boolean isInstalled) {
        mInstallQueries.get(index).onResult(isInstalled);
    }

    @Test
    public void testMissReturnsUnknownAndQueriesOnceAsync() {
        setUpDelegateWithMockRegistry();
        assertEquals(AppInstallState.NOT_INSTALLED, mDelegate.getAppInstallState(null));
        assertEquals(AppInstallState.UNKNOWN, getInstallState());
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // In flight: no new query.
        verify(mWebappRegistry).queryIsAppInstalledForUrl(eq(JUnitTestGURLs.URL_1), any());
        verify(mWebappRegistry, never()).isAppInstalledForUrl(any()); // No sync IPC.
        verify(mObserver, never()).run();

        resolveInstallQuery(0, false);
        verify(mObserver).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        // Same key, e.g. same origin and same in-scope WebAPKs: a hit. Answers can still differ
        // within a key, so the new URL is queried once, and the state is kept until the result.
        GURL sameKeyUrl = JUnitTestGURLs.URL_1_WITH_PATH;
        setInstallStateKey(sameKeyUrl, JUnitTestGURLs.URL_1.getSpec());
        navigateTabTo(sameKeyUrl);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // In flight: no new query.
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testNullKeyNotInstalledWithoutQuery() {
        setUpDelegateWithMockRegistry();
        setInstallStateKey(JUnitTestGURLs.NTP_URL, null);
        navigateTabTo(JUnitTestGURLs.NTP_URL);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertTrue(mInstallQueries.isEmpty());
    }

    @Test
    public void testTwoSlotsKeepCurrentAndPreviousKeys() {
        setUpDelegateWithMockRegistry();
        getInstallState(); // Query 0: URL_1.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState(); // Query 1: URL_2.
        navigateTabTo(JUnitTestGURLs.URL_3);
        getInstallState(); // Query 2: URL_3. Slots: URL_3 (current), URL_2. URL_1 is evicted.

        resolveInstallQuery(2, true); // URL_3: notifies.
        resolveInstallQuery(1, false); // URL_2 is kept. It is not current, so no notification.
        resolveInstallQuery(0, true); // URL_1 was evicted: dropped.
        verify(mObserver, times(1)).run();
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        navigateTabTo(JUnitTestGURLs.URL_2);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // Hit: no new query.
        assertEquals(3, mInstallQueries.size());
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Miss: query 3.
        assertEquals(4, mInstallQueries.size());
    }

    @Test
    public void testLateResultAfterMoveToCurrentNotifies() {
        setUpDelegateWithMockRegistry();
        getInstallState(); // Query 0: URL_1.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState(); // Query 1: URL_2. Slots: URL_2 (current), URL_1.
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Hit: slots swap, no query.
        assertEquals(2, mInstallQueries.size());

        resolveInstallQuery(0, true); // URL_1 moved from previous to current: applies, notifies.
        verify(mObserver, times(1)).run();
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        resolveInstallQuery(1, false); // URL_2 is now previous: applies, no notification.
        verify(mObserver, times(1)).run();
        navigateTabTo(JUnitTestGURLs.URL_2);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testOriginsChangedKeepsValuesWhileRefreshing() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, true); // URL_1: INSTALLED. Notify 1.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState();
        resolveInstallQuery(1, false); // URL_2: NOT_INSTALLED, button shown. Notify 2.

        // An app for another site is registered: the button on URL_2 must not blink.
        mDelegate.onOriginsWithInstalledAppChanged(); // Notify 3.
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // Kept. Query 2.
        resolveInstallQuery(2, false); // Same value: no notification.
        verify(mObserver, times(3)).run();

        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.INSTALLED, getInstallState()); // Kept. Query 3.
        mDelegate.onOriginsWithInstalledAppChanged(); // Notify 4. Query 3 is outdated.
        assertEquals(AppInstallState.INSTALLED, getInstallState()); // Query 4.
        resolveInstallQuery(3, false); // Dropped, and does not allow a duplicate of query 4.
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        assertEquals(5, mInstallQueries.size());
        resolveInstallQuery(4, false); // Uninstalled: the value changed, so it notifies.
        verify(mObserver, times(5)).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
    }

    @Test
    public void testOtherAppInstallEventsKeepState() {
        setUpDelegateWithMockRegistry();
        // Like LocationBarMediator, read the state again on each notification.
        List<Integer> seenStates = new ArrayList<>();
        mDelegate.addObserver(() -> seenStates.add(getInstallState()));
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED, the button shows.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState();
        resolveInstallQuery(1, false); // URL_2: NOT_INSTALLED. Slots: URL_2 (current), URL_1.
        seenStates.clear();

        // Another tab installs, uninstalls or verifies an app of another site. The keys of URL_1
        // and URL_2 do not change, and their manifest ids are not pending.
        mDelegate.onPendingAppInstallStatusChanged(); // Its install starts or ends.
        mDelegate.onOriginsWithInstalledAppChanged(); // It is registered or uninstalled.

        // Each read gave NOT_INSTALLED, so the button never changed its visibility.
        assertEquals(
                List.of(AppInstallState.NOT_INSTALLED, AppInstallState.NOT_INSTALLED), seenStates);
        // Only the origins notification starts a query.
        assertEquals(3, mInstallQueries.size());
        // The new result has the same value, so it does not notify.
        resolveInstallQuery(2, false);
        assertEquals(2, seenStates.size());
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // The previous slot too.
    }

    @Test
    public void testOtherAppInstallOnSameKeyKeepsState() {
        setUpDelegateWithMockRegistry();
        List<Integer> seenStates = new ArrayList<>();
        mDelegate.addObserver(() -> seenStates.add(getInstallState()));
        // Apps A and B are on one origin and share a key. Neither is installed. The mock tab has
        // no WebContents, so the manifest ids are the URLs.
        String manifestIdA = JUnitTestGURLs.URL_1.getSpec();
        String manifestIdB = JUnitTestGURLs.URL_1_WITH_PATH.getSpec();
        setInstallStateKey(JUnitTestGURLs.URL_1_WITH_PATH, manifestIdA);
        getInstallState();
        resolveInstallQuery(0, false); // A: NOT_INSTALLED.

        // A starts to install, then the tab shows B.
        when(mWebappRegistry.isWebApkPending(manifestIdA)).thenReturn(true);
        mDelegate.onPendingAppInstallStatusChanged(); // A: PENDING_INSTALL.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        when(mWebappRegistry.isWebApkPending(manifestIdB)).thenReturn(false);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // A hit. Query 1: B.
        seenStates.clear();

        mDelegate.onPendingAppInstallStatusChanged(); // A: installWebApkAsync().
        mDelegate.onOriginsWithInstalledAppChanged(); // Another app changes. Query 2.
        when(mWebappRegistry.isWebApkPending(manifestIdA)).thenReturn(false);
        mDelegate.onPendingAppInstallStatusChanged(); // A's install fails.

        // B's install button never hides.
        assertEquals(
                List.of(
                        AppInstallState.NOT_INSTALLED,
                        AppInstallState.NOT_INSTALLED,
                        AppInstallState.NOT_INSTALLED),
                seenStates);
        assertEquals(3, mInstallQueries.size());
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // A failed: shown.
    }

    @Test
    public void testSameAppInstallSuccessNeverShowsAgain() {
        setUpDelegateWithMockRegistry();
        List<Integer> seenStates = new ArrayList<>();
        mDelegate.addObserver(() -> seenStates.add(getInstallState()));
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED, the button shows.
        seenStates.clear();

        // This tab or another tab installs the app of URL_1. The mock tab has no WebContents, so
        // its manifest id is the URL.
        String manifestId = JUnitTestGURLs.URL_1.getSpec();
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(true);
        mDelegate.onPendingAppInstallStatusChanged();
        mDelegate.onPendingAppInstallStatusChanged();
        // register() adds the WebAPK, with its scope, before it notifies: the key changes.
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com|0|org.chromium.webapk.one");
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(false);
        mDelegate.onPendingAppInstallStatusChanged();
        mDelegate.onPendingAppInstallStatusChanged();
        mDelegate.onOriginsWithInstalledAppChanged();
        resolveInstallQuery(mInstallQueries.size() - 1, true);

        // Hidden from the start of the install. Never NOT_INSTALLED again, so no show-then-hide.
        assertEquals(
                List.of(
                        AppInstallState.PENDING_INSTALL,
                        AppInstallState.PENDING_INSTALL,
                        AppInstallState.UNKNOWN,
                        AppInstallState.UNKNOWN,
                        AppInstallState.UNKNOWN,
                        AppInstallState.INSTALLED),
                seenStates);
        // The first query, one for the new key, and one after the origins notification.
        assertEquals(3, mInstallQueries.size());
    }

    @Test
    public void testSameAppInstallFailureShowsAfterOneQuery() {
        setUpDelegateWithMockRegistry();
        List<Integer> seenStates = new ArrayList<>();
        mDelegate.addObserver(() -> seenStates.add(getInstallState()));
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED, the button shows.
        seenStates.clear();

        String manifestId = JUnitTestGURLs.URL_1.getSpec();
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(true);
        mDelegate.onPendingAppInstallStatusChanged(); // Start: registerPending().
        mDelegate.onPendingAppInstallStatusChanged(); // Start: installWebApkAsync().
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(false);
        mDelegate.onPendingAppInstallStatusChanged(); // Failure. Query 1.
        resolveInstallQuery(1, false);

        // Hidden while pending and for one query, then shown: one visibility change.
        assertEquals(
                List.of(
                        AppInstallState.PENDING_INSTALL,
                        AppInstallState.PENDING_INSTALL,
                        AppInstallState.UNKNOWN,
                        AppInstallState.NOT_INSTALLED),
                seenStates);
        assertEquals(2, mInstallQueries.size()); // No query while the install is pending.
    }

    @Test
    public void testInstallEndWithSameKeyForgetsNotInstalled() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED.

        // The omnibox has focus, so nothing reads the state during the install. The install ends
        // and the key does not change, e.g. a re-install after a missed uninstall broadcast.
        String manifestId = JUnitTestGURLs.URL_1.getSpec();
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(true);
        mDelegate.onPendingAppInstallStatusChanged();
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(false);
        mDelegate.onPendingAppInstallStatusChanged();
        mDelegate.onOriginsWithInstalledAppChanged();

        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Not stale. Query 1.
        resolveInstallQuery(1, true);
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testInstallEndInPreviousSlotForgetsNotInstalled() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState(); // Query 1: URL_2. URL_1 is now the previous entry.
        // Another app changes: both entries are replaced, and the copies keep their manifest ids.
        mDelegate.onOriginsWithInstalledAppChanged();

        // The app of URL_1 installs in another tab while nothing reads the state. The install ends
        // and the key does not change, e.g. a re-install after a missed uninstall broadcast.
        String manifestId = JUnitTestGURLs.URL_1.getSpec();
        when(mWebappRegistry.isWebApkPending(JUnitTestGURLs.URL_2.getSpec())).thenReturn(false);
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(true);
        mDelegate.onPendingAppInstallStatusChanged(); // Marks the previous entry.
        when(mWebappRegistry.isWebApkPending(manifestId)).thenReturn(false);
        mDelegate.onPendingAppInstallStatusChanged();
        mDelegate.onOriginsWithInstalledAppChanged();

        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Not stale. Query 2.
        resolveInstallQuery(2, true);
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        assertEquals(3, mInstallQueries.size());
    }

    @Test
    public void testOriginsChangedForgetsNotInstalledReadWhilePending() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED.
        when(mWebappRegistry.isWebApkPending(JUnitTestGURLs.URL_1.getSpec())).thenReturn(true);
        assertEquals(AppInstallState.PENDING_INSTALL, getInstallState()); // Marks the entry.
        navigateTabTo(JUnitTestGURLs.URL_2);
        when(mWebappRegistry.isWebApkPending(JUnitTestGURLs.URL_2.getSpec())).thenReturn(false);
        getInstallState();
        resolveInstallQuery(1, false); // URL_2: NOT_INSTALLED, not marked.

        // Only an origins notification arrives.
        when(mWebappRegistry.isWebApkPending(JUnitTestGURLs.URL_1.getSpec())).thenReturn(false);
        mDelegate.onOriginsWithInstalledAppChanged();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // No blink. Query 2.
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Marked: forgotten. Query 3.
        resolveInstallQuery(3, true);
        assertEquals(AppInstallState.INSTALLED, getInstallState());
    }

    @Test
    public void testDoubleInvalidationDropsInFlightResults() {
        setUpDelegateWithMockRegistry();
        getInstallState(); // Query 0: URL_1.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState(); // Query 1: URL_2.
        mDelegate.onOriginsWithInstalledAppChanged(); // Notify 1.
        mDelegate.onOriginsWithInstalledAppChanged(); // Notify 2.

        resolveInstallQuery(0, true); // Both entries were replaced: dropped.
        resolveInstallQuery(1, true);
        verify(mObserver, times(2)).run();
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Query 2: URL_2.
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Query 3: URL_1.
        assertEquals(4, mInstallQueries.size());
        resolveInstallQuery(3, true);
        verify(mObserver, times(3)).run();
        assertEquals(AppInstallState.INSTALLED, getInstallState());
    }

    @Test
    public void testKeyChangeHidesButtonUntilKnown() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED.
        // A WebAPK that covers URL_1 is registered, or a TWA is verified for its origin. The key
        // changes before the notification.
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com|1|org.chromium.webapk.a");
        mDelegate.onOriginsWithInstalledAppChanged();
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Miss: query 1.
        resolveInstallQuery(1, true);
        assertEquals(AppInstallState.INSTALLED, getInstallState());
    }

    @Test
    public void testPendingInstallPrecedence() {
        setUpDelegateWithMockRegistry();
        when(mWebappRegistry.isWebApkPending(JUnitTestGURLs.URL_1.getSpec())).thenReturn(true);
        assertEquals(AppInstallState.PENDING_INSTALL, getInstallState()); // Beats UNKNOWN.
        resolveInstallQuery(0, false);
        assertEquals(AppInstallState.PENDING_INSTALL, getInstallState()); // Beats NOT_INSTALLED.
        mDelegate.onOriginsWithInstalledAppChanged(); // NOT_INSTALLED becomes UNKNOWN.
        getInstallState(); // Query 1.
        resolveInstallQuery(1, true);
        assertEquals(AppInstallState.INSTALLED, getInstallState()); // Beats PENDING_INSTALL.
    }

    @Test
    public void testDestroyUnregistersAndIgnoresLateResults() {
        setUpDelegateWithMockRegistry();
        verify(mWebappRegistry).registerObserver(mDelegate);
        verify(mActivityLifecycleDispatcher).register(mDelegate);
        getInstallState(); // Query 0.
        mDelegate.destroy();
        verify(mWebappRegistry).unregisterObserver(mDelegate);
        verify(mActivityLifecycleDispatcher).unregister(mDelegate);
        resolveInstallQuery(0, true); // Late result: ignored.
        verify(mObserver, never()).run();
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // The state did not change.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState();
        assertEquals(1, mInstallQueries.size()); // No query after destroy().
    }

    @Test
    public void testSameKeyNewUrlQueriesAgainWithoutBlink() {
        setUpDelegateWithMockRegistry();
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com");
        setInstallStateKey(JUnitTestGURLs.URL_1_WITH_PATH, "https://www.one.com");
        getInstallState();
        resolveInstallQuery(0, false);
        verify(mObserver).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(1, mInstallQueries.size()); // No new query for the same URL.

        // E.g. a TWA whose intent filters cover only this path of the origin.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // Kept: no blink.
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(2, mInstallQueries.size());
        verify(mWebappRegistry)
                .queryIsAppInstalledForUrl(eq(JUnitTestGURLs.URL_1_WITH_PATH), any());
        verify(mObserver).run(); // No notification while the query is in progress.

        resolveInstallQuery(1, true);
        verify(mObserver, times(2)).run();
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testSameKeyNewUrlWaitsForEarlierResult() {
        setUpDelegateWithMockRegistry();
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com");
        setInstallStateKey(JUnitTestGURLs.URL_1_WITH_PATH, "https://www.one.com");
        getInstallState(); // Query 0: URL_1.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        assertEquals(AppInstallState.UNKNOWN, getInstallState());
        assertEquals(1, mInstallQueries.size()); // At most one query in progress.

        // The result for URL_1 is dropped, and URL_1_WITH_PATH is queried without another read.
        resolveInstallQuery(0, true);
        verify(mObserver, never()).run();
        assertEquals(2, mInstallQueries.size());
        verify(mWebappRegistry)
                .queryIsAppInstalledForUrl(eq(JUnitTestGURLs.URL_1_WITH_PATH), any());
        assertEquals(AppInstallState.UNKNOWN, getInstallState());

        resolveInstallQuery(1, false);
        verify(mObserver).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testSameKeyResultForUrlNoLongerShownIsDropped() {
        setUpDelegateWithMockRegistry();
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com");
        setInstallStateKey(JUnitTestGURLs.URL_1_WITH_PATH, "https://www.one.com");
        List<Integer> seenStates = new ArrayList<>();
        mDelegate.addObserver(() -> seenStates.add(getInstallState()));
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED, the button shows.

        // A TWA covers only URL_1_WITH_PATH. The tab goes there and back before the result.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // Query 1.
        navigateTabTo(JUnitTestGURLs.URL_1);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        resolveInstallQuery(1, true); // For URL_1_WITH_PATH: dropped. Query 2: URL_1.
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        resolveInstallQuery(2, false);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());

        // The button never hides.
        assertEquals(List.of(AppInstallState.NOT_INSTALLED), seenStates);
        assertEquals(3, mInstallQueries.size());
        verify(mWebappRegistry, times(2))
                .queryIsAppInstalledForUrl(eq(JUnitTestGURLs.URL_1), any());
    }

    @Test
    public void testSameKeyBackToQueriedUrlBeforeResult() {
        setUpDelegateWithMockRegistry();
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com");
        setInstallStateKey(JUnitTestGURLs.URL_1_WITH_PATH, "https://www.one.com");
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED. Notify 1.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        getInstallState(); // Query 1: URL_1_WITH_PATH.
        resolveInstallQuery(1, false);
        navigateTabTo(JUnitTestGURLs.URL_1);
        getInstallState(); // Query 2: URL_1.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        getInstallState();
        navigateTabTo(JUnitTestGURLs.URL_1);
        getInstallState();

        // URL_1 is shown again: the result applies and notifies. E.g. a TWA for URL_1 was
        // installed from Play, which only the new query sees.
        resolveInstallQuery(2, true);
        verify(mObserver, times(2)).run();
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        assertEquals(3, mInstallQueries.size());
    }

    @Test
    public void testSameKeyResultInPreviousSlotIsDropped() {
        setUpDelegateWithMockRegistry();
        setInstallStateKey(JUnitTestGURLs.URL_1, "https://www.one.com");
        setInstallStateKey(JUnitTestGURLs.URL_1_WITH_PATH, "https://www.one.com");
        getInstallState(); // Query 0: URL_1.
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        getInstallState(); // In progress: no query.
        navigateTabTo(JUnitTestGURLs.URL_2);
        getInstallState(); // Query 1: URL_2. The entry of URL_1 is now the previous entry.

        resolveInstallQuery(0, true); // URL_1_WITH_PATH was read last: dropped.
        verify(mObserver, never()).run();
        assertEquals(2, mInstallQueries.size());
        navigateTabTo(JUnitTestGURLs.URL_1_WITH_PATH);
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Query 2.
        assertEquals(3, mInstallQueries.size());
        verify(mWebappRegistry)
                .queryIsAppInstalledForUrl(eq(JUnitTestGURLs.URL_1_WITH_PATH), any());
    }

    @Test
    public void testTopResumedQueriesAgainWithoutBlink() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, false); // URL_1: NOT_INSTALLED, the button shows. Notify 1.

        // The user installs the TWA from Play, then returns to Chrome.
        mDelegate.onTopResumedActivityChangedWithNative(false);
        mDelegate.onTopResumedActivityChangedWithNative(true); // Notify 2.
        verify(mObserver, times(2)).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // Kept. Query 1.
        assertEquals(2, mInstallQueries.size());

        resolveInstallQuery(1, true); // Notify 3.
        verify(mObserver, times(3)).run();
        assertEquals(AppInstallState.INSTALLED, getInstallState());
    }

    @Test
    public void testTopResumedSeesUninstallOfUnverifiedTwa() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, true); // URL_1: INSTALLED, the button hides.

        // The user uninstalls a TWA that Chrome never verified. No broadcast reaches Chrome.
        mDelegate.onTopResumedActivityChangedWithNative(true);
        assertEquals(AppInstallState.INSTALLED, getInstallState()); // Kept. Query 1.
        resolveInstallQuery(1, false);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
    }

    @Test
    public void testTopResumedDropsEarlierResult() {
        setUpDelegateWithMockRegistry();
        getInstallState(); // Query 0 starts before the user leaves Chrome.
        mDelegate.onTopResumedActivityChangedWithNative(true); // Notify 1.

        resolveInstallQuery(0, true); // Dropped: it can be from before the change.
        verify(mObserver).run();
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Query 1.
        resolveInstallQuery(1, false);
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testTopResumedLossDoesNothing() {
        setUpDelegateWithMockRegistry();
        getInstallState();
        resolveInstallQuery(0, false); // Notify 1.

        mDelegate.onTopResumedActivityChangedWithNative(false);
        verify(mObserver).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState());
        assertEquals(1, mInstallQueries.size());
    }

    @Test
    public void testTopResumedDoesNothingUntilQueried() {
        setUpDelegateWithMockRegistry();
        // E.g. on phones, or at the first top-resumed change after startup.
        mDelegate.onTopResumedActivityChangedWithNative(true);
        getInstallState();
        resolveInstallQuery(0, false); // Notify 1.

        mDelegate.onTopResumedActivityChangedWithNative(true); // Notify 2.
        // No read in between, e.g. on pages that cannot show the install button.
        mDelegate.onTopResumedActivityChangedWithNative(true);
        verify(mObserver, times(2)).run();
        assertEquals(AppInstallState.NOT_INSTALLED, getInstallState()); // Kept. Query 1.
        assertEquals(2, mInstallQueries.size());
    }

    @Test
    public void testUnknownWithoutQueryUntilStoragesLoad() {
        setUpDelegateWithMockRegistry();
        // A cold start: the WebAPK storages load on demand or in deferred startup.
        mAreStoragesLoaded = false;
        assertEquals(AppInstallState.UNKNOWN, getInstallState());
        assertEquals(AppInstallState.UNKNOWN, getInstallState());
        verify(mWebappRegistry, never()).getAppInstallStateKeyForUrl(any());
        assertTrue(mInstallQueries.isEmpty());
        // Each read asks the registry to start the load, which starts it only once.
        verify(mWebappRegistry, times(2)).loadStoragesAsync();
        // A warm-up for one id notifies before the full load. Reads still return UNKNOWN.
        mDelegate.onOriginsWithInstalledAppChanged();
        verify(mObserver, never()).run();

        // The end of the first full load notifies the registry observers.
        mAreStoragesLoaded = true;
        mDelegate.onOriginsWithInstalledAppChanged();
        // No read in between, e.g. while the omnibox is focused.
        mDelegate.onOriginsWithInstalledAppChanged();
        verify(mObserver).run();
        assertEquals(AppInstallState.UNKNOWN, getInstallState()); // Query 0.
        assertEquals(1, mInstallQueries.size());
        resolveInstallQuery(0, true);
        assertEquals(AppInstallState.INSTALLED, getInstallState());
        assertEquals(1, mInstallQueries.size());
    }

    @Test
    public void testStoragesLoadWithoutReadDoesNotNotify() {
        setUpDelegateWithMockRegistry();
        // E.g. on phones, or on pages that cannot show the install button: nothing reads.
        mAreStoragesLoaded = false;
        mDelegate.onOriginsWithInstalledAppChanged(); // A warm-up for one id.
        mAreStoragesLoaded = true;
        mDelegate.onOriginsWithInstalledAppChanged(); // The end of the first full load.
        mDelegate.onOriginsWithInstalledAppChanged(); // An app changes later.
        verify(mObserver, never()).run();

        // Nothing is lost: the first read queries.
        assertEquals(AppInstallState.UNKNOWN, getInstallState());
        assertEquals(1, mInstallQueries.size());
    }

    @Test
    public void testRealWebappRegistryColdStart() {
        // A real registry before its load in deferred startup.
        WebappRegistry.resetWithoutLoadingForTesting();
        TwaValidator.setTwaInstalledOverrideForTesting(true);
        navigateTabTo(JUnitTestGURLs.EXAMPLE_URL);
        WebappRegistryAppInstalledDelegate delegate =
                new WebappRegistryAppInstalledDelegate(mActivityLifecycleDispatcher);
        delegate.addObserver(mObserver);
        // The first read starts the load off the UI thread, before deferred startup.
        assertEquals(AppInstallState.UNKNOWN, delegate.getAppInstallState(mTab));
        assertEquals(AppInstallState.UNKNOWN, delegate.getAppInstallState(mTab));
        verify(mObserver, never()).run();
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mObserver).run(); // The first full load notifies, also with no web apps.

        // The load in deferred startup comes later. It loads nothing new, so it does not notify.
        WebappRegistry.warmUpSharedPrefs();
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mObserver).run();

        assertEquals(AppInstallState.UNKNOWN, delegate.getAppInstallState(mTab)); // The query.
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mObserver, times(2)).run();
        assertEquals(AppInstallState.INSTALLED, delegate.getAppInstallState(mTab));
        delegate.destroy();
    }

    @Test
    public void testRealWebappRegistry() {
        // A fresh real registry with no WebAPKs. The TWA override returns before any
        // PackageManager call on the worker.
        WebappRegistry.refreshSharedPrefsForTesting();
        RobolectricUtil.runAllBackgroundAndUi();
        TwaValidator.setTwaInstalledOverrideForTesting(true);
        navigateTabTo(JUnitTestGURLs.EXAMPLE_URL);
        WebappRegistryAppInstalledDelegate delegate =
                new WebappRegistryAppInstalledDelegate(mActivityLifecycleDispatcher);
        delegate.addObserver(mObserver);

        assertEquals(AppInstallState.UNKNOWN, delegate.getAppInstallState(mTab));
        RobolectricUtil.runAllBackgroundAndUi(); // The worker query, then the UI reply.
        verify(mObserver).run();
        assertEquals(AppInstallState.INSTALLED, delegate.getAppInstallState(mTab));

        // A real registry notification keeps the value while the entry is queried again.
        TwaValidator.setTwaInstalledOverrideForTesting(false);
        WebappRegistry.getInstance().notifyOriginsWithInstalledAppChanged();
        assertEquals(AppInstallState.INSTALLED, delegate.getAppInstallState(mTab));
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mObserver, times(3)).run(); // Result, notification, changed result.
        assertEquals(AppInstallState.NOT_INSTALLED, delegate.getAppInstallState(mTab));

        // Another tab installs an app of another site, through the real registry methods.
        List<Integer> seenStates = new ArrayList<>();
        delegate.addObserver(() -> seenStates.add(delegate.getAppInstallState(mTab)));
        String otherManifestId = JUnitTestGURLs.URL_1.getSpec();
        WebappRegistry registry = WebappRegistry.getInstance();
        registry.registerPendingWebApk(
                otherManifestId, WebappRegistry.PENDING_PACKAGE_NAME_PLACEHOLDER);
        registry.registerPendingWebApk(otherManifestId, "org.chromium.webapk.one");
        registry.removePendingWebApk(otherManifestId);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(
                List.of(
                        AppInstallState.NOT_INSTALLED,
                        AppInstallState.NOT_INSTALLED,
                        AppInstallState.NOT_INSTALLED),
                seenStates);
        verify(mObserver, times(6)).run(); // 3 notifications, no result notification.

        delegate.destroy();
        registry.notifyOriginsWithInstalledAppChanged();
        verify(mObserver, times(6)).run();
    }
}
