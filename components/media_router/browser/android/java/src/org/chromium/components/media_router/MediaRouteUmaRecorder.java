// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.media_router;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;

/** Record statistics on interesting cast events and actions. */
@NullMarked
public class MediaRouteUmaRecorder {
    /**
     * Record the number of devices shown in the media route chooser dialog. The function is called
     * three seconds after the dialog is created. The delay time is consistent with how the device
     * count is recorded on Chrome desktop.
     *
     * @param count the number of devices shown.
     */
    public static void recordDeviceCountWithDelay(int count) {
        RecordHistogram.recordCount100Histogram("MediaRouter.Ui.Device.Count", count);
    }

    /**
     * Records the GMSCore Cast SDK status code when a Cast session fails to start.
     *
     * @param error the {@code CastStatusCodes} value reported to {@code onSessionStartFailed}.
     */
    public static void recordCastSessionStartError(int error) {
        RecordHistogram.recordSparseHistogram("MediaRouter.AndroidCaf.SessionStartError", error);
    }
}
