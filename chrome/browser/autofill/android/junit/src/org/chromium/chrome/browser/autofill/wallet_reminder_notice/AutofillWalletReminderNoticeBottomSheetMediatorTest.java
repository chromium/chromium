// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.wallet_reminder_notice;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.notNullValue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.autofill.wallet_reminder_notice.AutofillWalletReminderNoticeBottomSheetMediator.HISTOGRAM_INTERACTION;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.components.autofill.payments.WalletReminderNoticeInteraction;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetFeatureMap;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;

/** Unit tests for {@link AutofillWalletReminderNoticeBottomSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillWalletReminderNoticeBottomSheetMediatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BottomSheetContent mBottomSheetContent;
    @Mock private BottomSheetContent mOtherBottomSheetContent;

    private PropertyModel mModel;
    private AutofillWalletReminderNoticeBottomSheetMediator mMediator;

    @Before
    public void setUp() {
        mModel =
                new PropertyModel.Builder(
                                AutofillWalletReminderNoticeBottomSheetProperties.ALL_KEYS)
                        .build();
        mMediator =
                new AutofillWalletReminderNoticeBottomSheetMediator(
                        mBottomSheetController, mBottomSheetContent, mModel);
        verify(mBottomSheetController).addObserver(mMediator);
    }

    @Test
    public void testRequestShowContent() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.ACKNOWLEDGED_CTA);
        when(mBottomSheetController.requestShowContentWithResult(
                        eq(mBottomSheetContent), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mBottomSheetContent);

        mMediator.requestShowContent();

        verify(mBottomSheetController)
                .requestShowContentWithResult(eq(mBottomSheetContent), /* animate= */ eq(true));
        verify(mBottomSheetController, never()).removeObserver(any());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());

        mMediator.onGotItClicked();
        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));

        mMediator.onSheetClosed(StateChangeReason.INTERACTION_COMPLETE);
        verify(mBottomSheetController).removeObserver(mMediator);
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testRequestShowContent_whenQueued() {
        when(mBottomSheetController.requestShowContentWithResult(
                        eq(mBottomSheetContent), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        mMediator.requestShowContent();

        verify(mBottomSheetController)
                .requestShowContentWithResult(eq(mBottomSheetContent), /* animate= */ eq(true));
        verify(mBottomSheetController, never()).removeObserver(any());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());

        // Closing another sheet while queued does not destroy the mediator or log dismissal.
        var noRecordsWatcher =
                HistogramWatcher.newBuilder().expectNoRecords(HISTOGRAM_INTERACTION).build();
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mOtherBottomSheetContent);
        mMediator.onSheetClosed(StateChangeReason.SWIPE);
        noRecordsWatcher.assertExpected();
        verify(mBottomSheetController, never()).removeObserver(any());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());

        // Once the queued sheet is shown and closed by the user, it logs dismissal and cleans up.
        var dismissedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.DISMISSED);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mBottomSheetContent);
        mMediator.onSheetClosed(StateChangeReason.SWIPE);
        dismissedWatcher.assertExpected();
        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(false),
                        eq(StateChangeReason.NONE));
        verify(mBottomSheetController).removeObserver(mMediator);
    }

    @Test
    public void testRequestShowContent_whenFailed() {
        when(mBottomSheetController.requestShowContentWithResult(
                        eq(mBottomSheetContent), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        mMediator.requestShowContent();

        verify(mBottomSheetController)
                .requestShowContentWithResult(eq(mBottomSheetContent), /* animate= */ eq(true));
        verify(mBottomSheetController).removeObserver(mMediator);
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());

        // Subsequent interactions and callbacks are no-ops because the mediator is destroyed.
        var histogramWatcher =
                HistogramWatcher.newBuilder().expectNoRecords(HISTOGRAM_INTERACTION).build();
        lenient()
                .when(mBottomSheetController.getCurrentSheetContent())
                .thenReturn(mBottomSheetContent);
        clearInvocations(mBottomSheetController);
        mMediator.onGotItClicked();
        mMediator.onLegalMessageLinkClicked();
        mMediator.onSheetClosed(StateChangeReason.SWIPE);
        mMediator.destroy();
        mMediator.requestShowContent();

        histogramWatcher.assertExpected();
        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testRequestShowContent_whenAlreadyDestroyed() {
        mMediator.destroy();
        clearInvocations(mBottomSheetController);

        mMediator.requestShowContent();

        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testOnGotItClicked() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.ACKNOWLEDGED_CTA);

        mMediator.onGotItClicked();

        histogramWatcher.assertExpected();
        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testModelGotItClickAction_invokesOnGotItClicked() {
        Runnable action =
                mModel.get(
                        AutofillWalletReminderNoticeBottomSheetProperties.ON_GOT_IT_CLICK_ACTION);
        assertThat(action, notNullValue());

        action.run();

        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(true),
                        eq(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testOnLegalMessageLinkClicked() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.CLICKED_LINK);

        mMediator.onLegalMessageLinkClicked();

        histogramWatcher.assertExpected();
    }

    @Test
    public void testDestroy() {
        mMediator.destroy();

        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(false),
                        eq(BottomSheetController.StateChangeReason.NONE));
        verify(mBottomSheetController).removeObserver(mMediator);
    }

    @Test
    public void testOnSheetClosed_userDismissalReasons_logsDismissed() {
        for (@StateChangeReason
        int reason :
                List.of(
                        BottomSheetController.StateChangeReason.SWIPE,
                        BottomSheetController.StateChangeReason.TAP_SCRIM,
                        BottomSheetController.StateChangeReason.BACK_PRESS)) {
            BottomSheetController controller = mock(BottomSheetController.class);
            when(controller.getCurrentSheetContent()).thenReturn(mBottomSheetContent);
            var histogramWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.DISMISSED);
            PropertyModel model =
                    new PropertyModel.Builder(
                                    AutofillWalletReminderNoticeBottomSheetProperties.ALL_KEYS)
                            .build();
            AutofillWalletReminderNoticeBottomSheetMediator mediator =
                    new AutofillWalletReminderNoticeBottomSheetMediator(
                            controller, mBottomSheetContent, model);

            mediator.onSheetClosed(reason);

            histogramWatcher.assertExpected();
            verify(controller)
                    .hideContent(
                            eq(mBottomSheetContent),
                            /* animate= */ eq(false),
                            eq(BottomSheetController.StateChangeReason.NONE));
            verify(controller).removeObserver(mediator);
        }
    }

    @Test
    public void testOnSheetClosed_noneOrSystemReason_doesNotLogDismissed() {
        var histogramWatcher =
                HistogramWatcher.newBuilder().expectNoRecords(HISTOGRAM_INTERACTION).build();
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mBottomSheetContent);

        mMediator.onSheetClosed(BottomSheetController.StateChangeReason.NONE);

        histogramWatcher.assertExpected();
        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(false),
                        eq(BottomSheetController.StateChangeReason.NONE));
        verify(mBottomSheetController).removeObserver(mMediator);
    }

    @Test
    public void testOnSheetClosed_afterGotItClicked_doesNotLogDismissed() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.ACKNOWLEDGED_CTA);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mBottomSheetContent);

        mMediator.onGotItClicked();
        mMediator.onSheetClosed(BottomSheetController.StateChangeReason.SWIPE);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnSheetClosed_afterLegalMessageLinkClicked_doesNotLogDismissed() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.CLICKED_LINK);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mBottomSheetContent);

        mMediator.onLegalMessageLinkClicked();
        mMediator.onSheetClosed(BottomSheetController.StateChangeReason.SWIPE);

        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testOnSheetClosed_otherSheetContent_ignoresCallback() {
        var histogramWatcher =
                HistogramWatcher.newBuilder().expectNoRecords(HISTOGRAM_INTERACTION).build();
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(mOtherBottomSheetContent);

        mMediator.onSheetClosed(BottomSheetController.StateChangeReason.SWIPE);

        histogramWatcher.assertExpected();
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mBottomSheetController, never()).removeObserver(any());
    }

    @Test
    @DisableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_DEFER_CONTENT_SWAP_ON_HIDDEN)
    public void testOnSheetClosed_deferContentSwapDisabled_destroysMediator() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_INTERACTION, WalletReminderNoticeInteraction.DISMISSED);

        mMediator.onSheetClosed(BottomSheetController.StateChangeReason.SWIPE);

        histogramWatcher.assertExpected();
        verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(false),
                        eq(BottomSheetController.StateChangeReason.NONE));
        verify(mBottomSheetController).removeObserver(mMediator);
    }
}
