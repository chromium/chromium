// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.Coordinates;

import java.util.function.Supplier;

/** Fulfilled when FrameInfo of the WebContents provided has been updated. */
@NullMarked
public class FrameInfoUpdatedCondition extends UiThreadCondition {
    private final Supplier<@Nullable WebContents> mWebContentsSupplier;

    public FrameInfoUpdatedCondition(Supplier<@Nullable WebContents> webContentsSupplier) {
        mWebContentsSupplier = dependOnSupplier(webContentsSupplier, "WebContents");
    }

    @Override
    protected ConditionStatus checkWithSuppliers() {
        Coordinates coordinates = Coordinates.createFor(assumeNonNull(mWebContentsSupplier.get()));
        return whether(
                coordinates.frameInfoUpdated(),
                "frameInfoUpdated %b, pageScaleFactor: %.2f",
                coordinates.frameInfoUpdated(),
                coordinates.getPageScaleFactor());
    }

    @Override
    public String buildDescription() {
        return "WebContents frame info updated";
    }
}
