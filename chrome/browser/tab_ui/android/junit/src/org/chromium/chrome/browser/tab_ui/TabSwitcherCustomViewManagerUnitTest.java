// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_ui;

import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import android.view.View;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link TabSwitcherCustomViewManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabSwitcherCustomViewManagerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabSwitcherCustomViewManager.Delegate mDelegate;
    @Mock private Runnable mBackPressRunnableMock;

    private final View mView = new View(ContextUtils.getApplicationContext());
    private TabSwitcherCustomViewManager mTabSwitcherCustomViewManager;

    @Before
    public void setUp() {
        mTabSwitcherCustomViewManager = new TabSwitcherCustomViewManager();
        mTabSwitcherCustomViewManager.setDelegate(mDelegate);
    }

    @After
    public void tearDown() {
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testRequestView_InvokesDelegateAddingView() {
        doNothing()
                .when(mDelegate)
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
        verify(mDelegate).addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
    }

    @Test
    public void testRequestView_InvokesDelegateAddingView_DelegateSetAfter() {
        mTabSwitcherCustomViewManager.setDelegate(null);
        doNothing()
                .when(mDelegate)
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
        verify(mDelegate, never())
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);

        mTabSwitcherCustomViewManager.setDelegate(mDelegate);
        verify(mDelegate).addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
    }

    @Test
    public void testReleaseView_InvokesDelegateRemoveView() {
        // Add the view.
        doNothing()
                .when(mDelegate)
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
        verify(mDelegate).addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);

        // Release the view.
        doNothing().when(mDelegate).removeCustomView(mView);
        mTabSwitcherCustomViewManager.releaseView();
        verify(mDelegate).removeCustomView(mView);
    }

    @Test
    public void testReleaseView_InvokesDelegateRemoveView_DelegateMissing() {
        // Add the view.
        doNothing()
                .when(mDelegate)
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
        verify(mDelegate).addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);

        doNothing().when(mDelegate).removeCustomView(mView);
        mTabSwitcherCustomViewManager.setDelegate(null);
        verify(mDelegate).removeCustomView(mView);

        // Release the view.
        mTabSwitcherCustomViewManager.releaseView();
        verify(mDelegate).removeCustomView(mView);
    }

    @Test
    public void testResetDelegate() {
        // Add the view.
        doNothing()
                .when(mDelegate)
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
        verify(mDelegate).addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);

        doNothing().when(mDelegate).removeCustomView(mView);
        mTabSwitcherCustomViewManager.setDelegate(null);
        verify(mDelegate).removeCustomView(mView);

        mTabSwitcherCustomViewManager.setDelegate(mDelegate);
        verify(mDelegate, times(2))
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);

        // Release the view.
        mTabSwitcherCustomViewManager.releaseView();
        verify(mDelegate, times(2)).removeCustomView(mView);
    }

    @Test(expected = AssertionError.class)
    public void testMultipleRequestView_withoutRelease_throwsError() {
        doNothing()
                .when(mDelegate)
                .addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
        verify(mDelegate).addCustomView(mView, mBackPressRunnableMock, /* clearTabList= */ true);

        // This should throw an error because we have not release the view yet.
        mTabSwitcherCustomViewManager.requestView(
                mView, mBackPressRunnableMock, /* clearTabList= */ true);
    }

    @Test(expected = AssertionError.class)
    public void testReleaseView_BeforeRequesting_throwsError() {
        // This should throw an error because we have not requested the view yet.
        mTabSwitcherCustomViewManager.releaseView();
    }
}
