// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.password_manager;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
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
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.password_manager.CredentialLeakDialogBridge.NativeCredentialLeakDialogViewAndroid;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.lang.ref.WeakReference;

/** Unit tests for {@link CredentialLeakDialogBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CredentialLeakDialogBridgeTest {
    private static final String TEST_TITLE = "Change your password";
    private static final String TEST_DETAILS = "Your password was found in a data breach.";
    private static final String TEST_POSITIVE_BUTTON = "OK";
    private static final String TEST_NEGATIVE_BUTTON = "Cancel";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WindowAndroid mWindowAndroid;

    private final UnownedUserDataHost mUnownedUserDataHost = new UnownedUserDataHost();

    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private View mContentView;
    private ModalDialogManager mModalDialogManager;
    private JniRawPtr<NativeCredentialLeakDialogViewAndroid> mNativeDialog;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mContentView = mActivity.findViewById(android.R.id.content);
        assertNotNull(mContentView);
        mModalDialogManager =
                new ModalDialogManager(
                        mock(ModalDialogManager.Presenter.class),
                        ModalDialogManager.ModalDialogType.APP);
        mNativeDialog = spy(JniRawPtr.createForTesting(1L));
    }

    @After
    public void tearDown() {
        if (!mActivity.isDestroyed()) {
            mActivityController.destroy();
        }
    }

    @Test
    public void testCreateReturnsNullWhenModalDialogManagerIsNull() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(null);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        assertNull(CredentialLeakDialogBridge.create(mWindowAndroid, mNativeDialog));
        verify(mNativeDialog).release();
    }

    @Test
    public void testCreateReturnsNullWhenActivityIsNull() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(null));

        assertNull(CredentialLeakDialogBridge.create(mWindowAndroid, mNativeDialog));
        verify(mNativeDialog).release();
    }

    @Test
    public void testCreateReturnsNullWhenActivityIsFinishing() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        mActivity.finish();
        assertTrue(mActivity.isFinishing());

        assertNull(CredentialLeakDialogBridge.create(mWindowAndroid, mNativeDialog));
        verify(mNativeDialog).release();
    }

    @Test
    public void testCreateReturnsNullWhenActivityIsDestroyed() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        mActivityController.destroy();
        assertTrue(mActivity.isDestroyed());

        assertNull(CredentialLeakDialogBridge.create(mWindowAndroid, mNativeDialog));
        verify(mNativeDialog).release();
    }

    @Test
    public void testCreateReturnsNullWhenContentViewIsNull() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        mContentView.setId(View.NO_ID);
        assertNull(mActivity.findViewById(android.R.id.content));

        assertNull(CredentialLeakDialogBridge.create(mWindowAndroid, mNativeDialog));
        verify(mNativeDialog).release();
    }

    @Test
    public void testShowDialogReturnsFalseWhenActivityBecomesNull() {
        CredentialLeakDialogBridge bridge = createBridge();
        assertFalse(Shadows.shadowOf(mContentView).getOnLayoutChangeListeners().isEmpty());

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(null));
        assertFalse(
                bridge.showDialog(
                        TEST_TITLE, TEST_DETAILS, TEST_POSITIVE_BUTTON, TEST_NEGATIVE_BUTTON));
        assertFalse(mModalDialogManager.isShowing());

        bridge.destroy();
        verify(mNativeDialog).release();
        assertTrue(Shadows.shadowOf(mContentView).getOnLayoutChangeListeners().isEmpty());
    }

    @Test
    public void testShowDialogReturnsFalseWhenActivityIsFinishing() {
        CredentialLeakDialogBridge bridge = createBridge();

        mActivity.finish();
        assertTrue(mActivity.isFinishing());
        assertFalse(
                bridge.showDialog(
                        TEST_TITLE, TEST_DETAILS, TEST_POSITIVE_BUTTON, TEST_NEGATIVE_BUTTON));
        assertFalse(mModalDialogManager.isShowing());

        bridge.destroy();
        verify(mNativeDialog).release();
        assertTrue(Shadows.shadowOf(mContentView).getOnLayoutChangeListeners().isEmpty());
    }

    @Test
    public void testShowDialogReturnsFalseWhenActivityIsDestroyed() {
        CredentialLeakDialogBridge bridge = createBridge();

        mActivityController.destroy();
        assertTrue(mActivity.isDestroyed());
        assertFalse(
                bridge.showDialog(
                        TEST_TITLE, TEST_DETAILS, TEST_POSITIVE_BUTTON, TEST_NEGATIVE_BUTTON));
        assertFalse(mModalDialogManager.isShowing());

        bridge.destroy();
        verify(mNativeDialog).release();
        assertTrue(Shadows.shadowOf(mContentView).getOnLayoutChangeListeners().isEmpty());
    }

    @Test
    public void testShowDialogReturnsTrueAndShowsDialog() {
        CredentialLeakDialogBridge bridge = createBridge();

        assertTrue(
                bridge.showDialog(
                        TEST_TITLE, TEST_DETAILS, TEST_POSITIVE_BUTTON, TEST_NEGATIVE_BUTTON));
        assertTrue(mModalDialogManager.isShowing());

        bridge.destroy();
        verify(mNativeDialog).release();
        assertFalse(mModalDialogManager.isShowing());
    }

    private CredentialLeakDialogBridge createBridge() {
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUnownedUserDataHost);

        CredentialLeakDialogBridge bridge =
                CredentialLeakDialogBridge.create(mWindowAndroid, mNativeDialog);
        assertNotNull(bridge);
        verify(mNativeDialog, never()).release();
        return bridge;
    }
}
