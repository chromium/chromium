// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.media;

import org.chromium.base.MutableFlagWithSafeDefault;
import org.chromium.build.annotations.NullMarked;

/**
 * Lists base::Features that can be accessed through {@link MediaFeatureMap}.
 *
 * <p>Should be kept in sync with |kFeaturesExposedToJava| in
 * //components/browser_ui/media/android/media_feature_map.cc
 */
@NullMarked
public abstract class MediaFeatureList {
    public static final String OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID =
            "OptimizeMediaNotificationUpdatesAndroid";
    public static final String PAUSE_MEDIA_ON_SYSTEM_SLEEP_ANDROID =
            "PauseMediaOnSystemSleepAndroid";
    public static final String PAUSE_MEDIA_ON_HEADPHONE_UNPLUG = "PauseMediaOnHeadphoneUnplug";

    public static final MutableFlagWithSafeDefault sOptimizeMediaNotificationUpdatesAndroid =
            MediaFeatureMap.getInstance()
                    .mutableFlagWithSafeDefault(OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID, false);
}
