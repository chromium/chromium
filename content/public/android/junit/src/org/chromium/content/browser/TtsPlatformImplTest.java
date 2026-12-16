// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.speech.tts.TextToSpeech;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.content.common.ContentInternalFeatures;

import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link TtsPlatformImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TtsPlatformImplTest {
    private static final long NATIVE_PTR = 1234L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TtsPlatformImpl.Natives mNativesMock;
    @Mock private TextToSpeech mTtsMock;

    private final AtomicBoolean mFactoryCalled = new AtomicBoolean();
    private final AtomicReference<TextToSpeech.OnInitListener> mCapturedListener =
            new AtomicReference<>();
    private TtsPlatformImpl mTtsPlatform;

    @Before
    public void setUp() {
        TtsPlatformImplJni.setInstanceForTesting(mNativesMock);
        // isLanguageAvailable() must return > 0 for TtsEngine to record a voice.
        lenient()
                .when(mTtsMock.isLanguageAvailable(any(Locale.class)))
                .thenReturn(TextToSpeech.LANG_COUNTRY_AVAILABLE);
        lenient()
                .when(mTtsMock.speak(anyString(), anyInt(), any(), anyString()))
                .thenReturn(TextToSpeech.SUCCESS);
    }

    @After
    public void tearDown() {
        if (mTtsPlatform != null) {
            mTtsPlatform.destroy();
            RobolectricUtil.runAllBackgroundAndUi();
        }
        TtsPlatformImplJni.setInstanceForTesting(null);
    }

    private void createAsyncPlatform() {
        mTtsPlatform =
                TtsPlatformImpl.createForTesting(
                        NATIVE_PTR,
                        (context, listener) -> {
                            mFactoryCalled.set(true);
                            mCapturedListener.set(listener);
                            return mTtsMock;
                        });
    }

    private void deliverOnInit(int status) {
        mCapturedListener.get().onInit(status);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @DisableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testCreateSyncWhenFlagDisabled() {
        createAsyncPlatform();

        assertTrue(mFactoryCalled.get());
        assertFalse(RobolectricUtil.getPausedExecutor().hasQueuedTasks());
        verify(mTtsMock).setOnUtteranceProgressListener(any());
        assertFalse(mTtsPlatform.isInitialized());

        deliverOnInit(TextToSpeech.SUCCESS);

        assertTrue(mTtsPlatform.isInitialized());
        assertTrue(mTtsPlatform.getVoiceCount() > 0);
        verify(mNativesMock).voicesChanged(NATIVE_PTR);
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testCreateAsyncPostsToBackgroundAndInitializesOnInit() {
        createAsyncPlatform();

        // Construction must post binding to the background pool rather than running on UI.
        assertFalse(mFactoryCalled.get());
        assertTrue(RobolectricUtil.getPausedExecutor().hasQueuedTasks());
        assertFalse(mTtsPlatform.isInitialized());

        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(mFactoryCalled.get());
        verify(mTtsMock).setOnUtteranceProgressListener(any());
        assertFalse(mTtsPlatform.isInitialized());

        deliverOnInit(TextToSpeech.SUCCESS);

        assertTrue(mTtsPlatform.isInitialized());
        assertTrue(mTtsPlatform.getVoiceCount() > 0);
        verify(mNativesMock).voicesChanged(NATIVE_PTR);
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testCreateAsyncHandlesSynchronousOnInitInsideFactory() {
        mTtsPlatform =
                TtsPlatformImpl.createForTesting(
                        NATIVE_PTR,
                        (context, listener) -> {
                            listener.onInit(TextToSpeech.SUCCESS);
                            return mTtsMock;
                        });

        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTtsMock).setOnUtteranceProgressListener(any());
        assertTrue(mTtsPlatform.isInitialized());
        verify(mNativesMock).voicesChanged(NATIVE_PTR);
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testCreateAsyncFactoryThrowsException() {
        mTtsPlatform =
                TtsPlatformImpl.createForTesting(
                        NATIVE_PTR,
                        (context, listener) -> {
                            throw new RuntimeException("TTS service unavailable");
                        });

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mTtsPlatform.isInitialized());
        verify(mNativesMock, never()).voicesChanged(anyLong());
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testCreateAsyncOnInitError() {
        createAsyncPlatform();
        RobolectricUtil.runAllBackgroundAndUi();

        deliverOnInit(TextToSpeech.ERROR);

        assertFalse(mTtsPlatform.isInitialized());
        verify(mNativesMock, never()).voicesChanged(anyLong());
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testSpeakQueuedWhileBindingDeliveredAfterInit() {
        createAsyncPlatform();

        assertTrue(mTtsPlatform.speak(7, "hello", "en-US", "", 1.0f, 1.0f, 1.0f));
        verify(mTtsMock, never()).speak(anyString(), anyInt(), any(), anyString());

        RobolectricUtil.runAllBackgroundAndUi();
        deliverOnInit(TextToSpeech.SUCCESS);

        verify(mTtsMock).speak(eq("hello"), eq(TextToSpeech.QUEUE_FLUSH), any(), eq("7"));
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testStopCancelsPendingSpeakWhileBinding() {
        createAsyncPlatform();

        assertTrue(mTtsPlatform.speak(9, "hello", "en-US", "", 1.0f, 1.0f, 1.0f));
        mTtsPlatform.stop();
        RobolectricUtil.runAllBackgroundAndUi();
        deliverOnInit(TextToSpeech.SUCCESS);

        verify(mTtsMock, never()).speak(anyString(), anyInt(), any(), anyString());
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testDestroyWhileBindingShutsDownLateTextToSpeech() {
        createAsyncPlatform();

        mTtsPlatform.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTtsMock).shutdown();
        verify(mNativesMock, never()).voicesChanged(anyLong());
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.OFF_THREAD_ANDROID_TTS_BINDING)
    public void testDestroyAfterCreationBeforeOnInitIgnoresLateOnInit() {
        createAsyncPlatform();
        RobolectricUtil.runAllBackgroundAndUi();

        mTtsPlatform.destroy();
        deliverOnInit(TextToSpeech.SUCCESS);

        assertFalse(mTtsPlatform.isInitialized());
        verify(mNativesMock, never()).voicesChanged(anyLong());
    }
}
