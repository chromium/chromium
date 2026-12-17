// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniRawPtr;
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
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.InsecureDownloadDialogBridge.NativeInsecureDownloadDialogBridge;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.ref.WeakReference;

/** Unit tests for {@link InsecureDownloadDialogBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class InsecureDownloadDialogBridgeTest {
    private static final long CALLBACK_ID = 7L;
    private static final long OTHER_CALLBACK_ID = 8L;

    /** An activity that owns a {@link ModalDialogManager}. */
    public static class TestActivity extends Activity implements ModalDialogManagerHolder {
        ModalDialogManager mModalDialogManager;

        @Override
        public ModalDialogManager getModalDialogManager() {
            return mModalDialogManager;
        }
    }

    /**
     * Hands out its {@link ModalDialogManager} once. The bridge reads it when validating the
     * activity and again when building the dialog, so the second read hits the null guard in
     * showDialogInternal().
     */
    public static class OneShotManagerActivity extends TestActivity {
        @Override
        public ModalDialogManager getModalDialogManager() {
            ModalDialogManager manager = mModalDialogManager;
            mModalDialogManager = null;
            return manager;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private InsecureDownloadDialogBridge.Natives mNatives;
    @Mock private JniRawPtr<NativeInsecureDownloadDialogBridge> mNativePtr;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private ModalDialogManager mOtherModalDialogManager;
    @Mock private WindowAndroid mWindowAndroid;

    private InsecureDownloadDialogBridge mBridge;

    @Before
    public void setUp() {
        InsecureDownloadDialogBridgeJni.setInstanceForTesting(mNatives);
        mBridge = new InsecureDownloadDialogBridge(mNativePtr);
    }

    private static ActivityController<TestActivity> buildActivity(ModalDialogManager manager) {
        ActivityController<TestActivity> controller = Robolectric.buildActivity(TestActivity.class);
        controller.get().mModalDialogManager = manager;
        return controller;
    }

    private void showDialog(long callbackId, WindowAndroid windowAndroid) {
        mBridge.showDialog(windowAndroid, "file.apk", /* totalBytes= */ 100, callbackId);
    }

    private static void clickShownDialog(ModalDialogManager manager, int buttonType) {
        ArgumentCaptor<PropertyModel> captor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(manager).showDialog(captor.capture(), eq(ModalDialogType.APP));
        PropertyModel model = captor.getValue();
        model.get(ModalDialogProperties.CONTROLLER).onClick(model, buttonType);
    }

    @Test
    public void testShowDialog_focusedActivity_confirm() {
        buildActivity(mOtherModalDialogManager).setup();
        buildActivity(mModalDialogManager).setup();
        showDialog(CALLBACK_ID, null);

        clickShownDialog(mModalDialogManager, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mNatives).onConfirmed(mNativePtr, CALLBACK_ID, true);
        verify(mOtherModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testShowDialog_focusedActivity_cancel() {
        buildActivity(mModalDialogManager).setup();
        showDialog(CALLBACK_ID, null);

        clickShownDialog(mModalDialogManager, ModalDialogProperties.ButtonType.NEGATIVE);
        verify(mNatives).onConfirmed(mNativePtr, CALLBACK_ID, false);
    }

    @Test
    public void testShowDialog_windowAndroidActivity() {
        TestActivity windowActivity = buildActivity(mModalDialogManager).setup().get();
        buildActivity(mOtherModalDialogManager).setup();
        // A focused activity without a ModalDialogManager is skipped.
        Robolectric.buildActivity(Activity.class).setup();
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(windowActivity));

        showDialog(CALLBACK_ID, mWindowAndroid);
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));
        verify(mOtherModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testShowDialog_runningActivityFallback() {
        buildActivity(mModalDialogManager).setup();
        Robolectric.buildActivity(Activity.class).setup();

        showDialog(CALLBACK_ID, null);
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));
    }

    @Test
    public void testShowDialog_noResumedActivity_showsPendingDialogsOnResume() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).create();
        showDialog(CALLBACK_ID, null);
        showDialog(OTHER_CALLBACK_ID, null);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());

        controller.start().resume();
        verify(mModalDialogManager, times(2)).showDialog(any(), eq(ModalDialogType.APP));

        // The queue was drained, so resuming again must not reshow either dialog.
        controller.pause().resume();
        verifyNoMoreInteractions(mModalDialogManager);
    }

    @Test
    public void testShowDialog_modalDialogManagerGone_declinesDownload() {
        ActivityController<OneShotManagerActivity> controller =
                Robolectric.buildActivity(OneShotManagerActivity.class);
        controller.get().mModalDialogManager = mModalDialogManager;
        controller.setup();

        showDialog(CALLBACK_ID, null);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mNatives).onConfirmed(mNativePtr, CALLBACK_ID, false);
    }

    @Test
    public void testDestroy_declinesPendingDialogsAndReleasesNative() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).create();
        showDialog(CALLBACK_ID, null);

        mBridge.destroy();
        InOrder inOrder = inOrder(mNatives, mNativePtr);
        inOrder.verify(mNatives).onConfirmed(mNativePtr, CALLBACK_ID, false);
        inOrder.verify(mNativePtr).release();

        controller.start().resume();
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testDestroy_ignoresLateDialogResult() {
        buildActivity(mModalDialogManager).setup();
        showDialog(CALLBACK_ID, null);

        mBridge.destroy();
        verify(mNativePtr).release();
        clickShownDialog(mModalDialogManager, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mNatives, never()).onConfirmed(any(), anyLong(), anyBoolean());
    }
}
