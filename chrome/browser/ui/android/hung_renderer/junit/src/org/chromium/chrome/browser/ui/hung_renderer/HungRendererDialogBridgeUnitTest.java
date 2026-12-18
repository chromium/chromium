// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hung_renderer;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.graphics.Bitmap;
import android.view.ContextThemeWrapper;

import org.jni_zero.JniRawPtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ui.hung_renderer.HungRendererDialogBridge.NativeHungRendererDialogBridgeAndroid;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.ref.WeakReference;

/** Unit tests for {@link HungRendererDialogBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HungRendererDialogBridgeUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private HungRendererDialogBridge.Natives mNatives;

    private Context mContext;
    private JniRawPtr<NativeHungRendererDialogBridgeAndroid> mNativeBridge;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        RuntimeEnvironment.getApplication(), R.style.Theme_BrowserUI_DayNight);
        mNativeBridge = JniRawPtr.createForTesting();
        HungRendererDialogBridgeJni.setInstanceForTesting(mNatives);
    }

    private void stubWindowAvailable() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mContext));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
    }

    private @Nullable HungRendererDialogBridge showBridge() {
        return HungRendererDialogBridge.show(
                mWindowAndroid,
                mNativeBridge,
                "Page Unresponsive",
                "Message",
                "Wait",
                "Exit page",
                new String[] {"Example"},
                new Bitmap[] {null});
    }

    @Test
    public void testShow_returnsNullWhenWindowUnavailable() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(null));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        assertNull(showBridge());
    }

    @Test
    public void testShow_returnsNullWhenDismissedSynchronously() {
        stubWindowAvailable();
        doAnswer(
                        invocation -> {
                            PropertyModel model = invocation.getArgument(0);
                            model.get(ModalDialogProperties.CONTROLLER)
                                    .onDismiss(model, DialogDismissalCause.TAB_SWITCHED);
                            return null;
                        })
                .when(mModalDialogManager)
                .showDialog(any(), eq(ModalDialogType.TAB));

        assertNull(showBridge());
        verify(mNatives).onSystemDismissed(mNativeBridge);
    }

    @Test
    public void testOnWait_forwardsOnceToNative() {
        stubWindowAvailable();
        HungRendererDialogBridge bridge = showBridge();
        assertNotNull(bridge);

        bridge.onWait();
        bridge.onWait();

        verify(mNatives).onWait(mNativeBridge);
        verify(mNatives, times(1)).onWait(any());
    }

    @Test
    public void testOnExitPages_forwardsToNative() {
        stubWindowAvailable();
        HungRendererDialogBridge bridge = showBridge();
        assertNotNull(bridge);

        bridge.onExitPages();

        verify(mNatives).onExitPages(mNativeBridge);
    }

    @Test
    public void testOnUserDismissed_forwardsToNative() {
        stubWindowAvailable();
        HungRendererDialogBridge bridge = showBridge();
        assertNotNull(bridge);

        bridge.onUserDismissed();

        verify(mNatives).onUserDismissed(mNativeBridge);
    }

    @Test
    public void testOnSystemDismissed_forwardsToNative() {
        stubWindowAvailable();
        HungRendererDialogBridge bridge = showBridge();
        assertNotNull(bridge);

        bridge.onSystemDismissed();

        verify(mNatives).onSystemDismissed(mNativeBridge);
    }

    @Test
    public void testDismiss_clearsNativePointerAndPreventsCallbacks() {
        stubWindowAvailable();
        HungRendererDialogBridge bridge = showBridge();
        assertNotNull(bridge);

        bridge.dismiss();
        bridge.onWait();
        bridge.onExitPages();
        bridge.onUserDismissed();
        bridge.onSystemDismissed();

        verify(mModalDialogManager)
                .dismissDialog(any(), eq(DialogDismissalCause.DISMISSED_BY_NATIVE));
        verify(mNatives, never()).onWait(any());
        verify(mNatives, never()).onExitPages(any());
        verify(mNatives, never()).onUserDismissed(any());
        verify(mNatives, never()).onSystemDismissed(any());
    }
}
