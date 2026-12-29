// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.media;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;

import android.media.AudioFormat;
import android.media.AudioTrack;

import org.jni_zero.JniRawPtr;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowAudioTrack;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.media.AudioTrackOutputStream.AudioBufferInfo;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/** Tests for AudioTrackOutputStream. */
@RunWith(BaseRobolectricTestRunner.class)
public class AudioTrackOutputStreamTest {
    static class ObservableAudioTrack extends AudioTrack {
        private final List<Byte> mReceivedData = new ArrayList<Byte>();
        private boolean mPartialWrite = true;

        ObservableAudioTrack(
                int streamType,
                int sampleRateInHz,
                int channelConfig,
                int audioFormat,
                int bufferSizeInBytes,
                int mode) {
            super(streamType, sampleRateInHz, channelConfig, audioFormat, bufferSizeInBytes, mode);
        }

        @Override
        public int write(ByteBuffer audioData, int sizeInBytes, int writeMode) {
            int writternSize = mPartialWrite ? sizeInBytes / 2 : sizeInBytes;
            mPartialWrite = !mPartialWrite;

            if (writternSize > 0) {
                byte[] array = new byte[writternSize];
                audioData.get(array);
                recordData(array, 0, writternSize);
            }

            return writternSize;
        }

        @Override
        public int write(byte[] audioData, int offsetInBytes, int sizeInBytes) {
            int writternSize = mPartialWrite ? sizeInBytes / 2 : sizeInBytes;
            mPartialWrite = !mPartialWrite;

            if (writternSize > 0) recordData(audioData, offsetInBytes, writternSize);

            return writternSize;
        }

        private void recordData(byte[] audioData, int offsetInBytes, int sizeInBytes) {
            for (; sizeInBytes > 0; --sizeInBytes) mReceivedData.add(audioData[offsetInBytes++]);
        }

        public List<Byte> getReceivedData() {
            return mReceivedData;
        }
    }

    static class DataProvider implements AudioTrackOutputStream.Callback {
        private static final int MIN_BUFFER_SIZE = 800;
        private final List<Byte> mGeneratedData = new ArrayList<Byte>();
        private final AtomicInteger mUnderflowCalls = new AtomicInteger(0);
        private CountDownLatch mDoneSignal;
        private ObservableAudioTrack mAudioTrack;

        DataProvider(int bufferCount) {
            assertThat(bufferCount).isGreaterThan(0);
            mDoneSignal = new CountDownLatch(bufferCount + 1);
        }

        public void updateBufferCount(int bufferCount) {
            assertThat(bufferCount).isGreaterThan(0);
            mDoneSignal = new CountDownLatch(bufferCount + 1);
        }

        @Override
        public int getMinBufferSize(int sampleRateInHz, int channelConfig, int audioFormat) {
            return MIN_BUFFER_SIZE;
        }

        @Override
        public AudioTrack createAudioTrack(
                int streamType,
                int sampleRateInHz,
                int channelConfig,
                int audioFormat,
                int bufferSizeInBytes,
                int mode) {
            mAudioTrack =
                    new ObservableAudioTrack(
                            streamType,
                            sampleRateInHz,
                            channelConfig,
                            audioFormat,
                            bufferSizeInBytes,
                            mode);
            return mAudioTrack;
        }

        @Override
        public AudioBufferInfo onMoreData(ByteBuffer audioData, long delayInFrames) {
            mDoneSignal.countDown();
            if (mDoneSignal.getCount() <= 0) {
                mUnderflowCalls.incrementAndGet();
                return null;
            }

            final int dataSize = MIN_BUFFER_SIZE;
            for (int i = 0; i < dataSize; ++i) {
                byte data = (byte) i;
                audioData.put(data);
                mGeneratedData.add(data);
            }
            return new AudioBufferInfo(dataSize, dataSize);
        }

        @Override
        public long getAddress(ByteBuffer byteBuffer) {
            return 0x10001L;
        }

        @Override
        public void onError() {}

        public void waitForOutOfData() throws InterruptedException {
            mDoneSignal.await(300, TimeUnit.MILLISECONDS);
        }

        public List<Byte> getGeneratedData() {
            return mGeneratedData;
        }

        public List<Byte> getReceivedData() {
            return mAudioTrack.getReceivedData();
        }

        public int getBufferSize() {
            return MIN_BUFFER_SIZE;
        }

        public int getUnderflowCalls() {
            return mUnderflowCalls.get();
        }
    }

    @Before
    public void setUp() {
        ShadowAudioTrack.addAllowedNonPcmEncoding(AudioFormat.ENCODING_E_AC3);
    }

    @Test
    public void playSimpleBitstream() throws InterruptedException {
        DataProvider provider = new DataProvider(3);

        AudioTrackOutputStream stream = AudioTrackOutputStream.create(provider);
        stream.open(2, 44100, AudioFormat.ENCODING_E_AC3);
        stream.start(JniRawPtr.createForTesting(0x888L));

        provider.waitForOutOfData();
        List<Byte> generatedData = provider.getGeneratedData();
        List<Byte> receivedData = provider.getReceivedData();

        assertEquals(3L * provider.getBufferSize(), generatedData.size());
        assertArrayEquals(generatedData.toArray(), receivedData.toArray());

        stream.stop();
        stream.close();
    }

    @Test
    public void playPiecewiseBitstream() throws InterruptedException {
        DataProvider provider = new DataProvider(3);

        AudioTrackOutputStream stream = AudioTrackOutputStream.create(provider);
        stream.open(2, 44100, AudioFormat.ENCODING_E_AC3);
        stream.start(JniRawPtr.createForTesting(0x888L));

        provider.waitForOutOfData();

        provider.updateBufferCount(3);
        provider.waitForOutOfData();

        List<Byte> generatedData = provider.getGeneratedData();
        List<Byte> receivedData = provider.getReceivedData();

        assertTrue(6 * provider.getBufferSize() <= generatedData.size());
        assertArrayEquals(generatedData.toArray(), receivedData.toArray());

        stream.stop();
        stream.close();
    }

    @Test
    public void underflowPacesCallbacksAndStopsImmediately() throws InterruptedException {
        DataProvider provider = new DataProvider(1);

        AudioTrackOutputStream stream = AudioTrackOutputStream.create(provider);
        stream.open(2, 44100, AudioFormat.ENCODING_E_AC3);
        stream.start(JniRawPtr.createForTesting(0x888L));

        // Wait until the single buffer is written and onMoreData() returns null.
        provider.waitForOutOfData();

        final long sleepDurationMs = 35;
        final long noDataSleepMs = 10;
        final int slackCalls = 5;

        long startTimeNs = System.nanoTime();
        // Wait while underflowed (no new buffers provided); WorkerThread should sleep
        // between null onMoreData() responses rather than spinning in a busy loop.
        Thread.sleep(sleepDurationMs);

        stream.stop();
        long elapsedMs = (System.nanoTime() - startTimeNs) / 1_000_000;
        stream.close();

        // With 10ms pacing, onMoreData() should only be polled roughly once per 10ms of
        // elapsed wall-clock time, whereas an unpaced loop would poll thousands of times.
        int maxExpectedCalls = (int) (elapsedMs / noDataSleepMs) + slackCalls;
        int callsDuringUnderflow = provider.getUnderflowCalls();
        assertThat(callsDuringUnderflow).isAtLeast(2);
        assertThat(callsDuringUnderflow).isAtMost(maxExpectedCalls);
    }

    @Test
    public void openFallsBackToEac3JocWhenEac3MinBufferSizeFails() {
        List<Integer> minBufferFormats = new ArrayList<>();
        List<Integer> createdFormats = new ArrayList<>();
        AudioTrack initializedTrack = mock(AudioTrack.class);
        doReturn(AudioTrack.STATE_INITIALIZED).when(initializedTrack).getState();

        AudioTrackOutputStream stream =
                AudioTrackOutputStream.create(
                        new AudioTrackOutputStream.Callback() {
                            @Override
                            public int getMinBufferSize(
                                    int sampleRateInHz, int channelConfig, int audioFormat) {
                                minBufferFormats.add(audioFormat);
                                return audioFormat == AudioFormat.ENCODING_E_AC3_JOC
                                        ? 800
                                        : AudioTrack.ERROR_BAD_VALUE;
                            }

                            @Override
                            public AudioTrack createAudioTrack(
                                    int streamType,
                                    int sampleRateInHz,
                                    int channelConfig,
                                    int audioFormat,
                                    int bufferSizeInBytes,
                                    int mode) {
                                createdFormats.add(audioFormat);
                                return initializedTrack;
                            }

                            @Override
                            public AudioBufferInfo onMoreData(
                                    ByteBuffer audioData, long delayInFrames) {
                                return null;
                            }

                            @Override
                            public long getAddress(ByteBuffer byteBuffer) {
                                return 0;
                            }

                            @Override
                            public void onError() {}
                        });

        assertTrue(stream.open(6, 48000, AudioFormat.ENCODING_E_AC3));
        assertThat(minBufferFormats)
                .containsExactly(AudioFormat.ENCODING_E_AC3, AudioFormat.ENCODING_E_AC3_JOC)
                .inOrder();
        assertThat(createdFormats).containsExactly(AudioFormat.ENCODING_E_AC3_JOC);

        stream.close();
        verify(initializedTrack).release();
    }

    @Test
    public void openFallsBackToEac3JocWhenEac3TrackUninitialized() {
        List<Integer> createdFormats = new ArrayList<>();
        AudioTrack uninitializedTrack = mock(AudioTrack.class);
        doReturn(AudioTrack.STATE_UNINITIALIZED).when(uninitializedTrack).getState();
        AudioTrack initializedTrack = mock(AudioTrack.class);
        doReturn(AudioTrack.STATE_INITIALIZED).when(initializedTrack).getState();

        AudioTrackOutputStream stream =
                AudioTrackOutputStream.create(
                        new AudioTrackOutputStream.Callback() {
                            @Override
                            public int getMinBufferSize(
                                    int sampleRateInHz, int channelConfig, int audioFormat) {
                                return 800;
                            }

                            @Override
                            public AudioTrack createAudioTrack(
                                    int streamType,
                                    int sampleRateInHz,
                                    int channelConfig,
                                    int audioFormat,
                                    int bufferSizeInBytes,
                                    int mode) {
                                createdFormats.add(audioFormat);
                                return audioFormat == AudioFormat.ENCODING_E_AC3_JOC
                                        ? initializedTrack
                                        : uninitializedTrack;
                            }

                            @Override
                            public AudioBufferInfo onMoreData(
                                    ByteBuffer audioData, long delayInFrames) {
                                return null;
                            }

                            @Override
                            public long getAddress(ByteBuffer byteBuffer) {
                                return 0;
                            }

                            @Override
                            public void onError() {}
                        });

        assertTrue(stream.open(6, 48000, AudioFormat.ENCODING_E_AC3));
        assertThat(createdFormats)
                .containsExactly(AudioFormat.ENCODING_E_AC3, AudioFormat.ENCODING_E_AC3_JOC)
                .inOrder();
        verify(uninitializedTrack).release();

        stream.close();
        verify(initializedTrack).release();
    }

    @Test
    public void openDoesNotRetryNonEac3Formats() {
        List<Integer> minBufferFormats = new ArrayList<>();
        AudioTrackOutputStream stream =
                AudioTrackOutputStream.create(
                        new AudioTrackOutputStream.Callback() {
                            @Override
                            public int getMinBufferSize(
                                    int sampleRateInHz, int channelConfig, int audioFormat) {
                                minBufferFormats.add(audioFormat);
                                return AudioTrack.ERROR_BAD_VALUE;
                            }

                            @Override
                            public AudioTrack createAudioTrack(
                                    int streamType,
                                    int sampleRateInHz,
                                    int channelConfig,
                                    int audioFormat,
                                    int bufferSizeInBytes,
                                    int mode) {
                                throw new AssertionError("Should not create AudioTrack");
                            }

                            @Override
                            public AudioBufferInfo onMoreData(
                                    ByteBuffer audioData, long delayInFrames) {
                                return null;
                            }

                            @Override
                            public long getAddress(ByteBuffer byteBuffer) {
                                return 0;
                            }

                            @Override
                            public void onError() {}
                        });

        assertFalse(stream.open(6, 48000, AudioFormat.ENCODING_AC3));
        assertThat(minBufferFormats).containsExactly(AudioFormat.ENCODING_AC3);
    }
}
