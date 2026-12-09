// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ATTRIBUTES;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.DISMISS_HANDLER;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ON_ACTION_CLICKED;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.SUBTITLE;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.TITLE;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.R;
import org.chromium.components.autofill.AutofillAiVerificationDecision;
import org.chromium.components.autofill.autofill_ai.EntityAttributeUpdateType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.widget.ButtonCompat;

import java.util.Collections;
import java.util.List;

/**
 * Unit tests for {@link AutofillAiAttributionVerificationSheetView} and {@link
 * AutofillAiAttributionVerificationSheetViewBinder}.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillAiAttributionVerificationSheetViewTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Runnable mDismissHandler;
    @Mock private Callback<@AutofillAiVerificationDecision Integer> mOnActionClicked;

    private TestActivity mActivity;
    private PropertyModel mModel;
    private AutofillAiAttributionVerificationSheetView mView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mModel =
                new PropertyModel.Builder(AutofillAiAttributionVerificationSheetProperties.ALL_KEYS)
                        .with(DISMISS_HANDLER, mDismissHandler)
                        .with(ON_ACTION_CLICKED, mOnActionClicked)
                        .build();
        mView = new AutofillAiAttributionVerificationSheetView(mActivity);
        PropertyModelChangeProcessor.create(
                mModel, mView, AutofillAiAttributionVerificationSheetViewBinder::bind);
    }

    @Test
    public void testContentViewAndToolbar() {
        assertNotNull(mView.getContentView());
        assertNull(mView.getToolbarView());
        assertEquals(0, mView.getVerticalScrollOffset());
    }

    @Test
    public void testSheetTypeAndLifecycle() {
        BottomSheetType expectedType =
                new BottomSheetType.Builder().setUserInitiated(true).setModal(false).build();
        assertEquals(expectedType, mView.getSheetType());
        assertFalse(mView.hasCustomLifecycle());
        assertTrue(mView.hasCustomScrimLifecycle());
        assertEquals(BottomSheetContent.ContentPriority.HIGH, mView.getPriority());
        assertFalse(mView.swipeToDismissEnabled());
        assertTrue(mView.showHandlebar());
    }

    @Test
    public void testHeightModesAndPeekHeight() {
        int expectedPeekHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.autofill_ai_attribution_verification_sheet_peek_height);
        assertEquals(expectedPeekHeight, mView.getPeekHeight());
        assertEquals(
                (float) BottomSheetContent.HeightMode.WRAP_CONTENT,
                mView.getFullHeightRatio(),
                /* delta= */ 0.0f);
        assertEquals(
                (float) BottomSheetContent.HeightMode.DISABLED,
                mView.getHalfHeightRatio(),
                /* delta= */ 0.0f);
    }

    @Test
    public void testAccessibilityStringIds() {
        assertEquals(
                R.string.autofill_ai_attribution_verification_sheet_full_height,
                mView.getSheetFullHeightAccessibilityStringId());
        assertEquals(
                R.string.autofill_ai_attribution_verification_sheet_closed,
                mView.getSheetClosedAccessibilityStringId());
        assertEquals(
                R.string.autofill_ai_attribution_verification_sheet_hidden,
                mView.getSheetHiddenAccessibilityStringId());
        assertNotEquals(
                mView.getSheetClosedAccessibilityStringId(),
                mView.getSheetHiddenAccessibilityStringId());
    }

    @Test
    public void testSetTitle_updatesHeadingText() {
        TextView titleView =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_title);
        assertEquals(View.VISIBLE, titleView.getVisibility());
        assertTrue(titleView.isAccessibilityHeading());

        mModel.set(TITLE, "Passport filled with Gemini");
        assertEquals(View.VISIBLE, titleView.getVisibility());
        assertEquals("Passport filled with Gemini", titleView.getText().toString());

        mModel.set(TITLE, "Driver's license filled with Gemini");
        assertEquals(View.VISIBLE, titleView.getVisibility());
        assertEquals("Driver's license filled with Gemini", titleView.getText().toString());
    }

    @Test
    public void testSetSubtitle_updatesText() {
        TextView subtitleView =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_subtitle);
        assertEquals(View.VISIBLE, subtitleView.getVisibility());

        String photosSubtitle =
                "From your Photos. To stop seeing this suggestion, remove it from Chrome.";
        mModel.set(SUBTITLE, photosSubtitle);
        assertEquals(View.VISIBLE, subtitleView.getVisibility());
        assertEquals(photosSubtitle, subtitleView.getText().toString());

        String gmailSubtitle =
                "From your Gmail. To stop seeing this suggestion, remove it from Chrome.";
        mModel.set(SUBTITLE, gmailSubtitle);
        assertEquals(View.VISIBLE, subtitleView.getVisibility());
        assertEquals(gmailSubtitle, subtitleView.getText().toString());
    }

    @Test
    public void testAttributes_hiddenByDefault() {
        LinearLayout attributesCard =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_attributes);
        assertEquals(View.GONE, attributesCard.getVisibility());
        assertEquals(0, attributesCard.getChildCount());
    }

    @Test
    public void testSetAttributes_populatesCardWithRowsInOrder() {
        mModel.set(
                ATTRIBUTES,
                List.of(
                        createAttribute("Name", "Alex Park"),
                        createAttribute("Number", "E12345678")));

        LinearLayout attributesCard =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_attributes);
        assertEquals(View.VISIBLE, attributesCard.getVisibility());
        assertEquals(2, attributesCard.getChildCount());

        View firstRow = attributesCard.getChildAt(0);
        assertTrue(firstRow.isFocusable());
        assertRowText(firstRow, "Name", "Alex Park");

        View secondRow = attributesCard.getChildAt(1);
        assertTrue(secondRow.isFocusable());
        assertRowText(secondRow, "Number", "E12345678");
    }

    @Test
    public void testSetAttributes_replacesExistingRows() {
        mModel.set(
                ATTRIBUTES,
                List.of(
                        createAttribute("Name", "Alex Park"),
                        createAttribute("Number", "E12345678")));
        mModel.set(ATTRIBUTES, List.of(createAttribute("Country", "United States")));

        LinearLayout attributesCard =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_attributes);
        assertEquals(View.VISIBLE, attributesCard.getVisibility());
        assertEquals(1, attributesCard.getChildCount());
        assertRowText(attributesCard.getChildAt(0), "Country", "United States");
    }

    @Test
    public void testSetAttributes_emptyHidesCard() {
        LinearLayout attributesCard =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_attributes);

        mModel.set(ATTRIBUTES, List.of(createAttribute("Name", "Alex Park")));
        assertEquals(View.VISIBLE, attributesCard.getVisibility());
        assertEquals(1, attributesCard.getChildCount());

        mModel.set(ATTRIBUTES, Collections.emptyList());
        assertEquals(View.GONE, attributesCard.getVisibility());
        assertEquals(0, attributesCard.getChildCount());
    }

    @Test
    public void testConfirmButton_displaysLabelAndInvokesCallback() {
        ButtonCompat confirmButton =
                mView.getContentView()
                        .findViewById(
                                R.id.autofill_ai_attribution_verification_sheet_confirm_button);
        assertEquals(View.VISIBLE, confirmButton.getVisibility());
        assertEquals(
                mActivity.getString(R.string.autofill_ai_attribution_verification_sheet_confirm),
                confirmButton.getText().toString());

        confirmButton.performClick();

        verify(mOnActionClicked, times(1)).onResult(AutofillAiVerificationDecision.CONFIRM);
        verifyNoMoreInteractions(mOnActionClicked);
    }

    @Test
    public void testRemoveButton_displaysLabelAndInvokesCallback() {
        ButtonCompat removeButton =
                mView.getContentView()
                        .findViewById(
                                R.id.autofill_ai_attribution_verification_sheet_remove_button);
        assertEquals(View.VISIBLE, removeButton.getVisibility());
        assertEquals(
                mActivity.getString(R.string.autofill_ai_attribution_verification_sheet_remove),
                removeButton.getText().toString());

        removeButton.performClick();

        verify(mOnActionClicked, times(1)).onResult(AutofillAiVerificationDecision.HIDE);
        verifyNoMoreInteractions(mOnActionClicked);
    }

    @Test
    public void testUndoButton_displaysLabelAndInvokesCallback() {
        ButtonCompat undoButton =
                mView.getContentView()
                        .findViewById(R.id.autofill_ai_attribution_verification_sheet_undo_button);
        assertEquals(View.VISIBLE, undoButton.getVisibility());
        assertEquals(
                mActivity.getString(R.string.autofill_ai_attribution_verification_sheet_undo),
                undoButton.getText().toString());

        undoButton.performClick();

        verify(mOnActionClicked, times(1)).onResult(AutofillAiVerificationDecision.UNDO);
        verifyNoMoreInteractions(mOnActionClicked);
    }

    @Test
    public void testDestroy_notifiesBoundDismissHandler() {
        mView.destroy();

        verify(mDismissHandler, times(1)).run();
    }

    private static EntityAttributeUpdateDetails createAttribute(String name, String value) {
        return new EntityAttributeUpdateDetails(
                name,
                value,
                /* oldAttributeValue= */ "",
                EntityAttributeUpdateType.NEW_ENTITY_ATTRIBUTE_ADDED);
    }

    private static void assertRowText(View row, String expectedLabel, String expectedValue) {
        TextView labelView = row.findViewById(R.id.autofill_ai_attribution_verification_row_label);
        TextView valueView = row.findViewById(R.id.autofill_ai_attribution_verification_row_value);
        assertEquals(expectedLabel, labelView.getText().toString());
        assertEquals(expectedValue, valueView.getText().toString());
    }
}
