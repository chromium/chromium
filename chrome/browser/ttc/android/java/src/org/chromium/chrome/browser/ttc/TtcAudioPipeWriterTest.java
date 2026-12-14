// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.os.ParcelFileDescriptor;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.util.ArrayDeque;
import java.util.Queue;
import java.util.concurrent.Executor;

/** Unit tests for {@link TtcAudioPipeWriter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TtcAudioPipeWriterTest {
    private static final class ManualExecutor implements Executor {
        private final Queue<Runnable> mTasks = new ArrayDeque<>();

        @Override
        public void execute(Runnable command) {
            mTasks.add(command);
        }

        void runAll() {
            while (!mTasks.isEmpty()) {
                mTasks.remove().run();
            }
        }
    }

    @Test
    public void testWritesChunksInOrder() {
        ParcelFileDescriptor readFd = mock(ParcelFileDescriptor.class);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ManualExecutor executor = new ManualExecutor();
        TtcAudioPipeWriter writer = new TtcAudioPipeWriter(readFd, out, executor);

        // An empty chunk is ignored without reporting a failure.
        assertTrue(writer.write(new byte[0]));
        assertTrue(writer.write(new byte[] {1, 2}));
        assertTrue(writer.write(new byte[] {3, 4, 5}));
        executor.runAll();

        assertArrayEquals(new byte[] {1, 2, 3, 4, 5}, out.toByteArray());
    }

    @Test
    public void testDropsOldestChunksWhenBacklogIsFull() {
        ParcelFileDescriptor readFd = mock(ParcelFileDescriptor.class);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ManualExecutor executor = new ManualExecutor();
        TtcAudioPipeWriter writer = new TtcAudioPipeWriter(readFd, out, executor);

        // 40 ms at 16 kHz mono PCM16 = 640 samples * 2 bytes/sample = 1280 bytes.
        // MAX_PENDING_BYTES (32000) holds 25 such chunks.
        int chunkBytes = 1280;
        int retainedChunks = TtcAudioPipeWriter.MAX_PENDING_BYTES / chunkBytes;
        int totalChunks = retainedChunks + 2;
        for (int i = 0; i < totalChunks; i++) {
            byte[] chunk = new byte[chunkBytes];
            chunk[0] = (byte) i;
            assertTrue(writer.write(chunk));
        }

        // Draining writes only the newest chunks fitting within MAX_PENDING_BYTES in order.
        executor.runAll();
        byte[] written = out.toByteArray();
        assertEquals(TtcAudioPipeWriter.MAX_PENDING_BYTES, written.length);
        for (int i = 0; i < retainedChunks; i++) {
            assertEquals((byte) (i + 2), written[i * chunkBytes]);
        }

        // New chunks are accepted after draining.
        byte[] nextChunk = new byte[chunkBytes];
        nextChunk[0] = (byte) 99;
        assertTrue(writer.write(nextChunk));
        executor.runAll();
        assertEquals(TtcAudioPipeWriter.MAX_PENDING_BYTES + chunkBytes, out.size());
        assertEquals((byte) 99, out.toByteArray()[TtcAudioPipeWriter.MAX_PENDING_BYTES]);
    }

    @Test
    public void testCloseIsIdempotentAndRejectsFurtherWrites() throws IOException {
        ParcelFileDescriptor readFd = mock(ParcelFileDescriptor.class);
        OutputStream out = mock(OutputStream.class);
        ManualExecutor executor = new ManualExecutor();
        TtcAudioPipeWriter writer = new TtcAudioPipeWriter(readFd, out, executor);

        writer.closeReadFd();
        writer.closeReadFd();
        verify(readFd, times(1)).close();

        writer.close();
        writer.close();
        verify(readFd, times(1)).close();
        verify(out, times(1)).close();
        assertFalse(writer.write(new byte[] {1, 2}));
        assertFalse(writer.write(new byte[0]));
    }

    @Test
    public void testCloseDropsQueuedChunks() throws IOException {
        ParcelFileDescriptor readFd = mock(ParcelFileDescriptor.class);
        OutputStream out = mock(OutputStream.class);
        ManualExecutor executor = new ManualExecutor();
        TtcAudioPipeWriter writer = new TtcAudioPipeWriter(readFd, out, executor);

        assertTrue(writer.write(new byte[] {1, 2}));
        assertTrue(writer.write(new byte[] {3, 4}));
        writer.close();
        executor.runAll();

        verify(out, never()).write(any(byte[].class));
        verify(out, times(1)).close();
    }

    @Test
    public void testWriteErrorMarksWriterClosed() throws IOException {
        ParcelFileDescriptor readFd = mock(ParcelFileDescriptor.class);
        OutputStream out = mock(OutputStream.class);
        byte[] chunk = new byte[] {1, 2};
        doThrow(new IOException("broken pipe")).when(out).write(chunk);
        ManualExecutor executor = new ManualExecutor();
        TtcAudioPipeWriter writer = new TtcAudioPipeWriter(readFd, out, executor);

        assertTrue(writer.write(chunk));
        executor.runAll();

        // Both ends are closed and subsequent writes fail fast without throwing.
        verify(readFd, times(1)).close();
        verify(out, times(1)).close();
        assertFalse(writer.write(chunk));
    }
}
