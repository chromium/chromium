// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.add_username_dialog;

import static com.google.common.truth.Truth.assertThat;

import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import androidx.appcompat.app.AppCompatActivity;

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
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.test.util.modaldialog.FakeModalDialogManager;

import java.lang.ref.WeakReference;

/** Tests for {@link AddUsernameDialogBridge} */
@RunWith(BaseRobolectricTestRunner.class)
public class AddUsernameDialogBridgeTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AddUsernameDialogBridge.Natives mBridgeJniMock;
    @Mock private WindowAndroid mWindowAndroid;

    private JniRawPtr<AddUsernameDialogBridge.NativeAddUsernameDialogBridge> mTestNativePointer;

    private final FakeModalDialogManager mModalDialogManager = new FakeModalDialogManager(0);
    private AddUsernameDialogBridge mBridge;

    @Before
    public void setUp() {
        AddUsernameDialogBridgeJni.setInstanceForTesting(mBridgeJniMock);
        mTestNativePointer = JniRawPtr.createForTesting(1L);

        mBridge = new AddUsernameDialogBridge(mTestNativePointer, mWindowAndroid);
    }

    @After
    public void tearDown() {
        mTestNativePointer.release();
    }

    @Test
    public void testOnDialogDismissed() {
        mBridge.onDialogDismissed();
        mBridge.onDialogDismissed();
        verify(mBridgeJniMock, times(1)).onDialogDismissed(mTestNativePointer);
    }

    @Test
    public void testOnDialogAccepted() {
        String username = "username";
        mBridge.onDialogAccepted(username);
        verify(mBridgeJniMock).onDialogAccepted(mTestNativePointer, username);
    }

    @Test
    public void testDialogIsDismissedFromNative() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(createActivity()));

        mBridge.showAddUsernameDialog("username");
        assertThat(mModalDialogManager.getShownDialogModel()).isNotNull();
        mBridge.dismiss();
        assertThat(mModalDialogManager.getShownDialogModel()).isNull();
    }

    @Test
    public void testDismissReleasesNativePointerBeforeClosingDialog() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(createActivity()));

        mBridge.showAddUsernameDialog("password");
        assertThat(mModalDialogManager.getShownDialogModel()).isNotNull();

        mBridge.dismiss();

        assertThat(mModalDialogManager.getShownDialogModel()).isNull();
        verify(mBridgeJniMock, never()).onDialogDismissed(mTestNativePointer);
    }

    @Test
    public void testDismissWithNullContextIsSafe() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<Context>(null));

        mBridge.showAddUsernameDialog("password");
        mBridge.dismiss();

        verify(mBridgeJniMock, never()).onDialogDismissed(mTestNativePointer);
    }

    private static AppCompatActivity createActivity() {
        ActivityController<AppCompatActivity> activityController =
                Robolectric.buildActivity(AppCompatActivity.class);
        // Need to setTheme to Activity in Robolectric test or will get exception: You need to use a
        // Theme.AppCompat theme (or descendant) with this activity.
        activityController.get().setTheme(R.style.Theme_AppCompat_Light);
        return activityController.create().start().resume().visible().get();
    }
}
