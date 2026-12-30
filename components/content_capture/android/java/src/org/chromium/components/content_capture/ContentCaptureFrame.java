// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.content_capture;

import android.graphics.Rect;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * The class is Java's representative of components/content_capture/browser/content_capture_frame.h
 */
@NullMarked
public class ContentCaptureFrame extends ContentCaptureDataBase {
    private final String mUrl;
    private final @Nullable String mTitle;
    private final @Nullable String mFavicon;

    @CalledByNative
    @VisibleForTesting
    public static ContentCaptureFrame createContentCaptureFrame(
            long id,
            @JniType("std::u16string") String value,
            int x,
            int y,
            int width,
            int height,
            @JniType("std::optional<std::u16string_view>") @Nullable String title,
            @JniType("std::optional<std::string_view>") @Nullable String favicon) {
        return new ContentCaptureFrame(id, value, x, y, width, height, title, favicon);
    }

    private ContentCaptureFrame(
            long id,
            String value,
            int x,
            int y,
            int width,
            int height,
            @Nullable String title,
            @Nullable String favicon) {
        super(id, new Rect(x, y, x + width, y + height));
        mUrl = value;
        mTitle = title;
        mFavicon = favicon;
    }

    public String getUrl() {
        return mUrl;
    }

    public @Nullable String getTitle() {
        return mTitle;
    }

    public @Nullable String getFavicon() {
        return mFavicon;
    }

    @Override
    public String toString() {
        StringBuilder sb = new StringBuilder(super.toString());
        sb.append(" Url:");
        sb.append(getUrl());
        sb.append(" Title:");
        sb.append(getTitle());
        return sb.toString();
    }

    @Override
    public @Nullable String getText() {
        return getTitle();
    }
}
