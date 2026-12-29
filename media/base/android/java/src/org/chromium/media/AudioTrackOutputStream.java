// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.media;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.nio.ByteBuffer;

@JNINamespace("media")
@NullMarked
class AudioTrackOutputStream {
    static class AudioBufferInfo {
        private final int mNumFrames;
        private final int mNumBytes;

        public AudioBufferInfo(int frames, int bytes) {
            mNumFrames = frames;
            mNumBytes = bytes;
        }

        public int getNumFrames() {
            return mNumFrames;
        }

        public int getNumBytes() {
            return mNumBytes;
        }
    }

    // Provide dependency injection points for unit tests.
    interface Callback {
        int getMinBufferSize(int sampleRateInHz, int channelConfig, int audioFormat);

        AudioTrack createAudioTrack(
                int streamType,
                int sampleRateInHz,
                int channelConfig,
                int audioFormat,
                int bufferSizeInBytes,
                int mode);

        AudioBufferInfo onMoreData(ByteBuffer audioData, long delayInFrames);

        long getAddress(ByteBuffer byteBuffer);

        void onError();
    }

    private static final String TAG = "AudioTrackOutput";
    // Must be the same as AudioBus::kChannelAlignment.
    private static final int CHANNEL_ALIGNMENT = 16;
    // Matches the 10ms source-exhausted delay in AlsaPcmOutputStream::ScheduleNextWrite.
    private static final long NO_DATA_SLEEP_MS = 10;

    @JniType("::media::AudioTrackOutputStream")
    interface NativeAudioTrackOutputStream extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeAudioTrackOutputStream> mNativeAudioTrackOutputStream;
    private final Callback mCallback;
    private @Nullable AudioTrack mAudioTrack;
    private int mBufferSizeInBytes;
    private @Nullable WorkerThread mWorkerThread;

    // See
    // https://developer.android.com/reference/android/media/AudioTrack.html#getPlaybackHeadPosition().
    // Though the "int" type is signed 32-bits, |mLastPlaybackHeadPosition| should be reinterpreted
    // as if it is unsigned 32-bits. It will wrap (overflow) periodically, for example approximately
    // once every 27:03:11 hours:minutes:seconds at 44.1 kHz.
    private int mLastPlaybackHeadPosition;
    private long mTotalPlayedFrames;
    private long mTotalReadFrames;

    @Nullable private ByteBuffer mReadBuffer;
    @Nullable private ByteBuffer mWriteBuffer;
    private int mLeftSize;

    class WorkerThread extends Thread {
        private volatile boolean mDone;

        public void finish() {
            mDone = true;
        }

        @Override
        public void run() {
            while (!mDone) {
                int left = writeData();
                // AudioTrack.write() failed, exit the run loop.
                if (left < 0) break;
                // Only partial data is written, retry again.
                if (left > 0) continue;

                if (!readMoreData() && !mDone) {
                    // For PCM streams, onMoreData() always returns a full buffer (zero-filled on
                    // underflow), so AudioTrack.write(WRITE_BLOCKING) paces this loop. For
                    // compressed bitstream streams, silence cannot be synthesized so onMoreData()
                    // returns null when no packet is available (e.g. during renderer underflow or
                    // while draining the AudioTrack buffer at end-of-stream). Sleep briefly
                    // (matching AlsaPcmOutputStream::ScheduleNextWrite) to avoid busy-polling IPC;
                    // stop() interrupts this thread to wake it immediately.
                    try {
                        Thread.sleep(NO_DATA_SLEEP_MS);
                    } catch (InterruptedException e) {
                        break;
                    }
                }
            }
        }
    }

    @CalledByNative
    private static AudioTrackOutputStream create() {
        return new AudioTrackOutputStream(null);
    }

    @VisibleForTesting
    static AudioTrackOutputStream create(Callback callback) {
        return new AudioTrackOutputStream(callback);
    }

    private AudioTrackOutputStream(@Nullable Callback callback) {
        if (callback != null) {
            mCallback = callback;
            return;
        }

        mCallback =
                new Callback() {
                    @Override
                    public int getMinBufferSize(
                            int sampleRateInHz, int channelConfig, int audioFormat) {
                        return AudioTrack.getMinBufferSize(
                                sampleRateInHz, channelConfig, audioFormat);
                    }

                    @Override
                    public AudioTrack createAudioTrack(
                            int streamType,
                            int sampleRateInHz,
                            int channelConfig,
                            int audioFormat,
                            int bufferSizeInBytes,
                            int mode) {
                        return new AudioTrack(
                                streamType,
                                sampleRateInHz,
                                channelConfig,
                                audioFormat,
                                bufferSizeInBytes,
                                mode);
                    }

                    @Override
                    public AudioBufferInfo onMoreData(ByteBuffer audioData, long delayInFrames) {
                        return AudioTrackOutputStreamJni.get()
                                .onMoreData(
                                        assumeNonNull(mNativeAudioTrackOutputStream),
                                        audioData,
                                        delayInFrames);
                    }

                    @Override
                    public long getAddress(ByteBuffer byteBuffer) {
                        return AudioTrackOutputStreamJni.get()
                                .getAddress(
                                        assumeNonNull(mNativeAudioTrackOutputStream), byteBuffer);
                    }

                    @Override
                    public void onError() {
                        AudioTrackOutputStreamJni.get()
                                .onError(assumeNonNull(mNativeAudioTrackOutputStream));
                    }
                };
    }

    @SuppressWarnings("deprecation")
    private int getChannelConfig(int channelCount) {
        switch (channelCount) {
            case 1:
                return AudioFormat.CHANNEL_OUT_MONO;
            case 2:
                return AudioFormat.CHANNEL_OUT_STEREO;
            case 4:
                return AudioFormat.CHANNEL_OUT_QUAD;
            case 6:
                return AudioFormat.CHANNEL_OUT_5POINT1;
            case 8:
                return AudioFormat.CHANNEL_OUT_7POINT1_SURROUND;
            default:
                return AudioFormat.CHANNEL_OUT_DEFAULT;
        }
    }

    @CalledByNative
    boolean open(int channelCount, int sampleRate, int sampleFormat) {
        if (openInternal(channelCount, sampleRate, sampleFormat)) {
            return true;
        }
        // Sinks (or manual surround settings) that advertise only ENCODING_E_AC3_JOC are mapped to
        // BITSTREAM_EAC3 by AudioManagerAndroid, so retry with ENCODING_E_AC3_JOC if opening with
        // ENCODING_E_AC3 fails.
        if (sampleFormat == AudioFormat.ENCODING_E_AC3) {
            return openInternal(channelCount, sampleRate, AudioFormat.ENCODING_E_AC3_JOC);
        }
        return false;
    }

    private boolean openInternal(int channelCount, int sampleRate, int sampleFormat) {
        assert mAudioTrack == null;

        int channelConfig = getChannelConfig(channelCount);
        int minBufferSize = mCallback.getMinBufferSize(sampleRate, channelConfig, sampleFormat);
        if (minBufferSize <= 0) {
            Log.e(
                    TAG,
                    "Invalid AudioTrack minBufferSize:%d for sample rate:%d, channel:%d, format:%d",
                    minBufferSize,
                    sampleRate,
                    channelConfig,
                    sampleFormat);
            return false;
        }
        // Use 3x buffers here to avoid momentary underflow from the renderer.
        mBufferSizeInBytes = 3 * minBufferSize;

        try {
            Log.d(
                    TAG,
                    "Create AudioTrack with sample rate:%d, channel:%d, format:%d ",
                    sampleRate,
                    channelConfig,
                    sampleFormat);

            mAudioTrack =
                    mCallback.createAudioTrack(
                            AudioManager.STREAM_MUSIC,
                            sampleRate,
                            channelConfig,
                            sampleFormat,
                            mBufferSizeInBytes,
                            AudioTrack.MODE_STREAM);
            assert mAudioTrack != null;
        } catch (IllegalArgumentException ile) {
            Log.e(TAG, "Exception creating AudioTrack for playback: ", ile);
            return false;
        }

        // AudioTrack would be in UNINITIALIZED state if we give unsupported configurations. For
        // example, create an AC3 bitstream AudioTrack when the connected audio sink does not
        // support AC3.
        // https://developer.android.com/reference/android/media/AudioTrack.html#STATE_UNINITIALIZED
        if (mAudioTrack.getState() == AudioTrack.STATE_UNINITIALIZED) {
            Log.e(TAG, "Cannot create AudioTrack");
            mAudioTrack.release();
            mAudioTrack = null;
            return false;
        }

        mLastPlaybackHeadPosition = 0;
        mTotalPlayedFrames = 0;
        return true;
    }

    private ByteBuffer allocateAlignedByteBuffer(int capacity, int alignment) {
        int mask = alignment - 1;
        ByteBuffer buffer = ByteBuffer.allocateDirect(capacity + mask);
        long address = mCallback.getAddress(buffer);

        int offset = (alignment - (int) (address & mask)) & mask;
        buffer.position(offset);
        buffer.limit(offset + capacity);
        return buffer.slice();
    }

    @CalledByNative
    void start(JniRawPtr<NativeAudioTrackOutputStream> nativeAudioTrackOutputStream) {
        Log.d(TAG, "AudioTrackOutputStream.start()");
        if (mWorkerThread != null) {
            nativeAudioTrackOutputStream.release();
            return;
        }

        mNativeAudioTrackOutputStream = nativeAudioTrackOutputStream;
        mTotalReadFrames = 0;
        mReadBuffer = allocateAlignedByteBuffer(mBufferSizeInBytes, CHANNEL_ALIGNMENT);

        assumeNonNull(mAudioTrack).play();

        mWorkerThread = new WorkerThread();
        mWorkerThread.start();
    }

    @CalledByNative
    void stop() {
        Log.d(TAG, "AudioTrackOutputStream.stop()");
        if (mWorkerThread != null) {
            mWorkerThread.finish();
            try {
                mWorkerThread.interrupt();
                mWorkerThread.join();
            } catch (SecurityException e) {
                Log.e(TAG, "Exception while waiting for AudioTrack worker thread finished: ", e);
            } catch (InterruptedException e) {
                Log.e(TAG, "Exception while waiting for AudioTrack worker thread finished: ", e);
            }
            mWorkerThread = null;
        }

        AudioTrack audioTrack = assumeNonNull(mAudioTrack);
        audioTrack.pause();
        audioTrack.flush();
        mLastPlaybackHeadPosition = 0;
        mTotalPlayedFrames = 0;
        if (mNativeAudioTrackOutputStream != null) {
            mNativeAudioTrackOutputStream.release();
            mNativeAudioTrackOutputStream = null;
        }
    }

    @SuppressWarnings("deprecation")
    @CalledByNative
    void setVolume(double volume) {
        // Chrome sends the volume in the range [0, 1.0], whereas Android
        // expects the volume to be within [0, getMaxVolume()].
        float scaledVolume = (float) (volume * AudioTrack.getMaxVolume());
        assumeNonNull(mAudioTrack).setStereoVolume(scaledVolume, scaledVolume);
    }

    @CalledByNative
    void close() {
        Log.d(TAG, "AudioTrackOutputStream.close()");
        if (mAudioTrack != null) {
            mAudioTrack.release();
            mAudioTrack = null;
        }
    }

    @CalledByNative
    AudioBufferInfo createAudioBufferInfo(int frames, int size) {
        return new AudioBufferInfo(frames, size);
    }

    private boolean readMoreData() {
        assert mNativeAudioTrackOutputStream != null;

        // Although the return value of AudioTrack.getPlaybackHeadPosition() should be unsigned
        // 32-bit integer and would overflow, it is correct to calculate the difference between
        // two continuous callings of AudioTrack.getPlaybackHeadPosition() as long as the
        // real difference is less than 0x7FFFFFFF.
        int position = assumeNonNull(mAudioTrack).getPlaybackHeadPosition();
        mTotalPlayedFrames += position - mLastPlaybackHeadPosition;
        mLastPlaybackHeadPosition = position;

        long delayInFrames = mTotalReadFrames - mTotalPlayedFrames;
        if (delayInFrames < 0) delayInFrames = 0;

        ByteBuffer readBuffer = assumeNonNull(mReadBuffer);
        AudioBufferInfo info = mCallback.onMoreData(readBuffer.duplicate(), delayInFrames);
        if (info == null || info.getNumBytes() <= 0) return false;

        mTotalReadFrames += info.getNumFrames();

        mWriteBuffer = readBuffer.asReadOnlyBuffer();
        mLeftSize = info.getNumBytes();
        return true;
    }

    private int writeData() {
        if (mLeftSize == 0) return 0;

        int written =
                assumeNonNull(mAudioTrack)
                        .write(assumeNonNull(mWriteBuffer), mLeftSize, AudioTrack.WRITE_BLOCKING);
        if (written < 0) {
            Log.e(TAG, "AudioTrack.write() failed. Error:" + written);
            mCallback.onError();
            return written;
        }

        assert mLeftSize >= written;
        mLeftSize -= written;

        return mLeftSize;
    }

    @NativeMethods
    interface Natives {
        AudioBufferInfo onMoreData(
                JniPtr<NativeAudioTrackOutputStream> self,
                ByteBuffer audioData,
                long delayInFrames);

        void onError(JniPtr<NativeAudioTrackOutputStream> self);

        long getAddress(JniPtr<NativeAudioTrackOutputStream> self, ByteBuffer byteBuffer);
    }
}
