// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.tasks.tab_management.tab_group_share_notice;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tasks.tab_management.tab_group_share_notice.TabGroupShareNoticeBottomSheetCoordinator.TabGroupShareNoticeBottomSheetCoordinatorDelegate;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;

/** Unit tests for {@link TabGroupShareNoticeBottomSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupShareNoticeBottomSheetMediatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private TabGroupShareNoticeBottomSheetCoordinatorDelegate mDelegate;
    private TabGroupShareNoticeBottomSheetMediator mMediator;

    @Before
    public void setUp() {
        mMediator = new TabGroupShareNoticeBottomSheetMediator(mBottomSheetController, mDelegate);
    }

    @Test
    public void testRequestShowContent() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.SHOWN);
        mMediator.requestShowContent();
        verify(mDelegate).requestShowContent();
        verify(mBottomSheetController).addObserver(mMediator.getBottomSheetObserverForTesting());
        verify(mDelegate, never()).hide(anyInt());
    }

    @Test
    public void testRequestShowContent_Queued() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.QUEUED);
        mMediator.requestShowContent();
        verify(mDelegate).requestShowContent();
        verify(mDelegate).hide(StateChangeReason.NONE);
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mDelegate, never()).onSheetClosed();
    }

    @Test
    public void testRequestShowContent_Failed() {
        when(mDelegate.requestShowContent()).thenReturn(ShowContentResult.FAILED);
        mMediator.requestShowContent();
        verify(mDelegate).requestShowContent();
        verify(mDelegate, never()).hide(anyInt());
        verify(mBottomSheetController, never()).addObserver(any());
        verify(mDelegate, never()).onSheetClosed();
    }

    @Test
    public void testHide() {
        mMediator.hide(StateChangeReason.SWIPE);
        verify(mDelegate).hide(StateChangeReason.SWIPE);
    }

    @Test
    public void testObserver_OnSheetClosed() {
        BottomSheetObserver bottomSheetObserver = mMediator.getBottomSheetObserverForTesting();
        bottomSheetObserver.onSheetClosed(StateChangeReason.SWIPE);
        verify(mDelegate).onSheetClosed();
    }

    @Test
    public void testObserver_OnSheetHidden() {
        BottomSheetObserver bottomSheetObserver = mMediator.getBottomSheetObserverForTesting();
        bottomSheetObserver.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.SWIPE);
        verify(mDelegate).onSheetClosed();
    }

    @Test
    public void testObserver_OnSheetNotHidden() {
        BottomSheetObserver bottomSheetObserver = mMediator.getBottomSheetObserverForTesting();
        bottomSheetObserver.onSheetStateChanged(SheetState.HALF, StateChangeReason.SWIPE);
        verify(mDelegate, never()).onSheetClosed();
    }
}
