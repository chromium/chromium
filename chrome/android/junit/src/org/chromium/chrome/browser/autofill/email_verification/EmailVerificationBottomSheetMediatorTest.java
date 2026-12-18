// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.text.Spanned;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillSheetUiController;
import org.chromium.components.autofill.EmailVerificationPermissionUiStatus;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;

/** Unit tests for {@link EmailVerificationBottomSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class EmailVerificationBottomSheetMediatorTest {
    private static final String TEST_TITLE = "Verify this email automatically?";
    private static final String TEST_LINK_TEXT = "Learn more and manage in settings";
    private static final String TEST_DESCRIPTION =
            "While you're signed in, google.com can confirm test@example.com on supported sites so"
                    + " you don't have to check your inbox. "
                    + TEST_LINK_TEXT;
    private static final int TEST_LINK_START = TEST_DESCRIPTION.indexOf(TEST_LINK_TEXT);
    private static final int TEST_LINK_END = TEST_LINK_START + TEST_LINK_TEXT.length();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private EmailVerificationBottomSheetContent mContent;
    @Mock private AutofillSheetUiController mUiController;
    @Mock private EmailVerificationBottomSheetCoordinator.Delegate mDelegate;

    private Activity mActivity;
    private EmailVerificationBottomSheetMediator mMediator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mMediator =
                new EmailVerificationBottomSheetMediator(
                        mActivity,
                        TEST_TITLE,
                        TEST_DESCRIPTION,
                        TEST_LINK_START,
                        TEST_LINK_END,
                        mContent,
                        mUiController,
                        mDelegate);
    }

    @Test
    public void testModelInitialization() {
        PropertyModel model = mMediator.getModel();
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
    }

    @Test
    public void testModelConfirmCallback_triggersOnAccepted() {
        PropertyModel model = mMediator.getModel();
        Runnable confirmCallback =
                model.get(EmailVerificationBottomSheetProperties.ON_CONFIRM_CLICKED);
        assertNotNull(confirmCallback);
        confirmCallback.run();

        verify(mDelegate).onUiAccepted();
    }

    @Test
    public void testModelCancelCallback_triggersOnDeclined() {
        PropertyModel model = mMediator.getModel();
        Runnable cancelCallback =
                model.get(EmailVerificationBottomSheetProperties.ON_CANCEL_CLICKED);
        assertNotNull(cancelCallback);
        cancelCallback.run();

        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.DECLINED);
    }

    @Test
    public void testRequestShowContent_shown() {
        when(mUiController.requestShowContentWithResult(eq(mContent), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.SHOWN);

        mMediator.requestShowContent();

        verify(mUiController).requestShowContentWithResult(eq(mContent), /* animate= */ eq(true));
        verify(mUiController).addObserver(mMediator);
        verify(mDelegate).onUiShown();
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate, never()).onUiDismissed(anyInt());
    }

    @Test
    public void testRequestShowContent_queued() {
        when(mUiController.requestShowContentWithResult(eq(mContent), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.QUEUED);

        mMediator.requestShowContent();

        InOrder inOrder = inOrder(mUiController, mDelegate);
        inOrder.verify(mUiController)
                .requestShowContentWithResult(eq(mContent), /* animate= */ eq(true));
        inOrder.verify(mUiController)
                .hideContent(eq(mContent), /* animate= */ eq(false), eq(StateChangeReason.NONE));
        inOrder.verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);
        verify(mUiController, never()).addObserver(any());
        verify(mDelegate, never()).onUiShown();
    }

    @Test
    public void testRequestShowContent_failed() {
        when(mUiController.requestShowContentWithResult(eq(mContent), /* animate= */ eq(true)))
                .thenReturn(ShowContentResult.FAILED);

        mMediator.requestShowContent();

        verify(mUiController).requestShowContentWithResult(eq(mContent), /* animate= */ eq(true));
        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);
        verify(mUiController, never()).addObserver(any());
        verify(mUiController, never()).removeObserver(any());
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate, never()).onUiShown();
    }

    @Test
    public void testOnAccepted() {
        mMediator.onAccepted();

        verify(mUiController, never()).removeObserver(mMediator);
        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate).onUiAccepted();
        assertTrue(
                mMediator
                        .getModel()
                        .get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));
    }

    @Test
    public void testOnAccepted_whileLoading_isNoOp() {
        mMediator.onAccepted();
        mMediator.onAccepted();

        verify(mDelegate, times(1)).onUiAccepted();
    }

    @Test
    public void testDismissalOnResponse() {
        mMediator.onAccepted();
        assertTrue(
                mMediator
                        .getModel()
                        .get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));

        mMediator.hide();

        verify(mUiController).removeObserver(mMediator);
        verify(mUiController)
                .hideContent(
                        eq(mContent),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.ALLOWED);
        assertFalse(
                mMediator
                        .getModel()
                        .get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));
    }

    @Test
    public void testOnDeclined() {
        mMediator.onDeclined();

        verify(mUiController).removeObserver(mMediator);
        verify(mUiController)
                .hideContent(
                        eq(mContent),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.DECLINED);
    }

    @Test
    public void testOnSheetClosed_userAborted() {
        mMediator.onSheetClosed(StateChangeReason.BACK_PRESS);

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate, times(1)).onUiDismissed(EmailVerificationPermissionUiStatus.USER_ABORTED);
    }

    @Test
    public void testOnSheetClosed_tabGone() {
        mMediator.onSheetClosed(StateChangeReason.NAVIGATION);

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate, times(1)).onUiDismissed(EmailVerificationPermissionUiStatus.TAB_GONE);
    }

    @Test
    public void testOnSheetClosed_other() {
        mMediator.onSheetClosed(StateChangeReason.NONE);

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate, times(1)).onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);
    }

    @Test
    public void testOnSheetClosed_interactionComplete() {
        mMediator.onSheetClosed(StateChangeReason.INTERACTION_COMPLETE);

        verify(mUiController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegate, times(1)).onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);
    }

    @Test
    public void testDismissalOnlyNotifiedOnce() {
        mMediator.onDeclined();
        mMediator.onDeclined();
        mMediator.onSheetClosed(StateChangeReason.BACK_PRESS);

        verify(mDelegate, times(1)).onUiDismissed(EmailVerificationPermissionUiStatus.DECLINED);
    }

    @Test
    public void testHide_beforeAction_dismissesOther() {
        mMediator.hide();

        verify(mUiController).removeObserver(mMediator);
        verify(mUiController)
                .hideContent(
                        eq(mContent),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);
        assertFalse(
                mMediator
                        .getModel()
                        .get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE));
    }

    @Test
    public void testDestroy() {
        mMediator.destroy();

        verify(mUiController).removeObserver(mMediator);
        verify(mUiController)
                .hideContent(eq(mContent), /* animate= */ eq(false), eq(StateChangeReason.NONE));
        verify(mDelegate).onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);
    }

    @Test
    public void testHide_multipleCalls_ignored() {
        mMediator.onAccepted();

        mMediator.hide();
        mMediator.hide();

        verify(mUiController, times(1)).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testDescriptionHasClickableSettingsLinkSpan() {
        CharSequence description =
                mMediator.getModel().get(EmailVerificationBottomSheetProperties.DESCRIPTION);
        assertTrue(description instanceof Spanned);
        Spanned spanned = (Spanned) description;
        ChromeClickableSpan[] spans =
                spanned.getSpans(0, spanned.length(), ChromeClickableSpan.class);
        assertEquals(1, spans.length);
        assertEquals(TEST_LINK_START, spanned.getSpanStart(spans[0]));
        assertEquals(TEST_LINK_END, spanned.getSpanEnd(spans[0]));

        spans[0].onClick(new View(mActivity));

        verify(mDelegate).onSettingsLinkClicked();
    }

    @Test
    public void testOnSettingsLinkClicked_afterDismissed_isIgnored() {
        mMediator.onDeclined();
        mMediator.onSettingsLinkClicked();

        verify(mDelegate, never()).onSettingsLinkClicked();
    }
}
