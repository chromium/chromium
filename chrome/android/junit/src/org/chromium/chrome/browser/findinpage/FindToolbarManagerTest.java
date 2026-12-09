// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.findinpage;

import android.view.View;
import android.view.ViewStub;
import android.widget.FrameLayout;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.ui.base.WindowAndroid;

/** Test for {@link FindToolbarManagerTest}. */
@RunWith(BaseRobolectricTestRunner.class)
@SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
public class FindToolbarManagerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private FindToolbarManager mFindToolbarManager;

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;
    @Mock private ViewStub mViewStub;
    @Mock private FindToolbar mFindToolbar;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private FrameLayout mSecondaryUiContainer;
    @Mock private View mAnchorView;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Captor private ArgumentCaptor<FindToolbarObserver> mObserverCaptor;

    @Before
    public void setUp() {
        Mockito.doReturn(mTab).when(mTabModelSelector).getCurrentTab();
        Mockito.doReturn(mFindToolbar).when(mViewStub).inflate();

        mFindToolbarManager =
                new FindToolbarManager(
                        mViewStub,
                        mTabModelSelector,
                        mWindowAndroid,
                        /* callback= */ null,
                        /* backPressManager= */ null,
                        mSecondaryUiContainer,
                        mAnchorView,
                        mBrowserControlsStateProvider,
                        /* sideUiStateProviderSupplier= */ null);
    }

    @Test
    public void testObserverMethods() {
        FindToolbarObserver observer1 = Mockito.mock(FindToolbarObserver.class);
        FindToolbarObserver observer2 = Mockito.mock(FindToolbarObserver.class);

        mFindToolbarManager.addObserver(observer1);
        mFindToolbarManager.addObserver(observer2);
        mFindToolbarManager.showToolbar();

        ArgumentCaptor<FindToolbarObserver> captor =
                ArgumentCaptor.forClass(FindToolbarObserver.class);
        Mockito.verify(mFindToolbar).setObserver(captor.capture());

        FindToolbarObserver aggObserver = captor.getValue();
        aggObserver.onFindToolbarHidden();
        Mockito.verify(observer1).onFindToolbarHidden();
        Mockito.verify(observer2).onFindToolbarHidden();
        aggObserver.onFindToolbarShown();
        Mockito.verify(observer1).onFindToolbarShown();
        Mockito.verify(observer2).onFindToolbarShown();

        mFindToolbarManager.removeObserver(observer2);
        aggObserver.onFindToolbarHidden();
        Mockito.verify(observer1, Mockito.times(2)).onFindToolbarHidden();
        Mockito.verify(observer2, Mockito.times(1)).onFindToolbarHidden();
        aggObserver.onFindToolbarShown();
        Mockito.verify(observer1, Mockito.times(2)).onFindToolbarShown();
        Mockito.verify(observer2, Mockito.times(1)).onFindToolbarShown();
    }

    /**
     * Observers can be registered after the toolbar has been shown (e.g. because they subscribe
     * through a posted callback). They must still learn that the toolbar is showing.
     */
    @Test
    public void testObserverAddedWhileShown_isNotifiedOfShow() {
        FindToolbarObserver earlyObserver = Mockito.mock(FindToolbarObserver.class);
        mFindToolbarManager.addObserver(earlyObserver);
        showAndNotifyShown();

        FindToolbarObserver lateObserver = Mockito.mock(FindToolbarObserver.class);
        mFindToolbarManager.addObserver(lateObserver);

        Mockito.verify(lateObserver).onFindToolbarShown();
        // The already registered observer must not be notified a second time.
        Mockito.verify(earlyObserver, Mockito.times(1)).onFindToolbarShown();
    }

    @Test
    public void testObserverAddedAfterHiding_isNotNotifiedOfShow() {
        FindToolbarObserver aggObserver = showAndNotifyShown();
        aggObserver.onFindToolbarHidden();

        FindToolbarObserver lateObserver = Mockito.mock(FindToolbarObserver.class);
        mFindToolbarManager.addObserver(lateObserver);

        Mockito.verify(lateObserver, Mockito.never()).onFindToolbarShown();
    }

    @Test
    public void testIsShowing() {
        Assert.assertFalse(mFindToolbarManager.isShowing());

        mFindToolbarManager.showToolbar();
        Mockito.doReturn(View.GONE).when(mFindToolbar).getVisibility();
        Assert.assertFalse(mFindToolbarManager.isShowing());

        Mockito.doReturn(View.VISIBLE).when(mFindToolbar).getVisibility();
        Assert.assertTrue(mFindToolbarManager.isShowing());
    }

    @Test
    public void testSetFindQuery() {
        mFindToolbarManager.showToolbar();
        mFindToolbarManager.setFindQuery("foo");
        Mockito.verify(mFindToolbar).setFindQuery("foo");
    }

    @Test
    public void testSetSideUiStateProvider_beforeShowToolbar() {
        mFindToolbarManager.setSideUiStateProvider(mSideUiStateProvider);
        mFindToolbarManager.showToolbar();
        Mockito.verify(mFindToolbar).setSideUiStateProvider(mSideUiStateProvider);
    }

    @Test
    public void testSetSideUiStateProvider_afterShowToolbar() {
        mFindToolbarManager.showToolbar();
        mFindToolbarManager.setSideUiStateProvider(mSideUiStateProvider);
        Mockito.verify(mFindToolbar).setSideUiStateProvider(mSideUiStateProvider);
    }

    @Test
    public void testSetAnchorView() {
        mFindToolbarManager.showToolbar();
        Mockito.verify(mFindToolbar).setAnchorView(mAnchorView);
    }

    @Test
    public void testSideUiStateProviderSupplier_resolvedBeforeShow() {
        OneshotSupplierImpl<SideUiStateProvider> supplier = new OneshotSupplierImpl<>();
        FindToolbarManager manager =
                new FindToolbarManager(
                        mViewStub,
                        mTabModelSelector,
                        mWindowAndroid,
                        /* callback= */ null,
                        /* backPressManager= */ null,
                        mSecondaryUiContainer,
                        mAnchorView,
                        mBrowserControlsStateProvider,
                        supplier);
        supplier.set(mSideUiStateProvider);
        ShadowLooper.idleMainLooper();
        manager.showToolbar();
        Mockito.verify(mFindToolbar).setSideUiStateProvider(mSideUiStateProvider);
    }

    @Test
    public void testSideUiStateProviderSupplier_resolvedAfterShow() {
        OneshotSupplierImpl<SideUiStateProvider> supplier = new OneshotSupplierImpl<>();
        FindToolbarManager manager =
                new FindToolbarManager(
                        mViewStub,
                        mTabModelSelector,
                        mWindowAndroid,
                        /* callback= */ null,
                        /* backPressManager= */ null,
                        mSecondaryUiContainer,
                        mAnchorView,
                        mBrowserControlsStateProvider,
                        supplier);
        manager.showToolbar();
        supplier.set(mSideUiStateProvider);
        ShadowLooper.idleMainLooper();
        Mockito.verify(mFindToolbar).setSideUiStateProvider(mSideUiStateProvider);
    }

    @Test
    public void testSideUiStateProviderSupplier_preResolved() {
        OneshotSupplierImpl<SideUiStateProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(mSideUiStateProvider);
        ShadowLooper.idleMainLooper();
        FindToolbarManager manager =
                new FindToolbarManager(
                        mViewStub,
                        mTabModelSelector,
                        mWindowAndroid,
                        /* callback= */ null,
                        /* backPressManager= */ null,
                        mSecondaryUiContainer,
                        mAnchorView,
                        mBrowserControlsStateProvider,
                        supplier);
        manager.showToolbar();
        Mockito.verify(mFindToolbar).setSideUiStateProvider(mSideUiStateProvider);
    }

    @Test
    public void testDestroy() {
        mFindToolbarManager.showToolbar();
        mFindToolbarManager.destroy();
        Mockito.verify(mFindToolbar).destroy();
    }

    @Test
    public void testFindNext() {
        mFindToolbarManager.findNext(/* forward= */ true);
        Mockito.verify(mFindToolbar).findNext(true);

        mFindToolbarManager.findNext(/* forward= */ false);
        Mockito.verify(mFindToolbar).findNext(false);
        Mockito.verify(mViewStub, Mockito.times(1)).inflate();
    }

    /**
     * Shows the toolbar and simulates the {@link FindToolbar} notifying that it is shown, which it
     * does synchronously from within {@link FindToolbarManager#showToolbar()}.
     *
     * @return The observer the manager installed on the {@link FindToolbar}.
     */
    private FindToolbarObserver showAndNotifyShown() {
        mFindToolbarManager.showToolbar();
        Mockito.verify(mFindToolbar).setObserver(mObserverCaptor.capture());
        FindToolbarObserver aggObserver = mObserverCaptor.getValue();
        aggObserver.onFindToolbarShown();
        return aggObserver;
    }
}
