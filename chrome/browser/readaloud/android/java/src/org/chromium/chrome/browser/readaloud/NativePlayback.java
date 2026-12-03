// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.modules.readaloud.Feedback.FeedbackType;
import org.chromium.chrome.modules.readaloud.Feedback.NegativeFeedbackReason;
import org.chromium.chrome.modules.readaloud.Playback;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackMode;
import org.chromium.chrome.modules.readaloud.PlaybackListener;
import org.chromium.chrome.modules.readaloud.ReadAloudPlaybackHooks.SendFeedbackCallback;
import org.chromium.content_public.browser.WebContents;

/**
 * Session adapter for active tab article audio, bridging the Java {@link Playback} interface to the
 * on-device C++ {@code ReadAloudService} via {@link ReadAloudNativeBridge} and driving UI updates
 * via {@link PlaybackListener} observers.
 *
 * <p>This class is not thread-safe and should only be accessed from a single thread. All lifecycle
 * operations and JNI callbacks must run on the Android Main UI thread.
 *
 * <p>Lifecycle & Performance:
 *
 * <ul>
 *   <li>Created by {@link ReadAloudController} when audio playback is requested on an active tab.
 *   <li>Reuses a single anonymous {@link PlaybackListener.PlaybackData} instance across
 *       high-frequency progress notifications ({@code notifyPlaybackProgressUpdated}) to guarantee
 *       zero heap allocations and prevent GC pauses. The same applies to the {@link
 *       PlaybackListener.PhraseTiming} instance reused across word highlight notifications ({@code
 *       notifyWordHighlightUpdated}).
 *   <li>Delegates native control commands and pointer safety to {@link ReadAloudNativeBridge}.
 * </ul>
 */
@NullMarked
class NativePlayback implements Playback {
    /** A word position in the native timeline: chunk index and character offset in the chunk. */
    static final class WordPosition {
        public final int chunkIndex;
        public final int charOffset;

        WordPosition(int chunkIndex, int charOffset) {
            this.chunkIndex = chunkIndex;
            this.charOffset = charOffset;
        }
    }

    private final ObserverList<PlaybackListener> mListeners = new ObserverList<>();
    private final NativeMetadata mMetadata;
    private final @Nullable WebContents mWebContents;
    private final PlaybackListener.PlaybackData mPlaybackData;
    private final PlaybackListener.PhraseTiming mPhraseTiming;
    private final ReadAloudNativeBridge mNativeBridge;
    private @PlaybackListener.State int mState = PlaybackListener.State.PLAYBACK_CREATION;
    private long mAbsolutePositionNanos;
    private long mTotalDurationNanos;
    private int mPhraseAbsoluteStartIndex;
    private int mPhraseAbsoluteEndIndex;
    // True once mPhraseAbsoluteStartIndex/EndIndex hold a word from the current text content.
    private boolean mHasCurrentWordPosition;
    // False once the native service reports that the current content can't be highlighted
    // (e.g. an overview, whose text isn't on the page).
    private boolean mHighlightingSupported = true;

    NativePlayback(
            ReadAloudNativeBridge nativeBridge,
            @Nullable WebContents webContents,
            @Nullable String languageCode,
            @Nullable String canonicalUrl,
            @Nullable PlaybackMode playbackMode) {
        ThreadUtils.assertOnUiThread();
        mNativeBridge = nativeBridge;
        mWebContents = webContents;
        mMetadata = new NativeMetadata(languageCode, canonicalUrl, playbackMode);
        mNativeBridge.setPlaybackMode(mMetadata.playbackMode().getValue());
        // Reused across progress updates to prevent heap allocations and GC pauses.
        mPlaybackData =
                new PlaybackListener.PlaybackData() {
                    @Override
                    public @PlaybackListener.State int state() {
                        return mState;
                    }

                    @Override
                    public int paragraphIndex() {
                        // TODO(b/522834235): Populate paragraphIndex from native service when
                        // granular highlighting is supported.
                        return 0;
                    }

                    @Override
                    public long positionInParagraphNanos() {
                        // TODO(b/522834235): Return position relative to the current paragraph once
                        // granular highlighting is supported.
                        return mAbsolutePositionNanos;
                    }

                    @Override
                    public long paragraphDurationNanos() {
                        // TODO(b/522834235): Return actual paragraph duration once granular
                        // highlighting is supported.
                        return mTotalDurationNanos;
                    }

                    @Override
                    public long absolutePositionNanos() {
                        // Dynamically updated via notifyPlaybackProgressUpdated during C++ audio
                        // synthesis.
                        return mAbsolutePositionNanos;
                    }

                    @Override
                    public long totalDurationNanos() {
                        return mTotalDurationNanos;
                    }
                };
        // Reused across word highlight updates to prevent heap allocations and GC pauses.
        // Listeners must read it synchronously in onPhraseChanged().
        mPhraseTiming =
                new PlaybackListener.PhraseTiming() {
                    @Override
                    public int absoluteStartIndex() {
                        return mPhraseAbsoluteStartIndex;
                    }

                    @Override
                    public int absoluteEndIndex() {
                        return mPhraseAbsoluteEndIndex;
                    }

                    // The native service doesn't report times or paragraph-relative offsets.
                    @Override
                    public long startTimeMillis() {
                        return 0;
                    }

                    @Override
                    public long endTimeMillis() {
                        return 0;
                    }

                    @Override
                    public int relativeStartIndex() {
                        return 0;
                    }

                    @Override
                    public int relativeEndIndex() {
                        return 0;
                    }
                };
    }

    /**
     * Called by {@link ReadAloudController} when the C++ service dispatches {@code
     * OnMetadataAvailable} via JNI with dynamic title and publisher updates.
     */
    void updateMetadata(@Nullable String title, @Nullable String publisher) {
        ThreadUtils.assertOnUiThread();
        mMetadata.setTitle(title);
        mMetadata.setPublisher(publisher);
        notifyMetadataChanged();
    }

    /**
     * Called by {@link ReadAloudController} when the C++ service dispatches {@code OnTextChunked}
     * via JNI with DOM article text segmented into paragraph chunks.
     */
    void onTextChunked(@Nullable String @Nullable [] chunks) {
        ThreadUtils.assertOnUiThread();
        // Highlight offsets from previous text content no longer apply.
        mHasCurrentWordPosition = false;
        if (chunks == null || chunks.length == 0) {
            mMetadata.setFullText("");
            mMetadata.setParagraphs(null);
            notifyMetadataChanged();
            return;
        }

        int estimatedSize = 0;
        for (String chunk : chunks) {
            if (chunk != null && !chunk.isEmpty()) {
                estimatedSize += chunk.length() + 1;
            }
        }

        StringBuilder fullText = new StringBuilder(estimatedSize);
        Playback.PlaybackTextPart[] paragraphs = new Playback.PlaybackTextPart[chunks.length];
        for (int i = 0; i < chunks.length; ++i) {
            String chunk = chunks[i];
            int offset = fullText.length();
            int length = 0;
            if (chunk != null && !chunk.isEmpty()) {
                if (fullText.length() > 0) {
                    fullText.append(" ");
                }
                offset = fullText.length();
                fullText.append(chunk);
                length = chunk.length();
            }
            paragraphs[i] =
                    new NativeMetadata.TextPart(
                            i, offset, length, Playback.PlaybackTextType.TEXT_TYPE_NORMAL);
        }

        mMetadata.setFullText(fullText.toString());
        mMetadata.setParagraphs(paragraphs);
        notifyMetadataChanged();
    }

    @PlaybackListener.State
    int getState() {
        ThreadUtils.assertOnUiThread();
        return mState;
    }

    /**
     * Called by {@link ReadAloudController} when the C++ service dispatches audio state transitions
     * (e.g., playing, paused, buffering) via JNI.
     */
    void notifyPlaybackStateChanged(@PlaybackListener.State int state) {
        ThreadUtils.assertOnUiThread();
        mState = state;
        notifyPlaybackDataChanged();
    }

    /**
     * Called by {@link ReadAloudController} when the C++ service dispatches high-frequency audio
     * progress updates via JNI.
     */
    void notifyPlaybackProgressUpdated(long elapsedNanos, long durationNanos) {
        ThreadUtils.assertOnUiThread();
        mAbsolutePositionNanos = elapsedNanos;
        mTotalDurationNanos = durationNanos;
        notifyPlaybackDataChanged();
    }

    /**
     * Called by {@link ReadAloudController} when the C++ service dispatches {@code
     * OnHighlightingSupported} via JNI.
     */
    void setHighlightingSupported(boolean supported) {
        ThreadUtils.assertOnUiThread();
        mHighlightingSupported = supported;
    }

    /** Returns false if the native service reported that the content can't be highlighted. */
    boolean isHighlightingSupported() {
        ThreadUtils.assertOnUiThread();
        return mHighlightingSupported;
    }

    /**
     * Called by {@link ReadAloudController} when the C++ service dispatches {@code
     * OnWordHighlightUpdated} via JNI. The offsets are in the same space as the metadata's full
     * text and paragraphs. Dropped if highlighting isn't supported for the current content.
     */
    void notifyWordHighlightUpdated(int absoluteStartIndex, int absoluteEndIndex) {
        ThreadUtils.assertOnUiThread();
        if (!mHighlightingSupported) {
            return;
        }
        mPhraseAbsoluteStartIndex = absoluteStartIndex;
        mPhraseAbsoluteEndIndex = absoluteEndIndex;
        mHasCurrentWordPosition = true;
        for (PlaybackListener listener : mListeners) {
            listener.onPhraseChanged(mPhraseTiming);
        }
    }

    private void notifyPlaybackDataChanged() {
        for (PlaybackListener listener : mListeners) {
            listener.onPlaybackDataChanged(mPlaybackData);
        }
    }

    private void notifyMetadataChanged() {
        for (PlaybackListener listener : mListeners) {
            listener.onMetadataChanged(mMetadata);
        }
    }

    void initializeSession() {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.initializeSession(mWebContents);
    }

    /**
     * Returns the position of the word currently being read, or null if it is unknown (no word
     * highlight received yet, or highlighting is unsupported, e.g. for an overview).
     */
    @Nullable WordPosition getCurrentWordPosition() {
        ThreadUtils.assertOnUiThread();
        if (!mHighlightingSupported || !mHasCurrentWordPosition) {
            return null;
        }
        // Highlight offsets are in full text space, where chunks are joined by a separator. Map
        // the start of the word back to the chunk that contains it.
        Playback.PlaybackTextPart[] paragraphs = mMetadata.paragraphs();
        for (int i = paragraphs.length - 1; i >= 0; --i) {
            Playback.PlaybackTextPart part = paragraphs[i];
            if (part.getLength() > 0 && part.getOffset() <= mPhraseAbsoluteStartIndex) {
                return new WordPosition(i, mPhraseAbsoluteStartIndex - part.getOffset());
            }
        }
        return null;
    }

    /**
     * Starts playback from {@code position} instead of the beginning. Safe to call before the text
     * content is loaded: the native service keeps the request and applies it before synthesizing.
     */
    void resumeFromWord(WordPosition position) {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.seekToWord(position.chunkIndex, position.charOffset);
    }

    @Override
    public Playback.Metadata getMetadata() {
        ThreadUtils.assertOnUiThread();
        return mMetadata;
    }

    @Override
    public void addListener(PlaybackListener listener) {
        ThreadUtils.assertOnUiThread();
        mListeners.addObserver(listener);
        // Emit initial state to the newly added observer.
        listener.onPlaybackDataChanged(mPlaybackData);
        listener.onMetadataChanged(mMetadata);
    }

    @Override
    public void removeListener(PlaybackListener listener) {
        ThreadUtils.assertOnUiThread();
        mListeners.removeObserver(listener);
    }

    @Override
    public void play() {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.play(mWebContents);
    }

    @Override
    public void pause() {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.pause();
    }

    @Override
    public void seekRelative(long seekDurationNanos) {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.seekRelative(seekDurationNanos);
    }

    @Override
    public void seek(long absolutePositionNanos) {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.seek(absolutePositionNanos);
    }

    @Override
    public void seekToParagraph(int paragraphIndex, long offsetNanos) {
        ThreadUtils.assertOnUiThread();
        // No-op: the native service has no paragraph model. paragraphIndex() is always 0 and
        // positionInParagraphNanos() is the absolute time, so this request can't be honored.
        // Restoring a position goes through resumeFromWord() instead.
        // TODO(b/522838540): Rename or remove when the legacy Playback interface is cleaned up.
    }

    @Override
    public void seekToWord(int paragraphIndex, int wordIndex) {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.seekToWord(paragraphIndex, wordIndex);
    }

    @Override
    public void setRate(float rate) {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.setPlaybackRate(rate);
    }

    @Override
    public void release() {
        ThreadUtils.assertOnUiThread();
        mNativeBridge.stop();
        mListeners.clear();
    }

    @Override
    public void sendFeedback(
            FeedbackType feedbackType,
            NegativeFeedbackReason negativeFeedbackReason,
            @Nullable SendFeedbackCallback callback) {
        ThreadUtils.assertOnUiThread();
        if (!mNativeBridge.isInitialized()) {
            if (callback != null) {
                callback.onFailure(new Exception("Native bridge is not initialized"));
            }
            return;
        }
        // Reasons only apply to negative feedback; callers pass a placeholder for positive.
        int[] reasons =
                feedbackType == FeedbackType.NEGATIVE
                        ? new int[] {negativeFeedbackReason.getValue()}
                        : new int[0];
        // Native accepts or drops synchronously (the upload itself is queued asynchronously by
        // FeedbackUploader), so the callback reflects whether the report was queued.
        boolean accepted =
                mNativeBridge.sendAiPlaybackFeedback(
                        mWebContents, feedbackType.getValue(), reasons);
        if (callback == null) {
            return;
        }
        if (accepted) {
            callback.onSuccess();
        } else {
            callback.onFailure(new Exception("AI playback feedback was not accepted"));
        }
    }
}
