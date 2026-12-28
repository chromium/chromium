// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.save_card;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.autofill.AutofillSheetUiController;
import org.chromium.chrome.browser.autofill.save_card.AutofillSaveCardBottomSheetMediator.SaveCardPromptResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit test for {@link AutofillSaveCardBottomSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class AutofillSaveCardBottomSheetMediatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private AutofillSaveCardBottomSheetContent mBottomSheetContent;
    @Mock private AutofillSaveCardBottomSheetLifecycle mLifeCycle;
    @Mock private AutofillSheetUiController mUiController;
    private PropertyModel mModel;
    @Mock private AutofillSaveCardBottomSheetBridge mDelegate;
    private AutofillSaveCardBottomSheetMediator mMediator;

    @Before
    public void setUp() {
        mModel = new PropertyModel.Builder(AutofillSaveCardBottomSheetProperties.ALL_KEYS).build();
        mMediator =
                new AutofillSaveCardBottomSheetMediator(
                        mBottomSheetContent,
                        mLifeCycle,
                        mUiController,
                        mModel,
                        mDelegate,
                        /* isServerCard= */ true,
                        /* isLoadingDisabled= */ false);
    }

    @Test
    public void testRequestShowContent() {
        when(mUiController.requestShowContentWithResult(mBottomSheetContent, /* animate= */ true))
                .thenReturn(ShowContentResult.SHOWN);
        assertTrue(mMediator.requestShowContent());

        // The lifecycle must observe before the request, or it misses the content change
        // notification for a sheet that is shown synchronously.
        InOrder inOrder = inOrder(mUiController, mLifeCycle, mDelegate);
        inOrder.verify(mLifeCycle).begin(mMediator);
        inOrder.verify(mUiController)
                .requestShowContentWithResult(mBottomSheetContent, /* animate= */ true);
        inOrder.verify(mDelegate).onUiShown();
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mLifeCycle, never()).end();
        verify(mDelegate, never()).onUiIgnored();
    }

    @Test
    public void testRequestShowContent_whenQueued() {
        when(mUiController.requestShowContentWithResult(mBottomSheetContent, /* animate= */ true))
                .thenReturn(ShowContentResult.QUEUED);
        assertFalse(mMediator.requestShowContent());

        // The queued sheet is retracted, and the prompt is not reported as ignored: the user
        // never saw it.
        InOrder inOrder = inOrder(mUiController, mLifeCycle);
        inOrder.verify(mLifeCycle).begin(mMediator);
        inOrder.verify(mUiController)
                .requestShowContentWithResult(mBottomSheetContent, /* animate= */ true);
        inOrder.verify(mLifeCycle).end();
        inOrder.verify(mUiController)
                .hideContent(mBottomSheetContent, /* animate= */ false, StateChangeReason.NONE);
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testRequestShowContent_whenFailed() {
        when(mUiController.requestShowContentWithResult(mBottomSheetContent, /* animate= */ true))
                .thenReturn(ShowContentResult.FAILED);
        assertFalse(mMediator.requestShowContent());

        InOrder inOrder = inOrder(mUiController, mLifeCycle);
        inOrder.verify(mLifeCycle).begin(mMediator);
        inOrder.verify(mUiController)
                .requestShowContentWithResult(mBottomSheetContent, /* animate= */ true);
        inOrder.verify(mLifeCycle).end();
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testOnAccepted() {
        mMediator.onAccepted();

        verifyNoInteractions(mLifeCycle);
        verifyNoInteractions(mUiController);
        verify(mDelegate).onUiAccepted();
        assertTrue(mModel.get(AutofillSaveCardBottomSheetProperties.SHOW_LOADING_STATE));
    }

    @Test
    public void testOnAccepted_forLocalCard() {
        // Create a mediator for local card. `isServerCard` is false for local cards.
        AutofillSaveCardBottomSheetMediator mediator =
                new AutofillSaveCardBottomSheetMediator(
                        mBottomSheetContent,
                        mLifeCycle,
                        mUiController,
                        mModel,
                        mDelegate,
                        /* isServerCard= */ false,
                        /* isLoadingDisabled= */ false);
        mediator.onAccepted();

        verify(mLifeCycle).end();
        verify(mUiController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiAccepted();
        assertFalse(mModel.get(AutofillSaveCardBottomSheetProperties.SHOW_LOADING_STATE));
    }

    @Test
    public void testOnAccepted_whenLoadingDisabled() {
        // Create a mediator with `isLoadingDisabled` set as true.
        AutofillSaveCardBottomSheetMediator mediator =
                new AutofillSaveCardBottomSheetMediator(
                        mBottomSheetContent,
                        mLifeCycle,
                        mUiController,
                        mModel,
                        mDelegate,
                        /* isServerCard= */ true,
                        /* isLoadingDisabled= */ true);
        mediator.onAccepted();

        verify(mLifeCycle).end();
        verify(mUiController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiAccepted();
        assertFalse(mModel.get(AutofillSaveCardBottomSheetProperties.SHOW_LOADING_STATE));
    }

    @Test
    public void testOnCanceled() {
        mMediator.onCanceled();

        verify(mLifeCycle).end();
        verify(mUiController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiCanceled();
    }

    @Test
    public void testOnIgnored() {
        mMediator.onIgnored();

        verify(mLifeCycle).end();
        verify(mUiController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiIgnored();
    }

    @Test
    public void testHide() {
        mMediator.hide(StateChangeReason.INTERACTION_COMPLETE);

        verify(mLifeCycle).end();
        verify(mUiController)
                .hideContent(
                        any(AutofillSaveCardBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testMetrics_hideAfterOnAccepted() {
        HistogramWatcher loadingShownHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveCardBottomSheetMediator.LOADING_SHOWN_HISTOGRAM, true);
        HistogramWatcher loadingResultHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveCardBottomSheetMediator.LOADING_RESULT_HISTOGRAM,
                        SaveCardPromptResult.ACCEPTED);

        mMediator.onAccepted();
        mMediator.hide(StateChangeReason.INTERACTION_COMPLETE);

        loadingShownHistogram.assertExpected();
        loadingResultHistogram.assertExpected();
    }

    @Test
    public void testMetrics_onCanceledAfterOnAccepted() {
        HistogramWatcher loadingResultHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveCardBottomSheetMediator.LOADING_RESULT_HISTOGRAM,
                        SaveCardPromptResult.CLOSED);

        mMediator.onAccepted();
        mMediator.onCanceled();

        loadingResultHistogram.assertExpected();
    }

    @Test
    public void testMetrics_hideWithoutCallbacks() {
        HistogramWatcher loadingResultHistogram =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                AutofillSaveCardBottomSheetMediator.LOADING_RESULT_HISTOGRAM)
                        .build();

        mMediator.hide(StateChangeReason.INTERACTION_COMPLETE);

        loadingResultHistogram.assertExpected();
    }
}
