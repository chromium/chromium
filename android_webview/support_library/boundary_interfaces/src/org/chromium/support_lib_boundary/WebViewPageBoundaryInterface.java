// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary;

import org.jspecify.annotations.NullMarked;
import org.jspecify.annotations.Nullable;

import java.lang.reflect.InvocationHandler;
import java.util.concurrent.Executor;
import java.util.function.Consumer;

/** Boundary interface for WebViewPage. */
@NullMarked
public interface WebViewPageBoundaryInterface extends IsomorphicObjectBoundaryInterface {
    String getUrl();

    /* WebViewPageState */ InvocationHandler snapshotState();

    void getCanonicalUrl(Executor executor, Consumer<@Nullable String> callback);
}
