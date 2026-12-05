// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

import java.util.function.Supplier;

/**
 * Fulfilled when a {@link WebContents}'s primary main frame has hit-test data so input can be
 * routed to it.
 *
 * <p>Requires a non-destroyed {@link WebContents} with hit-test data present; unlike tab-level
 * hit-test conditions, it does not exempt hidden, {@code about:blank}, or uncommitted pages.
 */
@NullMarked
public class WebContentsHitTestDataCondition extends UiThreadCondition {
    private final Supplier<@Nullable WebContents> mWebContentsSupplier;

    public WebContentsHitTestDataCondition(Supplier<@Nullable WebContents> webContentsSupplier) {
        mWebContentsSupplier = dependOnSupplier(webContentsSupplier, "WebContents");
    }

    @Override
    protected ConditionStatus checkWithSuppliers() {
        WebContents webContents = assumeNonNull(mWebContentsSupplier.get());
        if (webContents.isDestroyed()) {
            return notFulfilled("WebContents destroyed");
        }
        boolean hasHitTestData = webContents.getMainFrame().hasHitTestDataForTesting();
        return whether(hasHitTestData, "hasHitTestData=%b", hasHitTestData);
    }

    @Override
    public String buildDescription() {
        return "WebContents has hit test data";
    }
}
