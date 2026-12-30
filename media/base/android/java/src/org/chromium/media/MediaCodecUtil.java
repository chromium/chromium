// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.media;

import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecInfo.CodecCapabilities;
import android.media.MediaCodecInfo.CodecProfileLevel;
import android.media.MediaCodecList;
import android.media.MediaCrypto;
import android.media.MediaFormat;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.media.CodecProfileLevelList.CodecProfileLevelAdapter;

import java.util.Arrays;
import java.util.Iterator;
import java.util.Locale;

/** A collection of MediaCodec utility functions. */
@JNINamespace("media")
@NullMarked
class MediaCodecUtil {
    private static final String TAG = "MediaCodecUtil";

    /** Information returned by createDecoder() */
    public static class CodecCreationInfo {
        public @Nullable MediaCodec mediaCodec;
        public boolean supportsAdaptivePlayback;
    }

    public static final class MimeTypes {
        public static final String VIDEO_MP4 = "video/mp4";
        public static final String VIDEO_WEBM = "video/webm";
        public static final String VIDEO_H264 = "video/avc";
        public static final String VIDEO_HEVC = "video/hevc";
        public static final String VIDEO_VP8 = "video/x-vnd.on2.vp8";
        public static final String VIDEO_VP9 = "video/x-vnd.on2.vp9";
        public static final String VIDEO_AV1 = "video/av01";
        public static final String VIDEO_DV = "video/dolby-vision";
        public static final String AUDIO_OPUS = "audio/opus";
    }

    /**
     * Class to abstract platform version API differences for interacting with the MediaCodecList.
     * This class uses the Initialization-on-demand holder idiom for thread-safe lazy loading.
     */
    private static class MediaCodecListHelper implements Iterable<MediaCodecInfo> {
        private static final class LazyHolder {
            private static final MediaCodecListHelper sInstance = new MediaCodecListHelper();
        }

        public static MediaCodecListHelper getInstance() {
            return LazyHolder.sInstance;
        }

        private final MediaCodecInfo[] mCodecInfos;

        private MediaCodecListHelper() {
            MediaCodecInfo[] infos = null;
            try {
                infos = new MediaCodecList(MediaCodecList.ALL_CODECS).getCodecInfos();
            } catch (Throwable e) {
                // Swallow the exception due to bad Android implementation and pretend
                // MediaCodecList is not supported.
                Log.w(TAG, "Failed to retrieve MediaCodecList using ALL_CODECS", e);
            }

            if (infos == null) {
                try {
                    infos = new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos();
                } catch (Throwable e) {
                    Log.w(TAG, "Failed to retrieve MediaCodecList using REGULAR_CODECS", e);
                }
            }

            mCodecInfos = (infos != null) ? infos : new MediaCodecInfo[0];
        }

        public boolean hasCodecList() {
            return mCodecInfos.length > 0;
        }

        @Override
        public Iterator<MediaCodecInfo> iterator() {
            return Arrays.asList(mCodecInfos).iterator();
        }
    }

    /** Return true if and only if info is a software codec. */
    public static boolean isSoftwareCodec(MediaCodecInfo info) {
        if (!info.isHardwareAccelerated() || info.isSoftwareOnly()) return true;

        String name = info.getName().toLowerCase(Locale.ROOT);

        // This is taken from libstagefright/OMXCodec.cpp for pre codec2.
        if (name.startsWith("omx.google.")) return true;

        // Codec2 names sw decoders this way.
        // See hardware/google/av/codec2/vndk/C2Store.cpp.
        if (name.startsWith("c2.android.")) return true;

        // Some Samsung devices have software codecs which don't report as software.
        if (name.contains(".sw.dec") || name.contains(".sw.enc")) return true;

        return false;
    }

    /**
     * Get the name of the first codec matching the provided parameters.
     *
     * @param mime MIME type of the media.
     * @param direction Whether this is encoder or decoder.
     * @param requireSoftwareCodec Whether we require a software codec.
     * @param requireHardwareCodec Whether we require a hardware codec.
     * @param requireSecure Whether we require a secure codec.
     * @return name of the codec or empty string if none exists.
     */
    @CalledByNative
    private static @JniType("std::string") String getDefaultCodecName(
            @JniType("std::string") String mime,
            int direction,
            boolean requireSoftwareCodec,
            boolean requireHardwareCodec,
            boolean requireSecure) {
        assert !(requireSoftwareCodec && requireHardwareCodec);
        for (MediaCodecInfo info : MediaCodecListHelper.getInstance()) {
            int codecDirection =
                    info.isEncoder() ? MediaCodecDirection.ENCODER : MediaCodecDirection.DECODER;
            if (codecDirection != direction) continue;

            boolean isSoftware = isSoftwareCodec(info);
            if (requireSoftwareCodec && !isSoftware) continue;
            if (requireHardwareCodec && isSoftware) continue;

            for (String supportedType : info.getSupportedTypes()) {
                if (supportedType.equalsIgnoreCase(mime)) {
                    try {
                        CodecCapabilities caps = info.getCapabilitiesForType(mime);
                        if (caps != null) {
                            if (requireSecure
                                    == caps.isFeatureSupported(
                                            CodecCapabilities.FEATURE_SecurePlayback)) {
                                return info.getName();
                            }
                        }
                    } catch (IllegalArgumentException e) {
                        Log.e(TAG, "Cannot retrieve codec information for " + mime, e);
                    }
                }
            }
        }

        Log.e(
                TAG,
                "%s for type %s is not supported on this device [requireSoftware=%b, "
                        + "requireHardware=%b, requireSecure=%b].",
                direction == MediaCodecDirection.ENCODER ? "Encoder" : "Decoder",
                mime,
                requireSoftwareCodec,
                requireHardwareCodec,
                requireSecure);
        return "";
    }

    /**
     * Check if a given MIME type can be decoded.
     *
     * @param mime MIME type of the media.
     * @param isSecure Whether secure decoder is required.
     * @return true if system is able to decode, or false otherwise.
     */
    @CalledByNative
    private static boolean canDecode(@JniType("std::string") String mime, boolean isSecure) {
        // Not supported on some devices.
        if (!isDecoderSupportedForDevice(mime)) {
            Log.e(TAG, "Decoder for type %s is not supported on this device", mime);
            return false;
        }

        MediaCodecListHelper codecListHelper = MediaCodecListHelper.getInstance();
        if (codecListHelper.hasCodecList()) {
            for (MediaCodecInfo info : codecListHelper) {
                if (info.isEncoder()) continue;

                try {
                    CodecCapabilities caps = info.getCapabilitiesForType(mime);
                    if (caps != null) {
                        // There may be multiple entries in the list for the same family
                        // (e.g. OMX.qcom.video.decoder.avc and OMX.qcom.video.decoder.avc.secure),
                        // so return early if this one matches what we're looking for.

                        // If a secure decoder is required, then FEATURE_SecurePlayback must be
                        // supported.
                        if (isSecure
                                && caps.isFeatureSupported(
                                        CodecCapabilities.FEATURE_SecurePlayback)) {
                            return true;
                        }

                        // If a secure decoder is not required, then make sure that
                        // FEATURE_SecurePlayback is not required. It may work for unsecure
                        // content, but keep scanning for another codec that supports
                        // unsecure content directly.
                        if (!isSecure
                                && !caps.isFeatureRequired(
                                        CodecCapabilities.FEATURE_SecurePlayback)) {
                            return true;
                        }
                    }
                } catch (IllegalArgumentException e) {
                    // Type is not supported.
                }
            }

            // Unable to find a match for |mime|, so not supported.
            return false;
        }

        // On older versions of Android attempt to create a decoder for the specified MIME type.
        // TODO(liberato): Should we insist on software here?
        CodecCreationInfo info = createDecoder(mime, isSecure ? CodecType.SECURE : CodecType.ANY);
        if (info == null || info.mediaCodec == null) return false;

        releaseMediaCodec(info.mediaCodec);
        return true;
    }

    /** Return an array of supported codecs and profiles. */
    @CalledByNative
    private static CodecProfileLevelAdapter[] getSupportedCodecProfileLevels() {
        CodecProfileLevelList profileLevels = new CodecProfileLevelList();
        for (MediaCodecInfo info : MediaCodecListHelper.getInstance()) {
            for (String mime : info.getSupportedTypes()) {
                if (!isDecoderSupportedForDevice(mime)) {
                    Log.w(TAG, "Decoder for type %s disabled on this device", mime);
                    continue;
                }

                // On versions L and M, VP9 codecCapabilities do not advertise profile level
                // support. In this case, estimate the level from MediaCodecInfo.VideoCapabilities
                // instead. Assume VP9 is not supported before L. For more information, consult
                // https://developer.android.com/reference/android/media/MediaCodecInfo.CodecProfileLevel.html
                try {
                    CodecCapabilities codecCapabilities = info.getCapabilitiesForType(mime);
                    for (CodecProfileLevel profileLevel : codecCapabilities.profileLevels) {
                        profileLevels.addCodecProfileLevel(mime, profileLevel);
                    }
                } catch (IllegalArgumentException e) {
                    // Type is not supported.
                }
            }
        }
        return profileLevels.toArray();
    }

    /**
     * Creates MediaCodec decoder.
     * @param mime MIME type of the media.
     * @param codecType Type of codec to create.
     * @return CodecCreationInfo object
     */
    static CodecCreationInfo createDecoder(String mime, int codecType) {
        return createDecoder(mime, codecType, null);
    }

    /**
     * Creates MediaCodec decoder.
     *
     * @param mime MIME type of the media.
     * @param codecType Type of codec to create.
     * @param mediaCrypto Crypto of the media.
     * @return CodecCreationInfo object
     */
    static CodecCreationInfo createDecoder(
            String mime, @CodecType int codecType, @Nullable MediaCrypto mediaCrypto) {
        // Always return a valid CodecCreationInfo, its |mediaCodec| field will be null
        // if we cannot create the codec.

        CodecCreationInfo result = new CodecCreationInfo();

        assert result.mediaCodec == null;

        // Do not create codec for unsupported devices.
        if (!isDecoderSupportedForDevice(mime)) {
            Log.e(TAG, "Decoder for type %s is not supported on this device", mime);
            return result;
        }

        try {
            // "SECURE" only applies to video decoders.
            // Use MediaCrypto.requiresSecureDecoderComponent() for audio: crbug.com/727918
            if ((mime.startsWith("video") && codecType == CodecType.SECURE)
                    || (mime.startsWith("audio")
                            && mediaCrypto != null
                            && mediaCrypto.requiresSecureDecoderComponent(mime))) {
                String decoderName =
                        getDefaultCodecName(
                                mime,
                                MediaCodecDirection.DECODER,
                                /* requireSoftwareCodec= */ false,
                                /* requireHardwareCodec= */ false,
                                /* requireSecure= */ true);
                if (decoderName.equals("")) return result;

                result.mediaCodec = MediaCodec.createByCodecName(decoderName);
                result.supportsAdaptivePlayback =
                        codecSupportsAdaptivePlayback(result.mediaCodec, mime);
            } else {
                if (codecType == CodecType.SOFTWARE) {
                    String decoderName =
                            getDefaultCodecName(
                                    mime,
                                    MediaCodecDirection.DECODER,
                                    /* requireSoftwareCodec= */ true,
                                    /* requireHardwareCodec= */ false,
                                    /* requireSecure= */ false);
                    if (decoderName.isEmpty()) return result;

                    result.mediaCodec = MediaCodec.createByCodecName(decoderName);
                } else if (mime.equals(MediaFormat.MIMETYPE_AUDIO_RAW)) {
                    result.mediaCodec = MediaCodec.createByCodecName("OMX.google.raw.decoder");
                } else {
                    result.mediaCodec = MediaCodec.createDecoderByType(mime);
                }
                result.supportsAdaptivePlayback =
                        codecSupportsAdaptivePlayback(result.mediaCodec, mime);
            }
        } catch (Exception e) {
            Log.e(TAG, "Failed to create MediaCodec: %s, codecType: %d", mime, codecType, e);
            releaseMediaCodec(result.mediaCodec);
            result.mediaCodec = null;
        }
        return result;
    }

    /**
     * Create MediaCodec decoder with the given name.
     *
     * @param mime MIME type of the media.
     * @param decoderName name of the decoder.
     * @return CodecCreationInfo object
     */
    static CodecCreationInfo createDecoderByName(String mime, String decoderName) {
        CodecCreationInfo result = new CodecCreationInfo();
        if (decoderName.isEmpty()) return result;

        try {
            result.mediaCodec = MediaCodec.createByCodecName(decoderName);
            result.supportsAdaptivePlayback =
                    codecSupportsAdaptivePlayback(result.mediaCodec, mime);
        } catch (Exception e) {
            Log.e(TAG, "Failed to create MediaCodec by decoder name %s", decoderName, e);
            releaseMediaCodec(result.mediaCodec);
            result.mediaCodec = null;
        }

        return result;
    }

    private static void releaseMediaCodec(@Nullable MediaCodec mediaCodec) {
        if (mediaCodec == null) return;
        try {
            mediaCodec.release();
        } catch (Exception e) {
            Log.e(TAG, "Cannot release media codec", e);
        }
    }

    /**
     * This is a way to handle misbehaving devices. Some devices cannot decode certain codecs, while
     * other codecs work fine.
     *
     * @param mime MIME type as passed to mediaCodec.createDecoderByType(mime).
     * @return true if this codec is supported for decoder on this device.
     */
    static boolean isDecoderSupportedForDevice(String mime) {
        return MediaCodecUtilJni.get().isDecoderSupportedForDevice(mime);
    }

    /**
     * Returns true if the given codec supports adaptive playback (dynamic resolution change).
     * @param mediaCodec the codec.
     * @param mime MIME type that corresponds to the codec creation.
     * @return true if this codec and mime type combination supports adaptive playback.
     */
    private static boolean codecSupportsAdaptivePlayback(MediaCodec mediaCodec, String mime) {
        if (mediaCodec == null) {
            return false;
        }
        try {
            MediaCodecInfo info = mediaCodec.getCodecInfo();
            if (info.isEncoder()) {
                return false;
            }

            MediaCodecInfo.CodecCapabilities capabilities = info.getCapabilitiesForType(mime);
            return (capabilities != null)
                    && capabilities.isFeatureSupported(
                            MediaCodecInfo.CodecCapabilities.FEATURE_AdaptivePlayback);
        } catch (IllegalArgumentException e) {
            Log.e(TAG, "Cannot retrieve codec information", e);
        }
        return false;
    }

    @CalledByNative
    public static boolean requiresSecureDecoderComponent(
            @Nullable MediaCrypto mediaCrypto, @JniType("std::string_view") String mimeType) {
        if (mediaCrypto == null) {
            return false;
        }
        try {
            return mediaCrypto.requiresSecureDecoderComponent(mimeType);
        } catch (Exception e) {
            Log.e(TAG, "Failed requiresSecureDecoderComponent check for " + mimeType, e);
            return false;
        }
    }

    @NativeMethods
    interface Natives {
        boolean isDecoderSupportedForDevice(@JniType("std::string") String mimeType);

        int estimateVideoMaxInputSize(
                @JniType("std::string") String mimeType, int width, int height);
    }
}
