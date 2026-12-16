// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniRawPtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.DangerousDownloadDialogBridge.NativeDangerousDownloadDialogBridge;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.ref.WeakReference;

/** Unit tests for {@link DangerousDownloadDialogBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DangerousDownloadDialogBridgeTest {
    private static final String GUID = "guid";
    private static final String OTHER_GUID = "other_guid";

    /** An activity that owns a {@link ModalDialogManager}. */
    public static class TestActivity extends Activity implements ModalDialogManagerHolder {
        ModalDialogManager mModalDialogManager;

        @Override
        public ModalDialogManager getModalDialogManager() {
            return mModalDialogManager;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DangerousDownloadDialogBridge.Natives mNatives;
    @Mock private JniRawPtr<NativeDangerousDownloadDialogBridge> mNativePtr;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private ModalDialogManager mOtherModalDialogManager;
    @Mock private WindowAndroid mWindowAndroid;

    private DangerousDownloadDialogBridge mBridge;

    @Before
    public void setUp() {
        DangerousDownloadDialogBridgeJni.setInstanceForTesting(mNatives);
        mBridge = DangerousDownloadDialogBridge.create(mNativePtr);
    }

    private static ActivityController<TestActivity> buildActivity(ModalDialogManager manager) {
        ActivityController<TestActivity> controller = Robolectric.buildActivity(TestActivity.class);
        controller.get().mModalDialogManager = manager;
        return controller;
    }

    private void showDialog(String guid, WindowAndroid windowAndroid) {
        mBridge.showDialog(
                windowAndroid,
                guid,
                "file.apk",
                /* totalBytes= */ 100,
                "example.com",
                /* iconId= */ 0,
                /* isDangerous= */ true);
    }

    private static PropertyModel captureShownModel(ModalDialogManager manager) {
        ArgumentCaptor<PropertyModel> captor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(manager).showDialog(captor.capture(), eq(ModalDialogType.APP));
        return captor.getValue();
    }

    private static void click(PropertyModel model, int buttonType) {
        model.get(ModalDialogProperties.CONTROLLER).onClick(model, buttonType);
    }

    @Test
    public void testShowDialog_focusedActivity() {
        buildActivity(mOtherModalDialogManager).setup();
        buildActivity(mModalDialogManager).setup();

        showDialog(GUID, null);
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));
        verify(mOtherModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testShowDialog_windowAndroidActivity() {
        TestActivity windowActivity = buildActivity(mModalDialogManager).setup().get();
        buildActivity(mOtherModalDialogManager).setup();
        // A focused activity without a ModalDialogManager is skipped.
        Robolectric.buildActivity(Activity.class).setup();
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(windowActivity));

        showDialog(GUID, mWindowAndroid);
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));
        verify(mOtherModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testShowDialog_runningActivityFallback() {
        buildActivity(mModalDialogManager).setup();
        Robolectric.buildActivity(Activity.class).setup();

        showDialog(GUID, null);
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));
    }

    @Test
    public void testShowDialog_noResumedActivity_showsPendingDialogsOnResume() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).create();

        showDialog(GUID, null);
        showDialog(OTHER_GUID, null);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());

        controller.start().resume();
        verify(mModalDialogManager, times(2)).showDialog(any(), eq(ModalDialogType.APP));
    }

    @Test
    public void testConfirm_acceptsDownload() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).create();
        showDialog(GUID, null);
        controller.start().resume();

        click(captureShownModel(mModalDialogManager), ModalDialogProperties.ButtonType.POSITIVE);
        verify(mNatives).accepted(mNativePtr, GUID);
        verify(mNatives, never()).cancelled(any(), anyString());

        // The dialog is resolved, so resuming again must not show it a second time.
        controller.pause().resume();
        verify(mModalDialogManager, times(1)).showDialog(any(), anyInt());
    }

    @Test
    public void testCancel_cancelsDownload() {
        buildActivity(mModalDialogManager).setup();
        showDialog(GUID, null);

        click(captureShownModel(mModalDialogManager), ModalDialogProperties.ButtonType.NEGATIVE);
        verify(mNatives).cancelled(mNativePtr, GUID);
        verify(mNatives, never()).accepted(any(), anyString());
    }

    @Test
    public void testCancel_withWindow_closesNewDownloadTab() {
        buildActivity(mModalDialogManager).setup();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        showDialog(GUID, mWindowAndroid);

        click(captureShownModel(mModalDialogManager), ModalDialogProperties.ButtonType.NEGATIVE);
        verify(mNatives).cancelled(mNativePtr, GUID);
        // NewDownloadTab.closeExistingNewDownloadTab() looks up the tab attached to the window.
        verify(mWindowAndroid).getUnownedUserDataHost();
    }

    @Test
    public void testDismissedWithoutDecision_movesToOtherResumedActivity() {
        buildActivity(mModalDialogManager).setup();
        showDialog(GUID, null);
        PropertyModel model = captureShownModel(mModalDialogManager);

        buildActivity(mOtherModalDialogManager).setup();
        model.get(ModalDialogProperties.CONTROLLER)
                .onDismiss(model, DialogDismissalCause.ACTIVITY_DESTROYED);

        verify(mOtherModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));
        verifyNoInteractions(mNatives);
    }

    @Test
    public void testDismissedByUser_waitsForNextResume() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).setup();
        showDialog(GUID, null);
        PropertyModel model = captureShownModel(mModalDialogManager);

        model.get(ModalDialogProperties.CONTROLLER)
                .onDismiss(model, DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);
        verifyNoInteractions(mNatives);
        // The same activity is still resumed, so the dialog is not reshown right away.
        verify(mModalDialogManager, times(1)).showDialog(any(), anyInt());

        controller.pause().resume();
        verify(mModalDialogManager, times(2)).showDialog(any(), eq(ModalDialogType.APP));
    }

    @Test
    public void testDismissDialog_fromNative() {
        buildActivity(mModalDialogManager).setup();
        showDialog(GUID, null);
        PropertyModel model = captureShownModel(mModalDialogManager);

        mBridge.dismissDialog(GUID);
        verify(mModalDialogManager).dismissDialog(model, DialogDismissalCause.DISMISSED_BY_NATIVE);
        verifyNoInteractions(mNatives);
    }

    @Test
    public void testDismissDialog_dropsPendingDialog() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).create();
        showDialog(GUID, null);

        mBridge.dismissDialog(GUID);
        controller.start().resume();
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    public void testDestroy() {
        ActivityController<TestActivity> controller = buildActivity(mModalDialogManager).setup();
        showDialog(GUID, null);
        PropertyModel model = captureShownModel(mModalDialogManager);
        controller.pause();
        showDialog(OTHER_GUID, null);

        mBridge.destroy();
        verify(mNativePtr).release();
        verify(mModalDialogManager).dismissDialog(model, DialogDismissalCause.DISMISSED_BY_NATIVE);

        // Neither the pending dialog nor the dismissed one comes back, and native is not called.
        controller.resume();
        verify(mModalDialogManager, times(1)).showDialog(any(), anyInt());
        click(model, ModalDialogProperties.ButtonType.POSITIVE);
        verifyNoInteractions(mNatives);
    }
}
