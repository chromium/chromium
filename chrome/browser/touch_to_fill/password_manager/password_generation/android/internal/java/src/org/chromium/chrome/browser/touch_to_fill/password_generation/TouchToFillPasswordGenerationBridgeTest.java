// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill.password_generation;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.prefs.PrefService;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Tests for {@link TouchToFillPasswordGenerationBridge} */
@RunWith(BaseRobolectricTestRunner.class)
public class TouchToFillPasswordGenerationBridgeTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private TouchToFillPasswordGenerationBridge.Natives mBridgeJniMock;
    @Mock private WebContents mWebContents;
    @Mock private PrefService mPrefService;
    @Mock private WindowAndroid mWindowAndroid;

    private JniRawPtr<
                    TouchToFillPasswordGenerationBridge
                            .NativeTouchToFillPasswordGenerationBridgeImpl>
            mTestNativePointer;

    private TouchToFillPasswordGenerationBridge mBridge;
    private TestActivity mActivity;

    @Before
    public void setUp() {
        TouchToFillPasswordGenerationBridgeJni.setInstanceForTesting(mBridgeJniMock);
        mTestNativePointer = spy(JniRawPtr.createForTesting(1L));

        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            mBridge =
                                    new TouchToFillPasswordGenerationBridge(
                                            mTestNativePointer,
                                            mBottomSheetController,
                                            mWindowAndroid,
                                            mWebContents,
                                            mPrefService);
                        });
    }

    @After
    public void tearDown() {
        mTestNativePointer.release();
    }

    @Test
    public void testOnDismissed() {
        mBridge.onDismissed(/* passwordAccepted= */ false);
        verify(mBridgeJniMock).onDismissed(mTestNativePointer, /* passwordAccepted= */ false);
    }

    @Test
    public void testOnGeneratedPasswordAccepted() {
        String generatedPassword = "password";
        mBridge.onGeneratedPasswordAccepted(generatedPassword);
        verify(mBridgeJniMock).onGeneratedPasswordAccepted(mTestNativePointer, generatedPassword);
    }

    @Test
    public void testOnGeneratedPasswordRejected() {
        mBridge.onGeneratedPasswordRejected();
        verify(mBridgeJniMock).onGeneratedPasswordRejected(mTestNativePointer);
    }

    @Test
    public void testShowSuccessReturnsTrueAndKeepsNativeBridge() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);

        assertTrue(mBridge.show("password", "test@email.com"));
        verify(mBottomSheetController).requestShowContentWithResult(any(), eq(true));
        verify(mTestNativePointer, never()).release();
    }

    @Test
    public void testShowQueuedRetractsContentReleasesNativeBridgeAndIgnoresSubsequentOnDismissed() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.QUEUED);

        assertFalse(mBridge.show("password", "test@email.com"));
        verify(mBottomSheetController).requestShowContentWithResult(any(), eq(true));
        verify(mBottomSheetController).hideContent(any(), eq(false));
        verify(mTestNativePointer).release();

        mBridge.onDismissed(/* passwordAccepted= */ false);
        verify(mBridgeJniMock, never()).onDismissed(any(), anyBoolean());
    }

    @Test
    public void testShowFailureReleasesNativeBridgeAndIgnoresSubsequentOnDismissed() {
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
        when(mBottomSheetController.requestShowContentWithResult(any(), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        assertFalse(mBridge.show("password", "test@email.com"));
        verify(mBottomSheetController).requestShowContentWithResult(any(), eq(true));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mTestNativePointer).release();

        mBridge.onDismissed(/* passwordAccepted= */ false);
        verify(mBridgeJniMock, never()).onDismissed(any(), anyBoolean());
    }
}
