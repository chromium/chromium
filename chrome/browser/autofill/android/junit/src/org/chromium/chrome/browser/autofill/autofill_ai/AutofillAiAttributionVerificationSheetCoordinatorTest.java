// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.IdRes;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.R;
import org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetCoordinator.Delegate;
import org.chromium.components.autofill.AutofillAiVerificationDecision;
import org.chromium.components.autofill.autofill_ai.EntityAttributeUpdateType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.base.TestActivity;

import java.util.List;

/** Unit tests for {@link AutofillAiAttributionVerificationSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillAiAttributionVerificationSheetCoordinatorTest {
    private static final String SAMPLE_TITLE = "Passport filled with Gemini";
    private static final String SAMPLE_SUBTITLE =
            "From your Photos. To stop seeing this suggestion, remove it from Chrome.";
    private static final List<EntityAttributeUpdateDetails> SAMPLE_ATTRIBUTES =
            List.of(
                    new EntityAttributeUpdateDetails(
                            "Name",
                            "Alex Park",
                            /* oldAttributeValue= */ "",
                            EntityAttributeUpdateType.NEW_ENTITY_ATTRIBUTE_ADDED));

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Delegate mDelegate;

    private TestActivity mActivity;
    private AutofillAiAttributionVerificationSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mCoordinator =
                new AutofillAiAttributionVerificationSheetCoordinator(
                        mActivity, mBottomSheetController, mDelegate);
    }

    @Test
    public void testInitialSetup() {
        assertNotNull(mCoordinator.getPropertyModelForTesting());
        assertNotNull(mCoordinator.getViewForTesting());
    }

    @Test
    public void testRequestShowContent_showsAndExpandsSheet() {
        AutofillAiAttributionVerificationSheetView view = mCoordinator.getViewForTesting();
        when(mBottomSheetController.requestShowContentWithResult(eq(view), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);

        mCoordinator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        verify(mBottomSheetController)
                .requestShowContentWithResult(eq(view), /* animate= */ eq(true));
        verify(mBottomSheetController).expandSheet();
        TextView titleView =
                view.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_title);
        assertEquals(View.VISIBLE, titleView.getVisibility());
        assertEquals(SAMPLE_TITLE, titleView.getText().toString());
        TextView subtitleView =
                view.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_subtitle);
        assertEquals(View.VISIBLE, subtitleView.getVisibility());
        assertEquals(SAMPLE_SUBTITLE, subtitleView.getText().toString());
        LinearLayout attributesCard =
                view.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_attributes);
        assertEquals(View.VISIBLE, attributesCard.getVisibility());
        assertEquals(1, attributesCard.getChildCount());
        View row = attributesCard.getChildAt(0);
        TextView labelView = row.findViewById(R.id.autofill_ai_attribution_verification_row_label);
        TextView valueView = row.findViewById(R.id.autofill_ai_attribution_verification_row_value);
        assertEquals("Name", labelView.getText().toString());
        assertEquals("Alex Park", valueView.getText().toString());
    }

    @Test
    public void testRequestShowContent_queuedRetractsAndNotifiesDelegate() {
        AutofillAiAttributionVerificationSheetView view = mCoordinator.getViewForTesting();
        when(mBottomSheetController.requestShowContentWithResult(eq(view), eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        mCoordinator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        verify(mBottomSheetController).hideContent(eq(view), /* animate= */ eq(false));
        verify(mBottomSheetController, never()).expandSheet();
        verify(mDelegate, times(1)).onDecision(AutofillAiVerificationDecision.DISMISS);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testRequestShowContent_failedNotifiesDelegateWithoutHiding() {
        AutofillAiAttributionVerificationSheetView view = mCoordinator.getViewForTesting();
        when(mBottomSheetController.requestShowContentWithResult(eq(view), eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        mCoordinator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mBottomSheetController, never()).expandSheet();
        verify(mDelegate, times(1)).onDecision(AutofillAiVerificationDecision.DISMISS);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testConfirmButtonClicked_hidesSheetAndNotifiesDelegateOnce() {
        assertButtonClickHidesSheetAndNotifiesDelegateOnce(
                R.id.autofill_ai_attribution_verification_sheet_confirm_button,
                AutofillAiVerificationDecision.CONFIRM);
    }

    @Test
    public void testRemoveButtonClicked_hidesSheetAndNotifiesDelegateOnce() {
        assertButtonClickHidesSheetAndNotifiesDelegateOnce(
                R.id.autofill_ai_attribution_verification_sheet_remove_button,
                AutofillAiVerificationDecision.HIDE);
    }

    @Test
    public void testUndoButtonClicked_hidesSheetAndNotifiesDelegateOnce() {
        assertButtonClickHidesSheetAndNotifiesDelegateOnce(
                R.id.autofill_ai_attribution_verification_sheet_undo_button,
                AutofillAiVerificationDecision.UNDO);
    }

    @Test
    public void testViewDestroyed_notifiesDelegateOnce() {
        AutofillAiAttributionVerificationSheetView view = mCoordinator.getViewForTesting();
        when(mBottomSheetController.requestShowContentWithResult(eq(view), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        mCoordinator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        view.destroy();
        view.destroy();

        verify(mDelegate, times(1)).onDecision(AutofillAiVerificationDecision.DISMISS);
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testDestroy_hidesSheetWithoutNotifyingDelegate() {
        AutofillAiAttributionVerificationSheetView view = mCoordinator.getViewForTesting();
        when(mBottomSheetController.requestShowContentWithResult(eq(view), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        mCoordinator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        mCoordinator.destroy();
        view.destroy();

        verify(mBottomSheetController).hideContent(eq(view), /* animate= */ eq(false));
        verifyNoInteractions(mDelegate);
    }

    private void assertButtonClickHidesSheetAndNotifiesDelegateOnce(
            @IdRes int buttonId, @AutofillAiVerificationDecision int expectedDecision) {
        AutofillAiAttributionVerificationSheetView view = mCoordinator.getViewForTesting();
        when(mBottomSheetController.requestShowContentWithResult(eq(view), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        mCoordinator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        View button = view.getContentView().findViewById(buttonId);
        button.performClick();
        button.performClick();
        view.destroy();

        verify(mBottomSheetController, times(1))
                .hideContent(
                        eq(view),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate, times(1)).onDecision(expectedDecision);
        verifyNoMoreInteractions(mDelegate);
    }
}
