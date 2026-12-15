// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.mandatory_reauth;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.is;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.autofill.PaymentsUiClosedReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;

/** Tests for {@link MandatoryReauthOptInBottomSheetViewBridge} */
@RunWith(BaseRobolectricTestRunner.class)
public class MandatoryReauthOptInBottomSheetModuleTest {
    private MandatoryReauthOptInBottomSheetViewBridge mViewBridge;
    ArgumentCaptor<BottomSheetContent> mContentCaptor =
            ArgumentCaptor.forClass(BottomSheetContent.class);
    private final ArgumentCaptor<BottomSheetObserver> mObserverCaptor =
            ArgumentCaptor.forClass(BottomSheetObserver.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BottomSheetController mController;
    @Mock private BottomSheetContent mOtherSheetContent;
    @Mock private MandatoryReauthOptInBottomSheetControllerBridge.Natives mControllerBridgeJniMock;

    private JniRawPtr<
                    MandatoryReauthOptInBottomSheetControllerBridge
                            .NativeMandatoryReauthBubbleControllerImpl>
            mPlaceholderNativePointer;

    @Before
    public void setUp() {
        MandatoryReauthOptInBottomSheetControllerBridgeJni.setInstanceForTesting(
                mControllerBridgeJniMock);
        mPlaceholderNativePointer = JniRawPtr.createForTesting(1L);
        setUpBottomSheetController();
        mViewBridge =
                new MandatoryReauthOptInBottomSheetViewBridge(
                        new MandatoryReauthOptInBottomSheetCoordinator(
                                Robolectric.buildActivity(Activity.class).get(),
                                mController,
                                new MandatoryReauthOptInBottomSheetControllerBridge(
                                        mPlaceholderNativePointer)));
    }

    @After
    public void tearDown() {
        mPlaceholderNativePointer.release();
    }

    private void setUpBottomSheetController() {
        when(mController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);
    }

    private void showAndCaptureContentAndObserver(@ShowContentResult int result) {
        when(mController.requestShowContentWithResult(any(), anyBoolean())).thenReturn(result);
        assertTrue(mViewBridge.show());
        verify(mController).requestShowContentWithResult(mContentCaptor.capture(), eq(true));
        verify(mController).addObserver(mObserverCaptor.capture());
    }

    private void verifyNotClosed() {
        verify(mController, never()).removeObserver(any());
        verify(mController, never()).hideContent(any(), anyBoolean());
        verify(mController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mControllerBridgeJniMock, never()).onClosed(any(), anyInt());
    }

    private void verifyClosedInOrder(
            @StateChangeReason int hideReason, @PaymentsUiClosedReason int closedReason) {
        InOrder inOrder = inOrder(mController, mControllerBridgeJniMock);
        inOrder.verify(mController).removeObserver(mObserverCaptor.getValue());
        inOrder.verify(mController)
                .hideContent(mContentCaptor.getValue(), /* animate= */ true, hideReason);
        inOrder.verify(mControllerBridgeJniMock).onClosed(mPlaceholderNativePointer, closedReason);
    }

    @Test
    public void testShowsBottomSheet() {
        assertTrue(mViewBridge.show());

        verify(mController).requestShowContentWithResult(any(), eq(true));
        verify(mController).addObserver(any());
        verifyNotClosed();
    }

    @Test
    public void testShowsBottomSheetQueued() {
        showAndCaptureContentAndObserver(ShowContentResult.QUEUED);

        verifyNotClosed();
    }

    @Test
    public void testShowsBottomSheetFailed() {
        when(mController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        assertFalse(mViewBridge.show());

        verify(mController).requestShowContentWithResult(any(), eq(true));
        verify(mController, never()).addObserver(any());
        verifyNotClosed();
    }

    @Test
    public void testOtherSheetClosedIgnored() {
        showAndCaptureContentAndObserver(ShowContentResult.SHOWN);

        when(mController.getCurrentSheetContent()).thenReturn(mOtherSheetContent);
        mObserverCaptor.getValue().onSheetClosed(StateChangeReason.SWIPE);

        verifyNotClosed();
    }

    @Test
    public void testCloseRemovesObserverHidesAndNotifiesDelegate() {
        showAndCaptureContentAndObserver(ShowContentResult.QUEUED);

        mViewBridge.close();

        verifyClosedInOrder(StateChangeReason.NONE, PaymentsUiClosedReason.NOT_INTERACTED);
    }

    @Test
    public void testBottomSheetContents() {
        mViewBridge.show();

        verify(mController).requestShowContentWithResult(mContentCaptor.capture(), anyBoolean());

        TextView titleView = (TextView) getView(R.id.mandatory_reauth_opt_in_title);
        TextView explanationView = (TextView) getView(R.id.mandatory_reauth_opt_in_explanation);

        // Check that the custom view contains the expected title and explanation.
        assertThat(titleView.getText(), is("Verify it's you to autofill payment methods?"));
        assertThat(
                explanationView.getText(),
                is(
                        "For added protection, always use your fingerprint, face, or other screen"
                                + " lock when you pay using autofill"));

        Button acceptButton = (Button) getView(R.id.mandatory_reauth_opt_in_accept_button);
        Button cancelButton = (Button) getView(R.id.mandatory_reauth_opt_in_cancel_button);

        // Check that the accept/cancel buttons are correctly shown.
        assertThat(acceptButton.getText(), is("Turn on"));
        assertThat(cancelButton.getText(), is("No thanks"));
    }

    @Test
    public void testPromptAcceptedByUser() {
        mViewBridge.show();

        verify(mController).requestShowContentWithResult(mContentCaptor.capture(), anyBoolean());
        verify(mController).addObserver(mObserverCaptor.capture());

        Button acceptButton = (Button) getView(R.id.mandatory_reauth_opt_in_accept_button);
        acceptButton.performClick();

        // Verify that when the accept button is clicked, user acceptance is relayed via the
        // delegate.
        verifyClosedInOrder(
                StateChangeReason.INTERACTION_COMPLETE, PaymentsUiClosedReason.ACCEPTED);
    }

    @Test
    public void testPromptCancelledByUser() {
        mViewBridge.show();

        verify(mController).requestShowContentWithResult(mContentCaptor.capture(), anyBoolean());
        verify(mController).addObserver(mObserverCaptor.capture());

        Button cancelButton = (Button) getView(R.id.mandatory_reauth_opt_in_cancel_button);
        cancelButton.performClick();

        // Verify that when the cancel button is clicked, user cancellation is relayed via the
        // delegate.
        verifyClosedInOrder(
                StateChangeReason.INTERACTION_COMPLETE, PaymentsUiClosedReason.CANCELLED);
    }

    @Test
    public void testPromptClosedByUser() {
        showAndCaptureContentAndObserver(ShowContentResult.SHOWN);
        when(mController.getCurrentSheetContent()).thenReturn(mContentCaptor.getValue());

        mObserverCaptor.getValue().onSheetClosed(StateChangeReason.SWIPE);

        verify(mController).removeObserver(mObserverCaptor.getValue());
        // Verify that when the bottom sheet is closed without explicit user selection, the close
        // event is relayed via the delegate.
        verify(mControllerBridgeJniMock)
                .onClosed(mPlaceholderNativePointer, PaymentsUiClosedReason.CLOSED);
    }

    @Test
    public void testPromptClosedWithoutInteraction() {
        showAndCaptureContentAndObserver(ShowContentResult.SHOWN);
        when(mController.getCurrentSheetContent()).thenReturn(mContentCaptor.getValue());

        mObserverCaptor.getValue().onSheetClosed(StateChangeReason.NONE);

        verify(mController).removeObserver(mObserverCaptor.getValue());
        // Verify that when the bottom sheet is closed without user interaction, the close
        // event is relayed via the delegate.
        verify(mControllerBridgeJniMock)
                .onClosed(mPlaceholderNativePointer, PaymentsUiClosedReason.NOT_INTERACTED);
    }

    private View getView(int viewId) {
        View view = mContentCaptor.getValue().getContentView();
        assertNotNull(view);

        return view.findViewById(viewId);
    }
}
