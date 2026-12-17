// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.interstitial;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabViewManager;
import org.chromium.chrome.browser.tab.TabViewProvider;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link NewDownloadTab}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NewDownloadTabUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WindowAndroid mNewWindowAndroid;
    @Mock private TabViewManager mTabViewManager;
    @Mock private DownloadInterstitialCoordinator mCoordinator1;
    @Mock private DownloadInterstitialCoordinator mCoordinator2;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private View mCoordinatorView;
    private UserDataHost mUserDataHost;
    private UnownedUserDataHost mUnownedUserDataHost;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mActivityController.get();
        mCoordinatorView = new View(mActivity);
        mUserDataHost = new UserDataHost();
        mUnownedUserDataHost = new UnownedUserDataHost();

        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(mTab.getWindowAndroidChecked()).thenReturn(mWindowAndroid);
        lenient().when(mTab.getTabViewManager()).thenReturn(mTabViewManager);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);
    }

    @Test
    public void get_returnsNullBeforeFromAndReturnsAttachedInstanceAfter() {
        assertNull(NewDownloadTab.get(mTab));

        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        assertSame(newDownloadTab, NewDownloadTab.get(mTab));
        assertSame(newDownloadTab, NewDownloadTabProvider.from(mWindowAndroid));
    }

    @Test
    public void from_createsOnceAndReturnsExistingInstance() {
        NewDownloadTab first = NewDownloadTab.from(mTab, mCoordinator1, mActivity);
        NewDownloadTab second = NewDownloadTab.from(mTab, mCoordinator2, mActivity);

        assertSame(first, second);
        assertSame(first, mUserDataHost.getUserData(NewDownloadTab.class));
        assertSame(first, NewDownloadTabProvider.from(mWindowAndroid));
        verify(mCoordinator1, never()).destroy();
        verify(mCoordinator2, never()).destroy();
    }

    @Test
    public void show_attachesObserverAndViewWhenNotShowing() {
        when(mCoordinator1.getView()).thenReturn(mCoordinatorView);
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);
        when(mTabViewManager.isShowing(newDownloadTab)).thenReturn(false);

        newDownloadTab.show();

        verify(mTab).addObserver(newDownloadTab);
        verify(mTabViewManager).addTabViewProvider(newDownloadTab);
    }

    @Test
    public void show_skipsAddingTabViewProviderWhenAlreadyShowing() {
        when(mCoordinator1.getView()).thenReturn(mCoordinatorView);
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);
        when(mTabViewManager.isShowing(newDownloadTab)).thenReturn(true);

        newDownloadTab.show();

        verify(mTab).addObserver(newDownloadTab);
        verify(mTabViewManager, never()).addTabViewProvider(newDownloadTab);
    }

    @Test
    public void removeIfPresent_andOnHidden_removeTabViewProvider() {
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        newDownloadTab.removeIfPresent();
        newDownloadTab.onHidden();

        verify(mTabViewManager, times(2)).removeTabViewProvider(newDownloadTab);
    }

    @Test
    public void tabViewProviderMethods_returnExpectedTypeAndView() {
        when(mCoordinator1.getView()).thenReturn(mCoordinatorView);
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        assertEquals(
                TabViewProvider.Type.NEW_DOWNLOAD_TAB, newDownloadTab.getTabViewProviderType());
        assertSame(mCoordinatorView, newDownloadTab.getView());
    }

    @Test
    public void onPageLoadStarted_destroysOnlyForRecentTabsUrl() {
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        newDownloadTab.onPageLoadStarted(mTab, JUnitTestGURLs.EXAMPLE_URL);
        verify(mCoordinator1, never()).destroy();

        newDownloadTab.onPageLoadStarted(mTab, new GURL(UrlConstants.RECENT_TABS_URL));
        verify(mCoordinator1).destroy();
        assertNull(NewDownloadTabProvider.from(mWindowAndroid));
    }

    @Test
    public void onActivityAttachmentChanged_handlesDetachAndReattach() {
        when(mTab.getContext()).thenReturn(mActivity);
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        newDownloadTab.onActivityAttachmentChanged(mTab, null);
        verify(mTabViewManager).removeTabViewProvider(newDownloadTab);
        verify(mCoordinator1, never()).onTabReparented(mActivity);

        newDownloadTab.onActivityAttachmentChanged(mTab, mNewWindowAndroid);
        verify(mTabViewManager).addTabViewProvider(newDownloadTab);
        verify(mCoordinator1).onTabReparented(mActivity);
    }

    @Test
    public void onDownloadDialogCancelled_destroysAndFinishesActivity() {
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);
        assertFalse(mActivity.isFinishing());

        newDownloadTab.onDownloadDialogCancelled();

        verify(mTab).removeObserver(newDownloadTab);
        verify(mTabViewManager).removeTabViewProvider(newDownloadTab);
        verify(mCoordinator1).destroy();
        assertNull(NewDownloadTabProvider.from(mWindowAndroid));
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void closeExistingNewDownloadTab_handlesAttachedAndMissingInstances() {
        NewDownloadTab.closeExistingNewDownloadTab(null);
        NewDownloadTab.closeExistingNewDownloadTab(mWindowAndroid);

        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        NewDownloadTab.closeExistingNewDownloadTab(mWindowAndroid);

        verify(mCoordinator1).destroy();
        verify(mTab).removeObserver(newDownloadTab);
        assertNull(NewDownloadTabProvider.from(mWindowAndroid));
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void destroy_cleansUpAllRegistrations() {
        NewDownloadTab newDownloadTab = NewDownloadTab.from(mTab, mCoordinator1, mActivity);

        newDownloadTab.destroy();

        verify(mTab).removeObserver(newDownloadTab);
        verify(mTabViewManager).removeTabViewProvider(newDownloadTab);
        verify(mCoordinator1).destroy();
        assertNull(NewDownloadTabProvider.from(mWindowAndroid));
    }
}
