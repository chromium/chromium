// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.text.Spanned;
import android.text.method.LinkMovementMethod;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.autofill.EmailVerificationPermissionUiStatus;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;

/** Unit tests for {@link EmailVerificationBottomSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class EmailVerificationBottomSheetCoordinatorTest {
    private static final String TEST_TITLE = "Verify this email automatically?";
    private static final String TEST_LINK_TEXT = "Learn more and manage in settings";
    private static final String TEST_DESCRIPTION =
            "While you're signed in, google.com can confirm test@example.com on supported sites so"
                    + " you don't have to check your inbox. "
                    + TEST_LINK_TEXT;
    private static final int TEST_LINK_START = TEST_DESCRIPTION.indexOf(TEST_LINK_TEXT);
    private static final int TEST_LINK_END = TEST_LINK_START + TEST_LINK_TEXT.length();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private EmailVerificationBottomSheetCoordinator.Delegate mDelegate;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;

    private Activity mActivity;
    private EmailVerificationBottomSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        when(mBottomSheetController.requestShowContent(any(), anyBoolean())).thenReturn(true);
        mActivity = Robolectric.setupActivity(TestActivity.class);
        mCoordinator =
                new EmailVerificationBottomSheetCoordinator(
                        mActivity,
                        TEST_TITLE,
                        TEST_DESCRIPTION,
                        TEST_LINK_START,
                        TEST_LINK_END,
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mDelegate);
    }

    @Test
    public void testRequestShowContent() {
        mCoordinator.requestShowContent();

        verify(mBottomSheetController)
                .requestShowContent(
                        any(EmailVerificationBottomSheetContent.class), /* animate= */ eq(true));
        verify(mDelegate).onUiShown();
    }

    @Test
    public void testHide() {
        mCoordinator.requestShowContent();
        mCoordinator.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
    }

    @Test
    public void testDestroy() {
        mCoordinator.requestShowContent();
        mCoordinator.destroy();

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(false),
                        eq(StateChangeReason.NONE));
    }

    @Test
    public void testModelBinding() {
        PropertyModel model = mCoordinator.getPropertyModelForTesting();
        assertNotNull(model);
        assertEquals(TEST_TITLE, model.get(EmailVerificationBottomSheetProperties.TITLE));
        assertEquals(
                TEST_DESCRIPTION,
                model.get(EmailVerificationBottomSheetProperties.DESCRIPTION).toString());
        assertEquals(
                mActivity.getString(R.string.autofill_email_verifier_prompt_verify),
                model.get(EmailVerificationBottomSheetProperties.CONFIRM_BUTTON_LABEL));
        assertEquals(
                mActivity.getString(R.string.autofill_email_verifier_prompt_not_now),
                model.get(EmailVerificationBottomSheetProperties.CANCEL_BUTTON_LABEL));
        assertFalse(model.get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));

        EmailVerificationBottomSheetView view = mCoordinator.getViewForTesting();
        TextView titleView = view.mContentView.findViewById(R.id.email_verification_title_text);
        assertEquals(TEST_TITLE, titleView.getText().toString());

        TextView descView =
                view.mContentView.findViewById(R.id.email_verification_description_text);
        assertEquals(TEST_DESCRIPTION, descView.getText().toString());
        assertTrue(descView.getMovementMethod() instanceof LinkMovementMethod);

        Button confirmBtn = view.mContentView.findViewById(R.id.email_verification_confirm_button);
        assertEquals(
                mActivity.getString(R.string.autofill_email_verifier_prompt_verify),
                confirmBtn.getText().toString());

        Button cancelBtn = view.mContentView.findViewById(R.id.email_verification_cancel_button);
        assertEquals(
                mActivity.getString(R.string.autofill_email_verifier_prompt_not_now),
                cancelBtn.getText().toString());

        View spinner =
                view.mContentView.findViewById(R.id.email_verification_confirm_button_spinner);
        assertNotNull(spinner);
        assertEquals(View.GONE, spinner.getVisibility());
        assertTrue(confirmBtn.isClickable());
        assertEquals(1f, confirmBtn.getTextScaleX(), 0f);
    }

    @Test
    public void testConfirmButtonClicked() {
        EmailVerificationBottomSheetView view = mCoordinator.getViewForTesting();
        Button confirmBtn = view.mContentView.findViewById(R.id.email_verification_confirm_button);
        Button cancelBtn = view.mContentView.findViewById(R.id.email_verification_cancel_button);
        View spinner =
                view.mContentView.findViewById(R.id.email_verification_confirm_button_spinner);

        confirmBtn.performClick();

        verify(mDelegate).onUiAccepted();
        PropertyModel model = mCoordinator.getPropertyModelForTesting();
        assertTrue(model.get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));
        assertEquals(View.VISIBLE, confirmBtn.getVisibility());
        assertTrue(confirmBtn.isEnabled());
        assertFalse(confirmBtn.isClickable());
        assertEquals(0f, confirmBtn.getTextScaleX(), 0f);
        assertEquals(
                mActivity.getString(R.string.email_verification_loading),
                confirmBtn.getContentDescription());
        assertEquals(View.VISIBLE, spinner.getVisibility());
        assertEquals(View.VISIBLE, cancelBtn.getVisibility());
        assertFalse(cancelBtn.isEnabled());
    }

    @Test
    public void testHide_afterConfirm_resetsLoadingState() {
        EmailVerificationBottomSheetView view = mCoordinator.getViewForTesting();
        Button confirmBtn = view.mContentView.findViewById(R.id.email_verification_confirm_button);
        Button cancelBtn = view.mContentView.findViewById(R.id.email_verification_cancel_button);
        confirmBtn.performClick();

        PropertyModel model = mCoordinator.getPropertyModelForTesting();
        assertTrue(model.get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));

        mCoordinator.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        assertFalse(model.get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));
        View spinner =
                view.mContentView.findViewById(R.id.email_verification_confirm_button_spinner);
        assertEquals(View.GONE, spinner.getVisibility());
        assertEquals(View.VISIBLE, confirmBtn.getVisibility());
        assertTrue(confirmBtn.isEnabled());
        assertTrue(confirmBtn.isClickable());
        assertEquals(1f, confirmBtn.getTextScaleX(), 0f);
        assertNull(confirmBtn.getContentDescription());
        assertEquals(View.VISIBLE, cancelBtn.getVisibility());
        assertTrue(cancelBtn.isEnabled());
    }

    @Test
    public void testCancelButtonClicked() {
        EmailVerificationBottomSheetView view = mCoordinator.getViewForTesting();
        Button cancelBtn = view.mContentView.findViewById(R.id.email_verification_cancel_button);
        cancelBtn.performClick();

        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.DECLINED);
    }

    @Test
    public void testSettingsLinkClicked() {
        EmailVerificationBottomSheetView view = mCoordinator.getViewForTesting();
        TextView descView =
                view.mContentView.findViewById(R.id.email_verification_description_text);
        CharSequence text = descView.getText();
        assertTrue(text instanceof Spanned);
        Spanned spanned = (Spanned) text;
        ChromeClickableSpan[] spans =
                spanned.getSpans(0, spanned.length(), ChromeClickableSpan.class);
        assertEquals(1, spans.length);
        assertEquals(TEST_LINK_START, spanned.getSpanStart(spans[0]));
        assertEquals(TEST_LINK_END, spanned.getSpanEnd(spans[0]));

        spans[0].onClick(descView);

        verify(mDelegate).onSettingsLinkClicked();
    }

    @Test
    public void testEmptyLinkRange_disablesMovementMethodAndLongClick() {
        EmailVerificationBottomSheetCoordinator coordinator =
                new EmailVerificationBottomSheetCoordinator(
                        mActivity,
                        TEST_TITLE,
                        TEST_DESCRIPTION,
                        /* linkStart= */ 0,
                        /* linkEnd= */ 0,
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mDelegate);

        EmailVerificationBottomSheetView view = coordinator.getViewForTesting();
        TextView descView =
                view.mContentView.findViewById(R.id.email_verification_description_text);
        assertEquals(TEST_DESCRIPTION, descView.getText().toString());
        assertNull(descView.getMovementMethod());
        assertFalse(descView.isLongClickable());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({ChromeFeatureList.ANDROID_SAVE_CARD_NON_BLOCKING_DIALOG})
    public void testRequestShowContent_onTablet_usesAnchoredDialog() {
        when(mAnchoredDialogCoordinator.requestShowContent(any())).thenReturn(true);
        Activity tabletActivity = Robolectric.setupActivity(TestActivity.class);
        EmailVerificationBottomSheetCoordinator tabletCoordinator =
                new EmailVerificationBottomSheetCoordinator(
                        tabletActivity,
                        TEST_TITLE,
                        TEST_DESCRIPTION,
                        TEST_LINK_START,
                        TEST_LINK_END,
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mDelegate);

        tabletCoordinator.requestShowContent();

        verify(mAnchoredDialogCoordinator)
                .requestShowContent(any(EmailVerificationBottomSheetContent.class));
        verify(mDelegate).onUiShown();
    }
}
