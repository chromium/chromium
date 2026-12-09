// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts.content;

import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.util.List;

/** Unit tests for {@link TabContentManagerHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabContentManagerHandlerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabContentManager mTabContentManager;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabList mTabList;
    @Mock private Tab mTab;

    @Test
    public void testDestroy_unregistersFullscreenAndTabObservers() {
        SettableMonotonicObservableSupplier<TabModel> currentTabModelSupplier =
                ObservableSuppliers.createMonotonic();
        currentTabModelSupplier.set(mTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(currentTabModelSupplier);
        when(mTabModelSelector.getModels()).thenReturn(List.of(mTabModel));
        when(mTabModel.getComprehensiveModel()).thenReturn(mTabList);
        when(mTabList.iterator()).thenReturn(List.of(mTab).iterator());

        TabContentManagerHandler handler =
                TabContentManagerHandler.create(
                        mTabContentManager, mFullscreenManager, mTabModelSelector);
        ShadowLooper.idleMainLooper();

        ArgumentCaptor<FullscreenManager.Observer> fullscreenObserverCaptor =
                ArgumentCaptor.forClass(FullscreenManager.Observer.class);
        ArgumentCaptor<TabModelObserver> tabModelObserverCaptor =
                ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mFullscreenManager).addObserver(fullscreenObserverCaptor.capture());
        verify(mTab).addObserver(handler);
        verify(mTabModel).addObserver(tabModelObserverCaptor.capture());

        handler.destroy();

        verify(mFullscreenManager).removeObserver(fullscreenObserverCaptor.getValue());
        verify(mTab).removeObserver(handler);
        verify(mTabModel).removeObserver(tabModelObserverCaptor.getValue());
    }
}
