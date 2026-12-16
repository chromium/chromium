// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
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
import org.chromium.chrome.browser.autofill.AutofillNameFixFlowBridge.NativeCardNameFixFlowViewAndroid;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.ref.WeakReference;

/** Unit tests for {@link AutofillNameFixFlowBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillNameFixFlowBridgeTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AutofillNameFixFlowBridge.Natives mNativeMock;
    @Mock private JniUniquePtr<NativeCardNameFixFlowViewAndroid> mNativePtr;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WindowAndroid mOtherWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;

    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private AutofillNameFixFlowBridge mBridge;

    @Before
    public void setUp() {
        AutofillNameFixFlowBridgeJni.setInstanceForTesting(mNativeMock);
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        mBridge = createBridge(mWindowAndroid);
    }

    @After
    public void tearDown() {
        if (mActivity != null && !mActivity.isDestroyed()) {
            mActivityController.destroy();
        }
    }

    private AutofillNameFixFlowBridge createBridge(WindowAndroid windowAndroid) {
        return new AutofillNameFixFlowBridge(
                mNativePtr,
                /* title= */ "Title",
                /* inferredName= */ "Inferred Name",
                /* confirmButtonLabel= */ "Confirm",
                /* iconId= */ 0,
                windowAndroid);
    }

    @Test
    public void testOnUserDismiss_CallsJni() {
        mBridge.onUserDismiss();
        verify(mNativeMock).onUserDismiss(mNativePtr);
    }

    @Test
    public void testOnUserAcceptCardholderName_CallsJni() {
        mBridge.onUserAcceptCardholderName("New Name");
        verify(mNativeMock).onUserAccept(mNativePtr, "New Name");
    }

    @Test
    public void testOnPromptDismissed_CallsJniAndClearsPointer() {
        mBridge.onPromptDismissed();
        verify(mNativePtr).destroy();

        // Subsequent calls should not reach JNI.
        mBridge.onUserDismiss();
        mBridge.onUserAcceptCardholderName("New Name");
        mBridge.onPromptDismissed();

        // Verify no other calls were made to JNI after the first dismiss.
        verifyNoMoreInteractions(mNativeMock, mNativePtr);
    }

    @Test
    public void testShow_NullActivity_ReturnsEarlyAndDestroysAsynchronously() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(null));
        AutofillNameFixFlowBridge bridge = createBridge(mWindowAndroid);
        verify(mNativePtr, never()).destroy();

        bridge.show(mOtherWindowAndroid);
        verifyNoInteractions(mOtherWindowAndroid);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_ActivityClearedBeforeShow_DestroysAsynchronously() {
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
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        mActivity.finish();
        assertTrue(mActivity.isFinishing());
        assertFalse(mActivity.isDestroyed());

        mBridge.show(mWindowAndroid);
        verifyNoInteractions(mModalDialogManager);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_DestroyedActivity_DestroysAsynchronously() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        mActivityController.destroy();
        assertFalse(mActivity.isFinishing());
        assertTrue(mActivity.isDestroyed());

        mBridge.show(mWindowAndroid);
        verifyNoInteractions(mModalDialogManager);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_NullModalDialogManager_DestroysAsynchronously() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(null);

        mBridge.show(mWindowAndroid);
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_SecondCallAfterNullModalDialogManager_ReturnsEarly() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(null);

        mBridge.show(mWindowAndroid);
        mBridge.show(mWindowAndroid);
        verify(mWindowAndroid).getModalDialogManager();
        verify(mNativePtr, never()).destroy();

        ShadowLooper.idleMainLooper();
        verify(mNativePtr).destroy();
    }

    @Test
    public void testShow_ValidActivityAndModalDialogManager_ShowsDialog() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        mBridge.show(mWindowAndroid);

        verify(mModalDialogManager).showDialog(any(PropertyModel.class), eq(ModalDialogType.APP));
        ShadowLooper.idleMainLooper();
        verify(mNativePtr, never()).destroy();
    }
}
