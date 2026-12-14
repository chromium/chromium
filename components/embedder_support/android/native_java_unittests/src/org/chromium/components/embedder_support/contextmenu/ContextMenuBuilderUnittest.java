// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.embedder_support.contextmenu;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.common.Referrer;
import org.chromium.url.GURL;

/**
 * Used by components/embedder_support/android/contextmenu/context_menu_builder_unittest.cc.
 *
 * @noinspection unused
 */
@NullMarked
@JNINamespace("context_menu")
class ContextMenuBuilderUnittest {
    private ContextMenuBuilderUnittest() {}

    @CalledByNative
    @JniType("std::optional<std::string>")
    static @Nullable String getReferrerUrl(ContextMenuParams params) {
        Referrer referrer = params.getReferrer();
        return referrer != null ? referrer.getUrl() : null;
    }

    @CalledByNative
    static int getReferrerPolicy(ContextMenuParams params) {
        Referrer referrer = params.getReferrer();
        return referrer != null ? referrer.getPolicy() : -1;
    }

    @CalledByNative
    @JniType("std::string")
    static String getPageUrlSpec(ContextMenuParams params) {
        GURL pageUrl = params.getPageUrl();
        return pageUrl.getSpec();
    }

    @CalledByNative
    static void destroy(ContextMenuParams params) {
        params.destroy();
    }
}
