// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.graphics.Rect;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.bubble.BubbleAnchorSlot;
import org.chromium.ui.bubble.BubbleManagerProvider;
import org.chromium.ui.bubble.BubbleSpec;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.bubble.FakeBubbleManager;

import java.lang.ref.WeakReference;

/** Unit tests for {@link ModalDialogWrapper} bubble hosting and fallback routing. */
@RunWith(BaseRobolectricTestRunner.class)
public class ModalDialogWrapperUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ModalDialogWrapper.Natives mNativeMock;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;

    private UnownedUserDataHost mHost;
    private FakeBubbleManager mFakeBubbleManager;
    private ModalDialogWrapper mWrapper;
    private boolean mNativePtrCleared;

    @Before
    public void setUp() {
        ModalDialogWrapperJni.setInstanceForTesting(mNativeMock);
        mHost = new UnownedUserDataHost();
        mFakeBubbleManager = new FakeBubbleManager();
    }

    @After
    public void tearDown() {
        if (mWrapper != null && !mNativePtrCleared) {
            mWrapper.clearNativePtr();
        }
        mHost.destroy();
    }

    private void stubUnownedUserDataHost() {
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mHost);
    }

    private void attachFakeBubbleManager() {
        stubUnownedUserDataHost();
        BubbleManagerProvider.attach(mWindowAndroid, mFakeBubbleManager);
    }

    private ModalDialogWrapper createWrapper(boolean withModalDialogManager) {
        when(mWindowAndroid.getModalDialogManager())
                .thenReturn(withModalDialogManager ? mModalDialogManager : null);
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<Context>(null));
        JniRawPtr<ModalDialogWrapper.NativeModalDialogWrapper> rawPtr =
                JniRawPtr.createForTesting(0x1234L);
        mWrapper = ModalDialogWrapper.create(rawPtr, mWindowAndroid);
        return mWrapper;
    }

    @Test
    public void testCanShowBubble() {
        stubUnownedUserDataHost();
        assertFalse(ModalDialogWrapper.canShowBubble(mWindowAndroid));

        BubbleManagerProvider.attach(mWindowAndroid, mFakeBubbleManager);
        assertTrue(ModalDialogWrapper.canShowBubble(mWindowAndroid));

        BubbleManagerProvider.detach(mFakeBubbleManager);
        assertFalse(ModalDialogWrapper.canShowBubble(mWindowAndroid));
    }

    @Test
    public void testShowBubble_returnsFalseWhenNoManagerAttached() {
        stubUnownedUserDataHost();
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ false);
        assertFalse(
                wrapper.showBubble(
                        BubbleAnchorSlot.TOP_CENTER, 0, 0, 0, 0, false, true, true, true));
        assertFalse(mFakeBubbleManager.isShowing());
    }

    @Test
    public void testShowBubble_slotAnchorAndCancelOnTouchOutside() {
        attachFakeBubbleManager();
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ false);

        assertTrue(
                wrapper.showBubble(
                        BubbleAnchorSlot.SHARE_BUTTON,
                        /* rectLeftDp= */ 0,
                        /* rectTopDp= */ 0,
                        /* rectRightDp= */ 0,
                        /* rectBottomDp= */ 0,
                        /* hasRect= */ false,
                        /* cancelOnTouchOutside= */ true,
                        /* dismissOnNarrowResize= */ false,
                        /* tabScoped= */ false));

        assertTrue(mFakeBubbleManager.isShowing());
        BubbleSpec spec = mFakeBubbleManager.getShownSpec();
        assertNotNull(spec);
        assertEquals(BubbleAnchorSlot.SHARE_BUTTON, spec.getAnchor().getSlot());
        assertNull(spec.getAnchor().getWindowRectDp());
        assertFalse(spec.shouldDismissOnNarrowResize());
        assertFalse(spec.isTabScoped());

        PropertyModel model = mFakeBubbleManager.getShownModel();
        assertNotNull(model);
        assertTrue(model.get(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE));
    }

    @Test
    public void testShowBubble_windowRectAnchor() {
        attachFakeBubbleManager();
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ false);

        assertTrue(
                wrapper.showBubble(
                        BubbleAnchorSlot.TOP_CENTER,
                        /* rectLeftDp= */ 10,
                        /* rectTopDp= */ 20,
                        /* rectRightDp= */ 110,
                        /* rectBottomDp= */ 70,
                        /* hasRect= */ true,
                        /* cancelOnTouchOutside= */ false,
                        /* dismissOnNarrowResize= */ true,
                        /* tabScoped= */ true));

        BubbleSpec spec = mFakeBubbleManager.getShownSpec();
        assertNotNull(spec);
        assertEquals(new Rect(10, 20, 110, 70), spec.getAnchor().getWindowRectDp());
        assertTrue(spec.shouldDismissOnNarrowResize());
        assertTrue(spec.isTabScoped());
        assertFalse(mFakeBubbleManager.getCancelOnTouchOutside());
    }

    @Test
    public void testOnClick_routesToBubbleManagerAndNotifiesNative() {
        attachFakeBubbleManager();
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ true);
        assertTrue(
                wrapper.showBubble(
                        BubbleAnchorSlot.MENU_BUTTON, 0, 0, 0, 0, false, true, true, true));

        mFakeBubbleManager.clickPositiveButton();

        assertFalse(mFakeBubbleManager.isShowing());
        assertEquals(
                DialogDismissalCause.POSITIVE_BUTTON_CLICKED,
                mFakeBubbleManager.getLastDismissalCause());
        verify(mNativeMock).positiveButtonClicked(org.mockito.ArgumentMatchers.any());
        verify(mNativeMock).destroy(org.mockito.ArgumentMatchers.any());
        verifyNoInteractions(mModalDialogManager);
    }

    @Test
    public void testOnClick_fallsBackToModalDialogManagerWhenNotBubble() {
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ true);
        PropertyModel model = wrapper.getPropertyModel();

        wrapper.onClick(model, ModalDialogProperties.ButtonType.NEGATIVE);

        verify(mModalDialogManager)
                .dismissDialog(model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
    }

    @Test
    public void testDismissBubble_dismissesWithDismissedByNative() {
        attachFakeBubbleManager();
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ false);
        assertTrue(
                wrapper.showBubble(
                        BubbleAnchorSlot.TOP_CENTER, 0, 0, 0, 0, false, true, true, true));

        wrapper.dismissBubble();

        assertFalse(mFakeBubbleManager.isShowing());
        assertEquals(
                DialogDismissalCause.DISMISSED_BY_NATIVE,
                mFakeBubbleManager.getLastDismissalCause());
        verify(mNativeMock)
                .dismissed(
                        org.mockito.ArgumentMatchers.any(),
                        org.mockito.ArgumentMatchers.eq(DialogDismissalCause.DISMISSED_BY_NATIVE));
        verify(mNativeMock).destroy(org.mockito.ArgumentMatchers.any());
    }

    @Test
    public void testClearNativePtr_ignoresSubsequentDismissAndClick() {
        attachFakeBubbleManager();
        ModalDialogWrapper wrapper = createWrapper(/* withModalDialogManager= */ true);
        assertTrue(
                wrapper.showBubble(
                        BubbleAnchorSlot.TOP_CENTER, 0, 0, 0, 0, false, true, true, true));
        PropertyModel model = mFakeBubbleManager.getShownModel();
        assertNotNull(model);

        wrapper.clearNativePtr();
        mNativePtrCleared = true;

        wrapper.onClick(model, ModalDialogProperties.ButtonType.POSITIVE);
        wrapper.onDismiss(model, DialogDismissalCause.TOUCH_OUTSIDE);
        verifyNoInteractions(mNativeMock);
        verifyNoInteractions(mModalDialogManager);
    }

    @Test
    public void testShowBubble_multipleConcurrentBubbles() {
        attachFakeBubbleManager();
        ModalDialogWrapper wrapper1 = createWrapper(/* withModalDialogManager= */ false);
        assertTrue(
                wrapper1.showBubble(
                        BubbleAnchorSlot.SHARE_BUTTON, 0, 0, 0, 0, false, true, true, true));
        PropertyModel model1 = mFakeBubbleManager.getShownModel();
        assertNotNull(model1);

        JniRawPtr<ModalDialogWrapper.NativeModalDialogWrapper> rawPtr2 =
                JniRawPtr.createForTesting(0x5678L);
        ModalDialogWrapper wrapper2 = ModalDialogWrapper.create(rawPtr2, mWindowAndroid);
        assertTrue(
                wrapper2.showBubble(
                        BubbleAnchorSlot.MENU_BUTTON, 0, 0, 0, 0, false, true, true, true));
        PropertyModel model2 = mFakeBubbleManager.getShownModel();
        assertNotNull(model2);

        assertEquals(2, mFakeBubbleManager.getActiveBubbleCount());
        assertTrue(mFakeBubbleManager.isShowing(model1));
        assertTrue(mFakeBubbleManager.isShowing(model2));
        assertSame(model2, mFakeBubbleManager.getShownModel());

        // Dismissing the lower bubble leaves the top bubble active.
        wrapper1.dismissBubble();
        assertFalse(mFakeBubbleManager.isShowing(model1));
        assertTrue(mFakeBubbleManager.isShowing(model2));
        assertEquals(1, mFakeBubbleManager.getActiveBubbleCount());

        wrapper2.dismissBubble();
        wrapper2.clearNativePtr();
        assertFalse(mFakeBubbleManager.isShowing());
        verify(mNativeMock, org.mockito.Mockito.times(2))
                .dismissed(any(), eq(DialogDismissalCause.DISMISSED_BY_NATIVE));
        verify(mNativeMock, org.mockito.Mockito.times(2)).destroy(any());
    }
}
