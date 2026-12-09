// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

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
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link ReadAloudNativeBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ReadAloudNativeBridgeUnitTest {
    private static final long NATIVE_PTR = 12345L;
    private static final GURL TEST_GURL = JUnitTestGURLs.EXAMPLE_URL;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ReadAloudNativeBridge.Natives mNativeBridgeNatives;
    @Mock private Profile mProfile;
    @Mock private ReadAloudController mController;
    @Mock private WebContents mWebContents;

    private ReadAloudNativeBridge mBridge;

    @Before
    public void setUp() {
        ReadAloudNativeBridgeJni.setInstanceForTesting(mNativeBridgeNatives);
        doAnswer(invocation -> JniRawPtr.createForTesting(NATIVE_PTR))
                .when(mNativeBridgeNatives)
                .init(any(), any());
        when(mWebContents.isDestroyed()).thenReturn(false);

        mBridge = new ReadAloudNativeBridge();
    }

    @After
    public void tearDown() {
        mBridge.destroy();
    }

    @Test
    public void testInitializeAndIsInitialized() {
        assertFalse(mBridge.isInitialized());

        mBridge.initialize(mProfile, mController);

        assertTrue(mBridge.isInitialized());
        verify(mNativeBridgeNatives).init(eq(mProfile), eq(mBridge));
    }

    @Test
    public void testReinitialize_cleansUpPreviousInstance() {
        mBridge.initialize(mProfile, mController);
        assertTrue(mBridge.isInitialized());

        long secondNativePtr = 67890L;
        doAnswer(invocation -> JniRawPtr.createForTesting(secondNativePtr))
                .when(mNativeBridgeNatives)
                .init(any(), any());

        // Re-initializing should destroy the first native instance before creating the second.
        mBridge.initialize(mProfile, mController);

        verify(mNativeBridgeNatives).destroy(any());
        verify(mNativeBridgeNatives, times(2)).init(eq(mProfile), eq(mBridge));
        assertTrue(mBridge.isInitialized());
    }

    @Test
    public void testDestroy() {
        mBridge.initialize(mProfile, mController);
        assertTrue(mBridge.isInitialized());

        mBridge.destroy();

        verify(mNativeBridgeNatives).destroy(any());
        assertFalse(mBridge.isInitialized());

        // Subsequent destroy calls should be safe no-ops.
        mBridge.destroy();
        verify(mNativeBridgeNatives, times(1)).destroy(any());
    }

    @Test
    public void testOutboundCommands_whenInitialized() {
        mBridge.initialize(mProfile, mController);

        mBridge.initializeSession(mWebContents);
        verify(mNativeBridgeNatives).initializeSession(any(), eq(mWebContents));

        mBridge.play(mWebContents);
        verify(mNativeBridgeNatives).play(any(), eq(mWebContents));

        mBridge.pause();
        verify(mNativeBridgeNatives).pause(any());

        mBridge.stop();
        verify(mNativeBridgeNatives).stop(any());

        mBridge.seekToWord(2, 15);
        verify(mNativeBridgeNatives).seekToWord(any(), eq(2), eq(15));

        mBridge.seek(5000L);
        verify(mNativeBridgeNatives).seek(any(), eq(5000L));

        mBridge.seekRelative(200L);
        verify(mNativeBridgeNatives).seekRelative(any(), eq(200L));

        mBridge.setPlaybackRate(1.5f);
        verify(mNativeBridgeNatives).setPlaybackRate(any(), eq(1.5f));

        mBridge.setVoice("voice_1");
        verify(mNativeBridgeNatives).setVoice(any(), eq("voice_1"));

        mBridge.setLanguageCode("es");
        verify(mNativeBridgeNatives).setLanguageCode(any(), eq("es"));

        mBridge.previewVoice("voice_1", "Preview text");
        verify(mNativeBridgeNatives).previewVoice(any(), eq("voice_1"), eq("Preview text"));

        mBridge.pauseVoicePreview();
        verify(mNativeBridgeNatives).pauseVoicePreview(any());

        mBridge.stopVoicePreview();
        verify(mNativeBridgeNatives).stopVoicePreview(any());

        mBridge.setPlaybackMode(1);
        verify(mNativeBridgeNatives).setPlaybackMode(any(), eq(1));

        mBridge.setHighlightingEnabled(true);
        verify(mNativeBridgeNatives).setHighlightingEnabled(any(), eq(true));

        int[] reasons = new int[] {1};
        when(mNativeBridgeNatives.sendAiPlaybackFeedback(
                        any(), eq(mWebContents), eq(2), eq(reasons)))
                .thenReturn(true);
        assertTrue(mBridge.sendAiPlaybackFeedback(mWebContents, 2, reasons));
        verify(mNativeBridgeNatives)
                .sendAiPlaybackFeedback(any(), eq(mWebContents), eq(2), eq(reasons));

        mBridge.checkReadability(TEST_GURL);
        verify(mNativeBridgeNatives).checkReadability(any(), eq(TEST_GURL));

        mBridge.initVoices();
        verify(mNativeBridgeNatives).initVoices(any());
    }

    @Test
    public void testOutboundCommands_whenUninitialized_safeNoOps() {
        assertFalse(mBridge.isInitialized());

        mBridge.play(mWebContents);
        mBridge.pause();
        mBridge.stop();
        mBridge.seekToWord(2, 15);
        mBridge.seek(5000L);
        mBridge.seekRelative(200L);
        mBridge.setPlaybackRate(1.5f);
        mBridge.setVoice("voice_1");
        mBridge.setLanguageCode("es");
        mBridge.previewVoice("voice_1", "Preview text");
        mBridge.pauseVoicePreview();
        mBridge.stopVoicePreview();
        mBridge.setPlaybackMode(1);
        mBridge.setHighlightingEnabled(true);
        assertFalse(mBridge.sendAiPlaybackFeedback(mWebContents, 2, new int[] {1}));
        mBridge.checkReadability(TEST_GURL);
        mBridge.initVoices();

        verify(mNativeBridgeNatives, never()).play(any(), any());
        verify(mNativeBridgeNatives, never()).pause(any());
        verify(mNativeBridgeNatives, never()).stop(any());
        verify(mNativeBridgeNatives, never()).seekToWord(any(), anyInt(), anyInt());
        verify(mNativeBridgeNatives, never()).seek(any(), anyLong());
        verify(mNativeBridgeNatives, never()).seekRelative(any(), anyLong());
        verify(mNativeBridgeNatives, never()).setPlaybackRate(any(), anyFloat());
        verify(mNativeBridgeNatives, never()).setVoice(any(), anyString());
        verify(mNativeBridgeNatives, never()).setLanguageCode(any(), anyString());
        verify(mNativeBridgeNatives, never()).previewVoice(any(), anyString(), anyString());
        verify(mNativeBridgeNatives, never()).pauseVoicePreview(any());
        verify(mNativeBridgeNatives, never()).stopVoicePreview(any());
        verify(mNativeBridgeNatives, never()).setPlaybackMode(any(), anyInt());
        verify(mNativeBridgeNatives, never()).setHighlightingEnabled(any(), anyBoolean());
        verify(mNativeBridgeNatives, never()).sendAiPlaybackFeedback(any(), any(), anyInt(), any());
        verify(mNativeBridgeNatives, never()).checkReadability(any(), any());
        verify(mNativeBridgeNatives, never()).initVoices(any());
    }

    @Test
    public void testSendAiPlaybackFeedback_nullOrDestroyedWebContents_returnsFalse() {
        mBridge.initialize(mProfile, mController);

        assertFalse(mBridge.sendAiPlaybackFeedback(null, 1, new int[0]));

        when(mWebContents.isDestroyed()).thenReturn(true);
        assertFalse(mBridge.sendAiPlaybackFeedback(mWebContents, 1, new int[0]));

        verify(mNativeBridgeNatives, never()).sendAiPlaybackFeedback(any(), any(), anyInt(), any());
    }

    @Test
    public void testPlay_destroyedOrNullWebContents_preventDispatch() {
        mBridge.initialize(mProfile, mController);

        mBridge.play(null);
        verify(mNativeBridgeNatives, never()).play(any(), any());

        when(mWebContents.isDestroyed()).thenReturn(true);
        mBridge.play(mWebContents);
        verify(mNativeBridgeNatives, never()).play(any(), any());
    }

    @Test
    public void testCheckReadability_nullUrl_preventDispatch() {
        mBridge.initialize(mProfile, mController);

        mBridge.checkReadability(null);
        verify(mNativeBridgeNatives, never()).checkReadability(any(), any());
    }

    @Test
    public void testInboundCallbacks_forwardToController() {
        mBridge.initialize(mProfile, mController);

        mBridge.onMetadataAvailable("Article Title", "Publisher Name");
        verify(mController).onMetadataAvailable("Article Title", "Publisher Name");

        mBridge.onPlaybackProgressUpdated(1000L, 5000L);
        verify(mController).onPlaybackProgressUpdated(1000L, 5000L);

        mBridge.onPlaybackStateChanged(2);
        verify(mController).onPlaybackStateChanged(2);

        String[] ids = new String[] {"id1", "id2"};
        String[] names = new String[] {"Name 1", "Name 2"};
        String[] langs = new String[] {"en", "es"};
        String[] regions = new String[] {"US", "ES"};
        int[] pitches = new int[] {2, 1};
        int[] tones = new int[] {6, 9};
        mBridge.onVoicesAvailable(ids, names, langs, regions, pitches, tones);
        verify(mController).onVoicesAvailable(ids, names, langs, regions, pitches, tones);

        String[] chunks = new String[] {"Paragraph 1", "Paragraph 2"};
        mBridge.onTextChunked(chunks);
        verify(mController).onTextChunked(chunks);

        mBridge.onWordHighlightUpdated(10, 20);
        verify(mController).onWordHighlightUpdated(10, 20);

        mBridge.onHighlightingSupported(true);
        verify(mController).onHighlightingSupported(true);

        mBridge.onFallbackEngaged();
        verify(mController).onFallbackEngaged();

        mBridge.onPlaybackError("Synthesis error");
        verify(mController).onPlaybackError("Synthesis error");

        mBridge.onVoicePreviewPlaybackStateChanged("id1", 1);
        verify(mController).onVoicePreviewPlaybackStateChanged("id1", 1);

        mBridge.onReadabilityResult(TEST_GURL, true);
        verify(mController).onReadabilityResult(TEST_GURL, true);

        mBridge.onNativeDestroyed();
        verify(mController).onNativeDestroyed();
        assertFalse(mBridge.isInitialized());
    }

    @Test
    public void testInboundCallbacks_whenControllerIsNull_safeNoOps() {
        // Calling inbound callbacks without initializing controller must not crash.
        mBridge.onMetadataAvailable("Title", "Publisher");
        mBridge.onPlaybackProgressUpdated(100L, 500L);
        mBridge.onPlaybackStateChanged(1);
        mBridge.onVoicesAvailable(
                new String[0], new String[0], new String[0], new String[0], new int[0], new int[0]);
        mBridge.onTextChunked(new String[] {"Chunk"});
        mBridge.onWordHighlightUpdated(0, 5);
        mBridge.onHighlightingSupported(false);
        mBridge.onFallbackEngaged();
        mBridge.onPlaybackError("Error");
        mBridge.onVoicePreviewPlaybackStateChanged("voice", 0);
        mBridge.onReadabilityResult(TEST_GURL, false);
        mBridge.onNativeDestroyed();

        verifyNoInteractions(mController);
    }

    @Test
    public void testOnTextChunked_whenControllerIsNull_safeNoOp() {
        String[] chunks = new String[] {"Chunk 1", "Chunk 2"};
        mBridge.onTextChunked(chunks);

        mBridge.initialize(mProfile, mController);
        mBridge.destroy();
        mBridge.onTextChunked(chunks);

        verifyNoInteractions(mController);
    }
}
