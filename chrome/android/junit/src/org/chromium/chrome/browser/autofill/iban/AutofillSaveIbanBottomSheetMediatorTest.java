// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.iban;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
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
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.autofill.SaveIbanPromptOffer;
import org.chromium.components.autofill.SaveIbanPromptResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;

@RunWith(BaseRobolectricTestRunner.class)
public final class AutofillSaveIbanBottomSheetMediatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AutofillSaveIbanBottomSheetBridge mDelegate;
    @Mock private AutofillSheetUiController mUiController;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab;
    @Mock private BottomSheetContent mOtherContent;

    private AutofillSaveIbanBottomSheetContent mBottomSheetContent;
    private AutofillSaveIbanBottomSheetMediator mMediator;

    @Before
    public void setUp() {
        mBottomSheetContent = new AutofillSaveIbanBottomSheetContent(null, null);
        mMediator =
                new AutofillSaveIbanBottomSheetMediator(
                        mDelegate,
                        mBottomSheetContent,
                        mUiController,
                        mLayoutStateProvider,
                        mTabModel,
                        /* isServerSave= */ true);
    }

    @Test
    public void testRequestShowContent_showsContent() {
        HistogramWatcher promptOfferHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_OFFER_HISTOGRAM
                                + ".Upload.FirstShow",
                        SaveIbanPromptOffer.SHOWN);

        when(mUiController.requestShowContentWithResult(
                        any(AutofillSaveIbanBottomSheetContent.class), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.SHOWN);

        assertTrue(mMediator.requestShowContent());

        verify(mUiController)
                .requestShowContentWithResult(mBottomSheetContent, /* animate= */ true);
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mUiController, never()).removeObserver(mMediator);
        verify(mLayoutStateProvider, never()).removeObserver(mMediator);
        verify(mTabModel, never()).removeObserver(mMediator);
        verify(mDelegate, never()).onUiIgnored();
        promptOfferHistogramWatcher.assertExpected();
    }

    @Test
    public void testRequestShowContent_queued_retractsWithoutReportingIgnored() {
        HistogramWatcher promptResultHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_HISTOGRAM
                                + ".Upload.FirstShow",
                        SaveIbanPromptResult.UNKNOWN);

        when(mUiController.requestShowContentWithResult(
                        any(AutofillSaveIbanBottomSheetContent.class), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        assertFalse(mMediator.requestShowContent());

        InOrder inOrder = inOrder(mUiController, mLayoutStateProvider, mTabModel);
        inOrder.verify(mUiController)
                .requestShowContentWithResult(mBottomSheetContent, /* animate= */ true);
        inOrder.verify(mUiController)
                .hideContent(mBottomSheetContent, /* animate= */ false, StateChangeReason.NONE);
        inOrder.verify(mUiController).removeObserver(mMediator);
        inOrder.verify(mLayoutStateProvider).removeObserver(mMediator);
        inOrder.verify(mTabModel).removeObserver(mMediator);
        promptResultHistogramWatcher.assertExpected();

        // The user never saw the prompt, so it is not reported as ignored, neither now nor by a
        // later event.
        mMediator.onSheetClosed(StateChangeReason.NONE);
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testRequestShowContent_failed_doesNotReportIgnored() {
        HistogramWatcher promptResultHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_HISTOGRAM
                                + ".Upload.FirstShow",
                        SaveIbanPromptResult.UNKNOWN);

        when(mUiController.requestShowContentWithResult(
                        any(AutofillSaveIbanBottomSheetContent.class), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        assertFalse(mMediator.requestShowContent());

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        InOrder inOrder = inOrder(mUiController, mLayoutStateProvider, mTabModel);
        inOrder.verify(mUiController)
                .requestShowContentWithResult(mBottomSheetContent, /* animate= */ true);
        inOrder.verify(mUiController).removeObserver(mMediator);
        inOrder.verify(mLayoutStateProvider).removeObserver(mMediator);
        inOrder.verify(mTabModel).removeObserver(mMediator);
        promptResultHistogramWatcher.assertExpected();

        mMediator.onSheetClosed(StateChangeReason.NONE);
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testHide_hidesBottomSheetContent() {
        mMediator.hide(BottomSheetController.StateChangeReason.NONE);

        verify(mUiController)
                .hideContent(
                        mBottomSheetContent,
                        /* animate= */ true,
                        BottomSheetController.StateChangeReason.NONE);
    }

    @Test
    public void testOnAccepted_emptyNickname() {
        HistogramWatcher promptResultHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_HISTOGRAM
                                + ".Upload.FirstShow",
                        SaveIbanPromptResult.ACCEPTED);
        HistogramWatcher nicknameHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_FOR_SAVE_WITH_NICKNAME_HISTOGRAM
                                + ".Upload.SavedWithNickname",
                        false);

        mMediator.onAccepted("");

        promptResultHistogramWatcher.assertExpected();
        nicknameHistogramWatcher.assertExpected();
    }

    @Test
    public void testOnAccepted_nicknameAvailable() {
        HistogramWatcher promptResultHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_HISTOGRAM
                                + ".Upload.FirstShow",
                        SaveIbanPromptResult.ACCEPTED);
        HistogramWatcher nicknameHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_FOR_SAVE_WITH_NICKNAME_HISTOGRAM
                                + ".Upload.SavedWithNickname",
                        true);

        mMediator.onAccepted("My iban");

        promptResultHistogramWatcher.assertExpected();
        nicknameHistogramWatcher.assertExpected();
    }

    @Test
    public void testOnCanceled() {
        HistogramWatcher promptResultHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        AutofillSaveIbanBottomSheetMediator.SAVE_IBAN_PROMPT_RESULT_HISTOGRAM
                                + ".Upload.FirstShow",
                        SaveIbanPromptResult.CANCELLED);

        mMediator.onCanceled();

        promptResultHistogramWatcher.assertExpected();
    }

    @Test
    public void testDidSelectTab_otherTab_hidesContentOnceAndReportsIgnored() {
        when(mTab.getId()).thenReturn(2);

        mMediator.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 1);

        verify(mUiController, times(1))
                .hideContent(
                        mBottomSheetContent,
                        /* animate= */ true,
                        StateChangeReason.INTERACTION_COMPLETE);
        // The content may still have been queued, in which case the controller does not notify
        // onSheetClosed(). Native must be told that no decision will come.
        verify(mDelegate, times(1)).onUiIgnored();
        verifyNoMoreInteractions(mDelegate);
        verify(mUiController).removeObserver(mMediator);
        verify(mLayoutStateProvider).removeObserver(mMediator);
        verify(mTabModel).removeObserver(mMediator);
    }

    @Test
    public void testDidSelectTab_sameTab_doesNothing() {
        when(mTab.getId()).thenReturn(1);

        mMediator.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 1);

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testOnStartedShowing_nonBrowsingLayout_hidesContentOnceAndReportsIgnored() {
        mMediator.onStartedShowing(LayoutType.HUB);

        verify(mUiController, times(1))
                .hideContent(
                        mBottomSheetContent,
                        /* animate= */ true,
                        StateChangeReason.INTERACTION_COMPLETE);
        verify(mDelegate, times(1)).onUiIgnored();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testOnStartedShowing_browsingLayout_doesNothing() {
        mMediator.onStartedShowing(LayoutType.BROWSING);

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testOnSheetClosed_thenHiddenByLayoutChange_reportsIgnoredOnce() {
        // A shown sheet is closed by the controller first, then the layout observer fires.
        mMediator.onSheetContentChanged(mBottomSheetContent);
        mMediator.onSheetClosed(StateChangeReason.NONE);
        mMediator.onStartedShowing(LayoutType.HUB);

        verify(mDelegate, times(1)).onUiIgnored();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testOnSheetClosed_ownContentShowing_backPress_reportsCanceled() {
        mMediator.onSheetContentChanged(mBottomSheetContent);
        mMediator.onSheetClosed(StateChangeReason.BACK_PRESS);

        verify(mDelegate).onUiCanceled();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testOnSheetClosed_beforeOwnContentShown_isIgnored() {
        // The content was requested but is still queued behind another sheet.
        mMediator.onSheetClosed(StateChangeReason.NONE);
        mMediator.onSheetClosed(StateChangeReason.INTERACTION_COMPLETE);
        mMediator.onSheetClosed(StateChangeReason.BACK_PRESS);

        verifyNoInteractions(mDelegate);
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());

        // The prompt is not finished by the foreign close: its own close is still handled.
        mMediator.onSheetContentChanged(mBottomSheetContent);
        mMediator.onSheetClosed(StateChangeReason.BACK_PRESS);
        verify(mDelegate).onUiCanceled();
    }

    @Test
    public void testOnSheetClosed_otherContentShowing_isIgnored() {
        mMediator.onSheetContentChanged(mOtherContent);
        mMediator.onSheetClosed(StateChangeReason.NONE);
        mMediator.onSheetClosed(StateChangeReason.INTERACTION_COMPLETE);

        verifyNoInteractions(mDelegate);

        // The controller notifies onSheetClosed() for the own content before switching to the
        // next one, so a close after the switch away belongs to the other content.
        mMediator.onSheetContentChanged(mBottomSheetContent);
        mMediator.onSheetContentChanged(null);
        mMediator.onSheetClosed(StateChangeReason.NONE);
        verifyNoInteractions(mDelegate);
    }
}
