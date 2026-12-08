// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel;
import org.chromium.chrome.browser.tab.Tab;

/** Unit tests for {@link CustomTabAppTabsMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabAppTabsMediatorUnitTest {
    private static final int TAB_ID = 41;
    private static final int UNKNOWN_TAB_ID = 99;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private CustomTabAppTabModel mModel;
    @Mock private CustomTabAppTabsMediator.Delegate mDelegate;
    @Mock private Tab mTab;

    @Before
    public void setUp() {
        when(mModel.getCount()).thenReturn(1);
    }

    @Test
    public void testEmptyModel_showsEmptyState() {
        when(mModel.getCount()).thenReturn(0);
        new CustomTabAppTabsMediator(mModel, mDelegate);
        verify(mDelegate).setEmptyStateVisible(true);
    }

    @Test
    public void testNonEmptyModel_hidesEmptyState() {
        new CustomTabAppTabsMediator(mModel, mDelegate);
        verify(mDelegate).setEmptyStateVisible(false);
    }

    @Test
    public void testTabCardClicked_validTab_picksOnce() {
        when(mModel.getTabById(TAB_ID)).thenReturn(mTab);
        CustomTabAppTabsMediator mediator = new CustomTabAppTabsMediator(mModel, mDelegate);
        mediator.onTabCardClicked(TAB_ID);
        mediator.onTabCardClicked(TAB_ID);
        mediator.onBackOrCloseRequested();

        verify(mDelegate).setEmptyStateVisible(false);
        verify(mDelegate).onTabPicked(TAB_ID);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testTabCardClicked_unknownTab_isIgnored() {
        when(mModel.getTabById(TAB_ID)).thenReturn(mTab);
        CustomTabAppTabsMediator mediator = new CustomTabAppTabsMediator(mModel, mDelegate);
        mediator.onTabCardClicked(UNKNOWN_TAB_ID);
        verify(mDelegate, never()).onTabPicked(anyInt());

        // A later valid tap still works.
        mediator.onTabCardClicked(TAB_ID);
        verify(mDelegate).onTabPicked(TAB_ID);
    }

    @Test
    public void testTabCardClicked_destroyedModel_isIgnored() {
        CustomTabAppTabsMediator mediator = new CustomTabAppTabsMediator(mModel, mDelegate);
        when(mModel.isDestroyed()).thenReturn(true);
        mediator.onTabCardClicked(TAB_ID);
        verify(mDelegate, never()).onTabPicked(anyInt());
    }

    @Test
    public void testBackOrClose_dismissesOnce() {
        CustomTabAppTabsMediator mediator = new CustomTabAppTabsMediator(mModel, mDelegate);
        mediator.onBackOrCloseRequested();
        mediator.onBackOrCloseRequested();
        mediator.onTabCardClicked(TAB_ID);

        verify(mDelegate).setEmptyStateVisible(false);
        verify(mDelegate).onDismissed();
        verifyNoMoreInteractions(mDelegate);
    }
}
