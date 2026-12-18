// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.text.Spanned;
import android.view.View;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinatorProvider;
import org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetBridge.NativeEmailVerificationBottomSheetBridge;
import org.chromium.components.autofill.EmailVerificationPermissionUiStatus;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.text.ChromeClickableSpan;

/** Unit tests for {@link EmailVerificationBottomSheetBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class EmailVerificationBottomSheetBridgeTest {
    private static final String TEST_TITLE = "Verify this email automatically?";
    private static final String TEST_LINK_TEXT = "Learn more and manage in settings";
    private static final String TEST_DESCRIPTION =
            "While you're signed in, google.com can confirm test@example.com on supported sites so"
                    + " you don't have to check your inbox. "
                    + TEST_LINK_TEXT;
    private static final int TEST_LINK_START = TEST_DESCRIPTION.indexOf(TEST_LINK_TEXT);
    private static final int TEST_LINK_END = TEST_LINK_START + TEST_LINK_TEXT.length();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private JniRawPtr<NativeEmailVerificationBottomSheetBridge> mMockPointer;
    @Mock private EmailVerificationBottomSheetBridge.Natives mBridgeNatives;
    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;

    private EmailVerificationBottomSheetBridge mBridge;
    private WindowAndroid mWindow;

    @Before
    public void setUp() {
        EmailVerificationBottomSheetBridgeJni.setInstanceForTesting(mBridgeNatives);
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);
        Activity activity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mWindow = new WindowAndroid(activity, /* occlusionTrackingAllowed= */ true);
        BottomSheetControllerFactory.attach(mWindow, mBottomSheetController);
        AnchoredDialogCoordinatorProvider.attach(mWindow, mAnchoredDialogCoordinator);
        mBridge = new EmailVerificationBottomSheetBridge(mMockPointer, mWindow);
    }

    @After
    public void tearDown() {
        AnchoredDialogCoordinatorProvider.detach(mAnchoredDialogCoordinator);
        BottomSheetControllerFactory.detach(mBottomSheetController);
        mWindow.destroy();
    }

    @Test
    public void testRequestShowContent() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(EmailVerificationBottomSheetContent.class), /* animate= */ eq(true));
        verify(mBridgeNatives).onUiShown(mMockPointer);

        CharSequence description =
                mBridge.getCoordinatorForTesting()
                        .getPropertyModelForTesting()
                        .get(EmailVerificationBottomSheetProperties.DESCRIPTION);
        assertTrue(description instanceof Spanned);
        Spanned spanned = (Spanned) description;
        ChromeClickableSpan[] spans =
                spanned.getSpans(0, spanned.length(), ChromeClickableSpan.class);
        assertEquals(1, spans.length);
        assertEquals(TEST_LINK_START, spanned.getSpanStart(spans[0]));
        assertEquals(TEST_LINK_END, spanned.getSpanEnd(spans[0]));

        spans[0].onClick(new View(mWindow.getContext().get()));
        verify(mBridgeNatives).onSettingsLinkClicked(mMockPointer);
    }

    @Test
    public void testRequestShowContent_whenControllerQueues_hidesContentAndDismisses() {
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.QUEUED);

        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(false),
                        eq(StateChangeReason.NONE));
        verify(mBridgeNatives)
                .onUiDismissed(mMockPointer, EmailVerificationPermissionUiStatus.OTHER);
        verify(mBridgeNatives, never()).onUiShown(any());
    }

    @Test
    public void testRequestShowContent_whenControllerFails_dismissesWithoutHiding() {
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);

        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mBridgeNatives)
                .onUiDismissed(mMockPointer, EmailVerificationPermissionUiStatus.OTHER);
        verify(mBridgeNatives, never()).onUiShown(any());
    }

    @Test
    public void testRequestShowContent_whenAlreadyShowing_isNoOp() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        clearInvocations(mBottomSheetController, mBridgeNatives);

        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);

        verifyNoInteractions(mBottomSheetController);
        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testRequestShowContent_whenNullProvider_callsOnUiDismissedOther() {
        WindowAndroid unattachedWindow =
                new WindowAndroid(
                        Robolectric.buildActivity(Activity.class).create().get(),
                        /* occlusionTrackingAllowed= */ true);
        EmailVerificationBottomSheetBridge bridge =
                new EmailVerificationBottomSheetBridge(mMockPointer, unattachedWindow);

        bridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);

        verify(mBridgeNatives)
                .onUiDismissed(mMockPointer, EmailVerificationPermissionUiStatus.OTHER);
        unattachedWindow.destroy();
    }

    @Test
    public void testHide() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        clearInvocations(mBridgeNatives);
        mBridge.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mBridgeNatives)
                .onUiDismissed(mMockPointer, EmailVerificationPermissionUiStatus.OTHER);
    }

    @Test
    public void testHide_afterAccepted() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        mBridge.getCoordinatorForTesting().getMediatorForTesting().onAccepted();
        clearInvocations(mBridgeNatives);
        mBridge.hide();

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mBridgeNatives)
                .onUiDismissed(mMockPointer, EmailVerificationPermissionUiStatus.ALLOWED);
    }

    @Test
    public void testDestroy() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        mBridge.destroy();

        verify(mBottomSheetController)
                .hideContent(
                        any(EmailVerificationBottomSheetContent.class),
                        /* animate= */ eq(false),
                        eq(StateChangeReason.NONE));
        verify(mBridgeNatives, never()).onUiDismissed(eq(mMockPointer), anyInt());
    }

    @Test
    public void testDestroy_whenCoordinatorHasNotBeenCreated() {
        mBridge.destroy();

        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testDestroy_whenDestroyed() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);

        mBridge.destroy();
        clearInvocations(mBottomSheetController);

        mBridge.destroy();
        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testOnUiShown_callsNativeOnUiShown() {
        mBridge.onUiShown();

        verify(mBridgeNatives).onUiShown(mMockPointer);
    }

    @Test
    public void testOnUiShown_doesNotCallNative_afterDestroy() {
        mBridge.destroy();

        mBridge.onUiShown();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiAccepted_callsNativeOnUiAccepted() {
        mBridge.onUiAccepted();

        verify(mBridgeNatives).onUiAccepted(mMockPointer);
    }

    @Test
    public void testOnUiAccepted_doesNotCallNative_afterDestroy() {
        mBridge.destroy();

        mBridge.onUiAccepted();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnUiDismissed_clearsCoordinator() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        mBridge.onUiDismissed(EmailVerificationPermissionUiStatus.OTHER);

        // Coordinator should be cleared so subsequent requests can be shown.
        clearInvocations(mBottomSheetController, mBridgeNatives);
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(EmailVerificationBottomSheetContent.class), /* animate= */ eq(true));
    }

    @Test
    public void testOnUiDismissed_callsNativeOnUiDismissedWithReason() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        clearInvocations(mBridgeNatives);

        mBridge.onUiDismissed(EmailVerificationPermissionUiStatus.USER_ABORTED);
        verify(mBridgeNatives)
                .onUiDismissed(mMockPointer, EmailVerificationPermissionUiStatus.USER_ABORTED);
    }

    @Test
    public void testOnUiDismissed_doesNotCallNative_afterDestroy() {
        mBridge.requestShowContent(TEST_TITLE, TEST_DESCRIPTION, TEST_LINK_START, TEST_LINK_END);
        clearInvocations(mBridgeNatives);

        mBridge.destroy();
        mBridge.onUiDismissed(EmailVerificationPermissionUiStatus.USER_ABORTED);

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnSettingsLinkClicked_doesNotCallNative_afterDestroy() {
        mBridge.destroy();

        mBridge.onSettingsLinkClicked();

        verifyNoInteractions(mBridgeNatives);
    }
}
