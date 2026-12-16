// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillExpirationDateFixFlowBridge.NativeCardExpirationDateFixFlowViewAndroid;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.ref.WeakReference;

/** Unit tests for {@link AutofillExpirationDateFixFlowBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillExpirationDateFixFlowBridgeTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AutofillExpirationDateFixFlowBridge.Natives mNativeMock;
    @Mock private JniUniquePtr<NativeCardExpirationDateFixFlowViewAndroid> mNativePtr;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;

    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private AutofillExpirationDateFixFlowBridge mBridge;

    @Before
    public void setUp() {
        AutofillExpirationDateFixFlowBridgeJni.setInstanceForTesting(mNativeMock);
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mBridge =
                new AutofillExpirationDateFixFlowBridge(
                        mNativePtr,
                        /* title= */ "Title",
                        /* confirmButtonLabel= */ "Confirm",
                        /* iconId= */ 0,
                        /* cardLabel= */ "Visa **** 1234");
    }

    @After
    public void tearDown() {
        if (mActivity != null && !mActivity.isDestroyed()) {
            mActivityController.destroy();
        }
    }

    @Test
    public void testOnUserAcceptExpirationDate_CallsJni() {
        mBridge.onUserAcceptExpirationDate("01", "2030");
        verify(mNativeMock).onUserAccept(mNativePtr, "01", "2030");
    }

    @Test
    public void testOnUserDismiss_CallsJni() {
        mBridge.onUserDismiss();
        verify(mNativeMock).onUserDismiss(mNativePtr);
    }

    @Test
    public void testOnPromptDismissed_ClearsPointerBeforeDestroy() {
        doAnswer(
                        invocation -> {
                            // Verify re-entrant callbacks during destroy() do not reach JNI or
                            // invoke destroy() again.
                            mBridge.onUserAcceptExpirationDate("01", "2030");
                            mBridge.onUserDismiss();
                            mBridge.onPromptDismissed();
                            return null;
                        })
                .when(mNativePtr)
                .destroy();

        mBridge.onPromptDismissed();
        verify(mNativePtr).destroy();
        verifyNoMoreInteractions(mNativeMock, mNativePtr);
    }

    @Test
    public void testOnPromptDismissed_IgnoresSubsequentCallbacks() {
        mBridge.onPromptDismissed();
        verify(mNativePtr).destroy();

        mBridge.onUserAcceptExpirationDate("01", "2030");
        mBridge.onUserDismiss();
        mBridge.onPromptDismissed();

        verifyNoMoreInteractions(mNativeMock, mNativePtr);
    }

    @Test
    public void testShow_NullActivity_DestroysAsynchronously() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(null));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        mBridge.show(mWindowAndroid);
        verifyNoInteractions(mModalDialogManager);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_FinishingActivity_DestroysAsynchronously() {
        mActivity.finish();
        assertTrue(mActivity.isFinishing());
        assertFalse(mActivity.isDestroyed());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        mBridge.show(mWindowAndroid);
        verifyNoInteractions(mModalDialogManager);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_DestroyedActivity_DestroysAsynchronously() {
        mActivityController.destroy();
        assertFalse(mActivity.isFinishing());
        assertTrue(mActivity.isDestroyed());
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        mBridge.show(mWindowAndroid);
        verifyNoInteractions(mModalDialogManager);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_NullModalDialogManager_DestroysAsynchronously() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(null);

        mBridge.show(mWindowAndroid);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_ValidActivityAndModalDialogManager_ShowsDialog() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        mBridge.show(mWindowAndroid);

        verify(mModalDialogManager).showDialog(any(PropertyModel.class), eq(ModalDialogType.APP));
        ShadowLooper.idleMainLooper();
        verify(mNativePtr, never()).destroy();
    }
}
