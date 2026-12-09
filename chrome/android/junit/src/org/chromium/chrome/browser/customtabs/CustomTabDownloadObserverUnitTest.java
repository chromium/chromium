// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Build;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.download.DownloadManagerService;
import org.chromium.chrome.browser.download.DownloadMessageUiController;
import org.chromium.chrome.browser.download.interstitial.DownloadInterstitialCoordinator;
import org.chromium.chrome.browser.download.interstitial.NewDownloadTab;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorFactory;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabViewManager;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link CustomTabDownloadObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabDownloadObserverUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private TabObserverRegistrar mTabObserverRegistrar;
    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private Tab mTab;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private TabViewManager mTabViewManager;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private OfflineContentProvider mOfflineContentProvider;
    @Mock private DeferredStartupHandler mDeferredStartupHandler;
    @Mock private DownloadManagerService mDownloadManagerService;
    @Mock private DownloadMessageUiController mMessageUiController;
    @Mock private NavigationHandle mNavigation;
    @Mock private DownloadInterstitialCoordinator mExistingCoordinator;

    @Captor private ArgumentCaptor<Runnable> mDeferredTaskCaptor;

    private Activity mActivity;
    private DownloadManagerService mOriginalDownloadManagerService;
    private UserDataHost mUserDataHost;
    private UnownedUserDataHost mUnownedUserDataHost;
    private CustomTabDownloadObserver mObserver;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        OfflineContentAggregatorFactory.setOfflineContentProviderForTests(mOfflineContentProvider);
        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);
        mOriginalDownloadManagerService =
                DownloadManagerService.setDownloadManagerService(mDownloadManagerService);
        when(mDownloadManagerService.getMessageUiController(null)).thenReturn(mMessageUiController);

        mUserDataHost = new UserDataHost();
        mUnownedUserDataHost = new UnownedUserDataHost();

        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(mTab.getContext()).thenReturn(mActivity);
        when(mTab.getOriginalUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mTab.getWindowAndroidChecked()).thenReturn(mWindowAndroid);
        when(mTab.getTabViewManager()).thenReturn(mTabViewManager);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mNavigation.pageTransition())
                .thenReturn(PageTransition.LINK | PageTransition.FROM_API);
        when(mNavigation.isDownload()).thenReturn(true);
        when(mNavigation.getMimeType()).thenReturn("application/octet-stream");

        mObserver =
                new CustomTabDownloadObserver(
                        mActivity, mTabObserverRegistrar, mLifecycleDispatcher);
    }

    @After
    public void tearDown() {
        DownloadManagerService.setDownloadManagerService(mOriginalDownloadManagerService);
    }

    @Test
    public void constructor_andOnDestroy_manageObserverRegistrations() {
        verify(mLifecycleDispatcher).register(mObserver);
        verify(mTabObserverRegistrar).registerActivityTabObserver(mObserver);

        mObserver.onDestroy();

        verify(mTabObserverRegistrar).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher).unregister(mObserver);
    }

    @Test
    public void onDidFinishNavigation_nonApiOrReloadTransitionUnregisters() {
        when(mNavigation.pageTransition()).thenReturn(PageTransition.LINK);

        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        verify(mTabObserverRegistrar).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher).unregister(mObserver);
        verify(mOfflineContentProvider, never()).addObserver(any());
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
    }

    @Test
    public void onDidFinishNavigation_nonDownloadRedirectChainKeepsObservingUntilDownload() {
        when(mNavigation.isDownload()).thenReturn(false);

        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        verify(mTabObserverRegistrar, never()).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher, never()).unregister(mObserver);
        verify(mOfflineContentProvider, never()).addObserver(any());

        when(mNavigation.pageTransition()).thenReturn(PageTransition.SERVER_REDIRECT);
        when(mNavigation.isDownload()).thenReturn(true);

        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        NewDownloadTab attached = NewDownloadTab.get(mTab);
        assertNotNull(attached);
        verify(mTabViewManager).addTabViewProvider(attached);
        verify(mOfflineContentProvider, times(1)).addObserver(any());
        verify(mTabObserverRegistrar).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher).unregister(mObserver);
        attached.destroy();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void onDidFinishNavigation_inlinePdfUnregistersWithoutInterstitial() {
        when(mNavigation.getMimeType()).thenReturn(MimeTypeUtils.PDF_MIME_TYPE);

        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        verify(mTabObserverRegistrar).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher).unregister(mObserver);
        verify(mOfflineContentProvider, never()).addObserver(any());
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
    }

    @Test
    public void onDidFinishNavigation_downloadAttachesTabRegistersUrlAndUnregisters() {
        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        NewDownloadTab attached = NewDownloadTab.get(mTab);
        assertNotNull(attached);
        verify(mTabViewManager).addTabViewProvider(attached);
        verify(mOfflineContentProvider, times(1)).addObserver(any());
        verify(mDeferredStartupHandler, times(1)).addDeferredTask(mDeferredTaskCaptor.capture());
        verify(mTabObserverRegistrar).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher).unregister(mObserver);

        mDeferredTaskCaptor.getValue().run();
        verify(mMessageUiController).addDownloadInterstitialSource(JUnitTestGURLs.EXAMPLE_URL);

        // Even if invoked again directly, no new coordinator or deferred task is created.
        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        verify(mOfflineContentProvider, times(1)).addObserver(any());
        verify(mDeferredStartupHandler, times(1)).addDeferredTask(any());
        attached.destroy();
    }

    @Test
    public void onDidFinishNavigation_deferredTaskSkipsWhenTabDestroyedOrActivityFinishing() {
        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);
        verify(mDeferredStartupHandler).addDeferredTask(mDeferredTaskCaptor.capture());
        Runnable urlRegistration = mDeferredTaskCaptor.getValue();

        when(mTab.isDestroyed()).thenReturn(true);
        urlRegistration.run();
        verify(mMessageUiController, never()).addDownloadInterstitialSource(any());

        when(mTab.isDestroyed()).thenReturn(false);
        mActivity.finish();
        urlRegistration.run();
        verify(mMessageUiController, never()).addDownloadInterstitialSource(any());
        NewDownloadTab attached = NewDownloadTab.get(mTab);
        assertNotNull(attached);
        attached.destroy();
    }

    @Test
    public void onDidFinishNavigation_existingNewDownloadTabSkipsCoordinator() {
        NewDownloadTab existing = NewDownloadTab.from(mTab, mExistingCoordinator, mActivity);

        mObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, mNavigation);

        verify(mTabViewManager).addTabViewProvider(existing);
        verify(mTabObserverRegistrar).unregisterActivityTabObserver(mObserver);
        verify(mLifecycleDispatcher).unregister(mObserver);
        verify(mOfflineContentProvider, never()).addObserver(any());
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
        verify(mExistingCoordinator, never()).destroy();
    }
}
