// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hats;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.CallbackUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.messages.MessageWrapper;
import org.chromium.components.messages.MessagesFactory;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;

/** Unit tests for {@link SurveyUiDelegateBridge} on Java */
@RunWith(BaseRobolectricTestRunner.class)
public class SurveyUiDelegateBridgeUnitTest {
    private static final long TEST_NATIVE_POINTER = 123541L;

    @Rule
    public TestSurveyUtils.TestSurveyComponentRule mSurveyTestRule =
            new TestSurveyUtils.TestSurveyComponentRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private SurveyUiDelegateBridge.Natives mMockSurveyUiDelegateBridge;
    @Mock private ManagedMessageDispatcher mMockMessageDispatcher;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private InsetObserver mInsetObserver;

    private Activity mActivity;
    private WindowAndroid mWindow;

    @Before
    public void setup() {
        SurveyUiDelegateBridgeJni.setInstanceForTesting(mMockSurveyUiDelegateBridge);

        mActivity = Robolectric.buildActivity(Activity.class).get();
        mWindow =
                new ActivityWindowAndroid(
                        mActivity,
                        false,
                        IntentRequestTracker.createFromActivity(mActivity),
                        mInsetObserver,
                        /* occlusionTrackingAllowed= */ true);
        MessagesFactory.attachMessageDispatcher(mWindow, mMockMessageDispatcher);
        TabModelSelectorSupplier.setInstanceForTesting(mTabModelSelector);
    }

    @After
    public void tearDown() {
        MessagesFactory.detachMessageDispatcher(mMockMessageDispatcher);
        mActivity.finish();
        mWindow.destroy();
    }

    @Test
    public void createNativeDelegateBridge() {
        JniRawPtr<SurveyUiDelegateBridge.NativeSurveyUiDelegateAndroid> nativePointer =
                JniRawPtr.createForTesting(TEST_NATIVE_POINTER);
        SurveyUiDelegateBridge delegate = SurveyUiDelegateBridge.create(nativePointer);
        assertNotNull(delegate);

        delegate.showSurveyInvitation(
                CallbackUtils.emptyRunnable(),
                CallbackUtils.emptyRunnable(),
                CallbackUtils.emptyRunnable());
        verify(mMockSurveyUiDelegateBridge)
                .showSurveyInvitation(eq(nativePointer), notNull(), notNull(), notNull());

        delegate.dismiss();
        verify(mMockSurveyUiDelegateBridge).dismiss(eq(nativePointer));

        delegate.clearNativePtr();
    }

    @Test
    public void createBridgeFromMessage_Success() {
        SurveyUiDelegate mockDelegate = Mockito.mock(SurveyUiDelegate.class);
        SurveyUiDelegateBridge.setDelegateForTesting(mockDelegate);
        MessageWrapper wrapper =
                MessageWrapper.createForTesting(/*MessageIdentifier.INVALID_MESSAGE*/ 0);
        SurveyUiDelegateBridge delegate =
                SurveyUiDelegateBridge.createFromMessage(wrapper, mWindow);
        assertNotNull(delegate);

        delegate.showSurveyInvitation(() -> {}, () -> {}, () -> {});
        verify(mockDelegate).showSurveyInvitation(notNull(), notNull(), notNull());

        delegate.dismiss();
        verify(mockDelegate).dismiss();

        verifyNoInteractions(mMockSurveyUiDelegateBridge);
    }

    @Test
    public void createFromMessage_FailedWithoutWindow() {
        MessageWrapper wrapper =
                MessageWrapper.createForTesting(/*MessageIdentifier.INVALID_MESSAGE*/ 0);
        SurveyUiDelegateBridge delegate = SurveyUiDelegateBridge.createFromMessage(wrapper, null);
        assertNull(delegate);
    }

    @Test
    public void createBridgeFromMessage_FailedWithoutTabModel() {
        TabModelSelectorSupplier.setInstanceForTesting(null);
        MessageWrapper wrapper =
                MessageWrapper.createForTesting(/*MessageIdentifier.INVALID_MESSAGE*/ 0);
        SurveyUiDelegateBridge delegate =
                SurveyUiDelegateBridge.createFromMessage(wrapper, mWindow);
        assertNull(delegate);
    }

    @Test
    public void createBridgeFromMessage_FailedWithoutMessageDispatcher() {
        MessagesFactory.detachMessageDispatcher(mMockMessageDispatcher);
        MessageWrapper wrapper =
                MessageWrapper.createForTesting(/*MessageIdentifier.INVALID_MESSAGE*/ 0);
        SurveyUiDelegateBridge delegate =
                SurveyUiDelegateBridge.createFromMessage(wrapper, mWindow);
        assertNull(delegate);
    }
}
