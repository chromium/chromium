// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import androidx.annotation.AnyThread;
import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Objects;

/** Immutable snapshot of the active media capture state in an {@link AwContents}. */
@AnyThread
@NullMarked
public final class AwMediaCaptureState {
    public static final int MEDIA_NONE = 0;
    public static final int MEDIA_AUDIO = 1 << 0;
    public static final int MEDIA_VIDEO = 1 << 1;

    @IntDef(
            flag = true,
            value = {MEDIA_NONE, MEDIA_AUDIO, MEDIA_VIDEO})
    @Retention(RetentionPolicy.SOURCE)
    public @interface MediaType {}

    /** Snapshot representing no active media capture. */
    public static final AwMediaCaptureState NONE = new AwMediaCaptureState("", MEDIA_NONE);

    private final String mPageUrl;
    private final @MediaType int mMediaTypes;

    public AwMediaCaptureState(String pageUrl, @MediaType int mediaTypes) {
        mMediaTypes = mediaTypes;
        mPageUrl = mediaTypes == MEDIA_NONE ? "" : pageUrl;
    }

    /**
     * Returns the last committed URL of the top-level page where capture is active (even if
     * initiated by an iframe), or the empty string when {@link #getMediaTypes()} is {@link
     * #MEDIA_NONE}.
     */
    public String getPageUrl() {
        return mPageUrl;
    }

    /** Returns the type of media now being captured. */
    public @MediaType int getMediaTypes() {
        return mMediaTypes;
    }

    @Override
    public boolean equals(@Nullable Object obj) {
        if (this == obj) {
            return true;
        }
        if (!(obj instanceof AwMediaCaptureState other)) {
            return false;
        }
        return mMediaTypes == other.mMediaTypes && mPageUrl.equals(other.mPageUrl);
    }

    @Override
    public int hashCode() {
        return Objects.hash(mPageUrl, mMediaTypes);
    }
}
