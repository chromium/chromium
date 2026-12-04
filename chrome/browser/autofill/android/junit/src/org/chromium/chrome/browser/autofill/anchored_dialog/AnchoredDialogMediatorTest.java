// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.anchored_dialog;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link AnchoredDialogMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AnchoredDialogMediatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetContent mContent1;
    @Mock private BottomSheetContent mContent2;
    @Mock private BottomSheetObserver mObserver;

    private PropertyModel mModel;
    private AnchoredDialogMediator mMediator;

    @Before
    public void setUp() {
        mModel = new PropertyModel.Builder(AnchoredDialogProperties.ALL_KEYS).build();
        View containerView = new View(RuntimeEnvironment.getApplication());
        mMediator = new AnchoredDialogMediator(mModel, containerView, () -> 0);
        mMediator.addObserver(mObserver);
    }

    private void dismissCurrentContent(BottomSheetContent content, @StateChangeReason int reason) {
        mMediator.hideContent(content, reason);
        assertFalse(mModel.get(AnchoredDialogProperties.VISIBLE));
        mModel.get(AnchoredDialogProperties.ON_DISMISS_LISTENER).onDismiss();
    }

    @Test
    public void testRequestShowContentWithResult_emptyDialog_returnsShown() {
        InOrder inOrder = inOrder(mObserver);

        assertEquals(ShowContentResult.SHOWN, mMediator.requestShowContentWithResult(mContent1));
        assertEquals(mContent1, mModel.get(AnchoredDialogProperties.CONTENT));
        assertTrue(mModel.get(AnchoredDialogProperties.VISIBLE));
        inOrder.verify(mObserver).onSheetContentChanged(mContent1);
        inOrder.verify(mObserver).onSheetOpened(StateChangeReason.NONE);
        inOrder.verify(mObserver).onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
    }

    @Test
    public void testRequestShowContentWithResult_alreadyShown_returnsShown() {
        assertEquals(ShowContentResult.SHOWN, mMediator.requestShowContentWithResult(mContent1));
        clearInvocations(mObserver);

        assertEquals(ShowContentResult.SHOWN, mMediator.requestShowContentWithResult(mContent1));
        assertEquals(mContent1, mModel.get(AnchoredDialogProperties.CONTENT));
        assertTrue(mModel.get(AnchoredDialogProperties.VISIBLE));
        verifyNoInteractions(mObserver);
    }

    @Test
    public void testRequestShowContentWithResult_whileAnotherShowing_returnsQueuedAndShowsNext() {
        assertEquals(ShowContentResult.SHOWN, mMediator.requestShowContentWithResult(mContent1));
        clearInvocations(mObserver);

        assertEquals(ShowContentResult.QUEUED, mMediator.requestShowContentWithResult(mContent2));
        assertEquals(mContent1, mModel.get(AnchoredDialogProperties.CONTENT));
        verifyNoInteractions(mObserver);

        InOrder inOrder = inOrder(mObserver);
        dismissCurrentContent(mContent1, StateChangeReason.INTERACTION_COMPLETE);

        verify(mContent1).destroy();
        assertEquals(mContent2, mModel.get(AnchoredDialogProperties.CONTENT));
        assertTrue(mModel.get(AnchoredDialogProperties.VISIBLE));
        inOrder.verify(mObserver).onSheetClosed(StateChangeReason.INTERACTION_COMPLETE);
        inOrder.verify(mObserver)
                .onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.INTERACTION_COMPLETE);
        inOrder.verify(mObserver).onSheetContentChanged(null);
        inOrder.verify(mObserver).onSheetContentChanged(mContent2);
        inOrder.verify(mObserver).onSheetOpened(StateChangeReason.NONE);
        inOrder.verify(mObserver).onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);
    }

    @Test
    public void testRequestShowContentWithResult_alreadyQueued_returnsQueuedWithoutDuplicating() {
        assertEquals(ShowContentResult.SHOWN, mMediator.requestShowContentWithResult(mContent1));
        assertEquals(ShowContentResult.QUEUED, mMediator.requestShowContentWithResult(mContent2));
        clearInvocations(mObserver);

        assertEquals(ShowContentResult.QUEUED, mMediator.requestShowContentWithResult(mContent2));
        verifyNoInteractions(mObserver);

        dismissCurrentContent(mContent1, StateChangeReason.NONE);
        assertEquals(mContent2, mModel.get(AnchoredDialogProperties.CONTENT));
        assertTrue(mModel.get(AnchoredDialogProperties.VISIBLE));

        dismissCurrentContent(mContent2, StateChangeReason.INTERACTION_COMPLETE);
        assertNull(mModel.get(AnchoredDialogProperties.CONTENT));
        assertFalse(mModel.get(AnchoredDialogProperties.VISIBLE));
    }

    @Test
    public void testRequestShowContent_returnsTrueIffShown() {
        assertTrue(mMediator.requestShowContent(mContent1));
        assertTrue(mMediator.requestShowContent(mContent1));
        assertFalse(mMediator.requestShowContent(mContent2));
        assertFalse(mMediator.requestShowContent(mContent2));

        dismissCurrentContent(mContent1, StateChangeReason.NONE);
        assertEquals(mContent2, mModel.get(AnchoredDialogProperties.CONTENT));
        assertTrue(mMediator.requestShowContent(mContent2));
    }
}
