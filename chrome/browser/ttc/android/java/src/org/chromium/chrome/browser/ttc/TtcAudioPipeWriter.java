// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.os.ParcelFileDescriptor;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.IOException;
import java.io.OutputStream;
import java.util.ArrayDeque;
import java.util.concurrent.Executor;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Streams PCM audio chunks into a {@link ParcelFileDescriptor} pipe on a background sequence, with
 * a bounded backlog that drops the oldest queued chunks if the recognizer falls behind.
 */
@NullMarked
class TtcAudioPipeWriter {
    // 1 s of 16 kHz mono PCM16 audio (16000 samples/s * 2 bytes/sample). Keeps queued audio
    // fresh if the recognizer stalls briefly, independent of the input chunk duration.
    @VisibleForTesting static final int MAX_PENDING_BYTES = 32_000;

    private final ParcelFileDescriptor mReadFd;
    private final OutputStream mOut;
    private final Executor mWriterExecutor;
    private final Object mQueueLock = new Object();
    private final ArrayDeque<byte[]> mPendingChunks = new ArrayDeque<>();
    private int mPendingBytes;
    private boolean mDrainScheduled;
    private final AtomicBoolean mClosed = new AtomicBoolean();
    private final AtomicBoolean mReadFdClosed = new AtomicBoolean();

    /**
     * Creates a new pipe and returns a writer backed by a background sequenced task runner, or null
     * if creating the OS pipe fails.
     */
    static @Nullable TtcAudioPipeWriter create() {
        ParcelFileDescriptor[] pipe;
        try {
            pipe = ParcelFileDescriptor.createPipe();
        } catch (IOException e) {
            return null;
        }
        return new TtcAudioPipeWriter(
                pipe[0],
                new ParcelFileDescriptor.AutoCloseOutputStream(pipe[1]),
                PostTask.createSequencedTaskRunner(TaskTraits.USER_VISIBLE_MAY_BLOCK));
    }

    @VisibleForTesting
    TtcAudioPipeWriter(ParcelFileDescriptor readFd, OutputStream out, Executor writerExecutor) {
        mReadFd = readFd;
        mOut = out;
        mWriterExecutor = writerExecutor;
    }

    /** Returns the read end of the pipe to pass via {@code EXTRA_AUDIO_SOURCE}. */
    ParcelFileDescriptor getReadFd() {
        return mReadFd;
    }

    /**
     * Queues a PCM chunk for writing on the background sequence, dropping the oldest queued chunk
     * if the backlog is full. Keeps {@code pcm} without copying it, so the caller must not modify
     * the array afterward. An empty chunk is ignored. Returns false only if the writer is closed
     * (including after a pipe write error).
     */
    boolean write(byte[] pcm) {
        if (mClosed.get()) {
            return false;
        }
        if (pcm.length == 0) {
            return true;
        }
        boolean scheduleDrain = false;
        synchronized (mQueueLock) {
            if (mClosed.get()) {
                return false;
            }
            while (!mPendingChunks.isEmpty() && mPendingBytes + pcm.length > MAX_PENDING_BYTES) {
                mPendingBytes -= mPendingChunks.removeFirst().length;
            }
            mPendingChunks.addLast(pcm);
            mPendingBytes += pcm.length;
            if (!mDrainScheduled) {
                mDrainScheduled = true;
                scheduleDrain = true;
            }
        }
        if (scheduleDrain) {
            mWriterExecutor.execute(this::drainOnBackground);
        }
        return true;
    }

    /**
     * Closes Chrome's copy of the read end once the recognition service has received its own copy,
     * so writes fail with EPIPE instead of blocking if the service closes the pipe.
     */
    void closeReadFd() {
        if (mReadFdClosed.compareAndSet(false, true)) {
            try {
                mReadFd.close();
            } catch (IOException ignored) {
            }
        }
    }

    /** Closes both ends of the pipe and drops any future writes. Safe to call more than once. */
    void close() {
        if (!mClosed.compareAndSet(false, true)) {
            return;
        }
        synchronized (mQueueLock) {
            mPendingChunks.clear();
            mPendingBytes = 0;
        }
        closeReadFd();
        try {
            mOut.close();
        } catch (IOException ignored) {
        }
    }

    private void drainOnBackground() {
        while (true) {
            byte[] pcm;
            synchronized (mQueueLock) {
                if (mClosed.get() || mPendingChunks.isEmpty()) {
                    mDrainScheduled = false;
                    return;
                }
                pcm = mPendingChunks.removeFirst();
                mPendingBytes -= pcm.length;
            }
            try {
                mOut.write(pcm);
            } catch (IOException e) {
                // The recognizer closed the pipe or close() closed mOut. Close both ends so neither
                // fd leaks if close() has not run yet.
                close();
                synchronized (mQueueLock) {
                    mDrainScheduled = false;
                }
                return;
            }
        }
    }
}
