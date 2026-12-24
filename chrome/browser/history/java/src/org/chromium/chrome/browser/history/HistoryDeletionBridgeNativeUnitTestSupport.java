// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Supports {@code history_deletion_bridge_unittest.cc} by wrapping a real Java {@link
 * HistoryDeletionBridge} and recording {@link HistoryDeletionInfo} notifications via JNI.
 */
@NullMarked
final class HistoryDeletionBridgeNativeUnitTestSupport implements HistoryDeletionBridge.Observer {
    private final HistoryDeletionBridge mBridge;
    private int mOnUrlsDeletedCount;
    private List<String> mLastDeletedUrls = Collections.emptyList();
    private boolean mLastIsTimeRangeValid;
    private boolean mLastIsTimeRangeForAllTime;

    @CalledByNativeForTesting
    private HistoryDeletionBridgeNativeUnitTestSupport(Profile profile) {
        mBridge = new HistoryDeletionBridge(profile);
        mBridge.addObserver(this);
    }

    @Override
    public void onURLsDeleted(HistoryDeletionInfo historyDeletionInfo) {
        mOnUrlsDeletedCount++;
        mLastDeletedUrls = Arrays.asList(historyDeletionInfo.getDeletedURLs());
        mLastIsTimeRangeValid = historyDeletionInfo.isTimeRangeValid();
        mLastIsTimeRangeForAllTime = historyDeletionInfo.isTimeRangeForAllTime();
    }

    @CalledByNativeForTesting
    private void destroy() {
        mBridge.destroy();
    }

    @CalledByNativeForTesting
    private HistoryDeletionBridge getBridge() {
        return mBridge;
    }

    @CalledByNativeForTesting
    private int getOnUrlsDeletedCount() {
        return mOnUrlsDeletedCount;
    }

    @CalledByNativeForTesting
    private @JniType("std::vector<std::string>") List<String> getLastDeletedUrls() {
        return mLastDeletedUrls;
    }

    @CalledByNativeForTesting
    private boolean getLastIsTimeRangeValid() {
        return mLastIsTimeRangeValid;
    }

    @CalledByNativeForTesting
    private boolean getLastIsTimeRangeForAllTime() {
        return mLastIsTimeRangeForAllTime;
    }
}
