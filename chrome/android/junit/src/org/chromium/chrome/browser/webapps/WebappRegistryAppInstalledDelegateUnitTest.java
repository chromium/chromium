// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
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

    /** Callbacks of the install-state queries sent to mWebappRegistry, in order. */
    private final List<Callback<Boolean>> mInstallQueries = new ArrayList<>();

    private WebappRegistryAppInstalledDelegate mDelegate;

    /** Sets up {@link #mDelegate} on a mock {@link WebappRegistry}. */
    private void setUpDelegateWithMockRegistry() {
        WebappRegistry.setInstanceForTests(mWebappRegistry);
        // By default every URL is its own key. Tests override keys with setInstallStateKey().
        when(mWebappRegistry.getAppInstallStateKeyForUrl(any()))
                .thenAnswer(invocation -> ((GURL) invocation.getArgument(0)).getSpec());
        doAnswer(
                        invocation -> {
                            mInstallQueries.add(invocation.getArgument(1));
                            return null;
                        })
                .when(mWebappRegistry)
                .queryIsAppInstalledForUrl(any(), any());
        navigateTabTo(JUnitTestGURLs.URL_1);
        mDelegate = new WebappRegistryAppInstalledDelegate();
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
    public void testRealWebappRegistry() {
        // A fresh real registry with no WebAPKs. The TWA override returns before any
        // PackageManager call on the worker.
        WebappRegistry.refreshSharedPrefsForTesting();
        RobolectricUtil.runAllBackgroundAndUi();
        TwaValidator.setTwaInstalledOverrideForTesting(true);
        navigateTabTo(JUnitTestGURLs.EXAMPLE_URL);
        WebappRegistryAppInstalledDelegate delegate = new WebappRegistryAppInstalledDelegate();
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
