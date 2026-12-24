// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary;

import android.webkit.WebView;

import androidx.annotation.IntDef;

import org.jspecify.annotations.NullMarked;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.lang.reflect.InvocationHandler;

/** Boundary interface for DownloadHandler. */
@NullMarked
public interface DownloadHandlerBoundaryInterface extends FeatureFlagHolderBoundaryInterface {
    /**
     * Reasons a download was flagged as dangerous, matching
     * androidx.webkit.DownloadHandler.DangerType. Value 0 is intentionally unused.
     */
    @Target(ElementType.TYPE_USE)
    @IntDef({
        DangerType.INSECURE,
        DangerType.DANGEROUS_FILE_TYPE,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface DangerType {
        int INSECURE = 1;
        int DANGEROUS_FILE_TYPE = 2;
    }

    void onDownloadRequested(WebView webView, /* WebDownload */ InvocationHandler download);

    default void onDangerousDownloadRequested(
            WebView webView,
            /* WebDownload */ InvocationHandler download,
            @DangerType int dangerType) {
        throw new UnsupportedOperationException("This method is not implemented.");
    }
}
