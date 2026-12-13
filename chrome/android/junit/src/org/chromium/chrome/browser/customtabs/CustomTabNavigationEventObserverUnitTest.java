// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import androidx.browser.customtabs.CustomTabsCallback;
import androidx.browser.customtabs.CustomTabsSessionToken;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.net.NetError;
import org.chromium.url.GURL;

/** Tests for some parts of {@link CustomTabNavigationEventObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabNavigationEventObserverUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private CustomTabsConnection mConnection;
    @Mock private Tab mTab;
    @Mock private Tab mPlaceholderTab;

    private final SessionHolder mSessionHolder =
            SessionHolder.of(CustomTabsSessionToken.createMockSessionTokenForTesting());

    @Before
    public void setup() {
        CustomTabsConnection.setInstanceForTesting(mConnection);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_REPORT_PRERENDER_EVENTS)
    public void histogramAndfilteredErrorCodes() {
        CustomTabNavigationEventObserver observer =
                new CustomTabNavigationEventObserver(mSessionHolder, /* forPrerender= */ false);
        // Only these 3 error codes are passed to callback.
        int err = NetError.ERR_INTERNET_DISCONNECTED;
        var histogramWatcher = buildHistogramWatcher(err);
        observer.onPageLoadFailed(null, err);
        verifyReportedErrorCode(err);
        histogramWatcher.assertExpected();

        err = NetError.ERR_CONNECTION_TIMED_OUT;
        histogramWatcher = buildHistogramWatcher(err);
        observer.onPageLoadFailed(null, err);
        verifyReportedErrorCode(err);
        histogramWatcher.assertExpected();

        err = NetError.ERR_NAME_RESOLUTION_FAILED;
        histogramWatcher = buildHistogramWatcher(err);
        observer.onPageLoadFailed(null, err);
        verifyReportedErrorCode(err);
        histogramWatcher.assertExpected();

        // The other error codes are ignored.
        err = NetError.ERR_PROXY_AUTH_REQUESTED;
        histogramWatcher = buildHistogramWatcher(err);
        observer.onPageLoadFailed(null, err);
        verify(mConnection)
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_FAILED), eq(null));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CCT_REPORT_PRERENDER_EVENTS)
    public void navigationEventsSentWhenUsed() {
        CustomTabNavigationEventObserver observer =
                new CustomTabNavigationEventObserver(mSessionHolder, /* forPrerender= */ true);
        observer.onPageLoadStarted(null, null);
        verify(mConnection, never())
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_STARTED));
        observer.onPageLoadFinished(null, null);
        verify(mConnection, never())
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_FINISHED));
        int err = NetError.ERR_INTERNET_DISCONNECTED;
        observer.onPageLoadFailed(null, err);
        verify(mConnection, never())
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_FAILED), any());

        var histogramWatcher = buildHistogramWatcher(err);
        observer.onShown(null, 0);
        verifyReportedErrorCode(err);
        histogramWatcher.assertExpected();
        verify(mConnection, times(1))
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_STARTED));
        verify(mConnection, times(1))
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_FINISHED));
    }

    @Test
    public void placeholderTab_suppressesAllNavigationEvents() {
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        when(mPlaceholderTab.getUserDataHost()).thenReturn(new UserDataHost());
        AppTabsPlaceholder.mark(mPlaceholderTab);
        CustomTabNavigationEventObserver observer =
                new CustomTabNavigationEventObserver(mSessionHolder, /* forPrerender= */ false);

        observer.onPageLoadStarted(mPlaceholderTab, GURL.emptyGURL());
        observer.onPageLoadFinished(mPlaceholderTab, GURL.emptyGURL());
        observer.onPageLoadFailed(mPlaceholderTab, NetError.ERR_INTERNET_DISCONNECTED);
        observer.onShown(mPlaceholderTab, TabSelectionType.FROM_NEW);
        observer.onHidden(mPlaceholderTab, TabHidingType.CHANGED_TABS);
        verify(mConnection, never()).notifyNavigationEvent(any(), anyInt());
        verify(mConnection, never()).notifyNavigationEvent(any(), anyInt(), any());

        observer.onPageLoadStarted(mTab, GURL.emptyGURL());
        observer.onPageLoadFinished(mTab, GURL.emptyGURL());
        observer.onShown(mTab, TabSelectionType.FROM_NEW);
        observer.onHidden(mTab, TabHidingType.CHANGED_TABS);
        verify(mConnection).notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_STARTED));
        verify(mConnection)
                .notifyNavigationEvent(any(), eq(CustomTabsCallback.NAVIGATION_FINISHED));
        verify(mConnection).notifyNavigationEvent(any(), eq(CustomTabsCallback.TAB_SHOWN));
        verify(mConnection).notifyNavigationEvent(any(), eq(CustomTabsCallback.TAB_HIDDEN));
    }

    private HistogramWatcher buildHistogramWatcher(int err) {
        return HistogramWatcher.newBuilder()
                .expectIntRecord("CustomTabs.PageNavigation.ErrorCode", err)
                .build();
    }

    private void verifyReportedErrorCode(int err) {
        int reportError = CustomTabNavigationEventObserver.getReportErrorCode(err);
        verify(mConnection)
                .notifyNavigationEvent(
                        any(), eq(CustomTabsCallback.NAVIGATION_FAILED), eq(reportError));
    }
}
