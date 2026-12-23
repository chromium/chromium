// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.util.ArraySet;

import org.chromium.base.CallbackUtils;
import org.chromium.base.Promise;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Function;

/** Class that tracks the mapping between tokens and fully-qualified domain names (FQDNs). */
@NullMarked
public class TokenTracker {
    private final Promise<Map<String, String>> mRootPromise;
    private @MonotonicNonNull TokenGenerator mTokenGenerator;
    private final UsageStatsBridge mBridge;
    private final Set<Promise<?>> mPendingWrites = new ArraySet<>();

    public TokenTracker(UsageStatsBridge bridge) {
        mBridge = bridge;
        mRootPromise = new Promise<>();
        mBridge.getAllTokenMappings(
                (result) -> {
                    if (!mRootPromise.isPending()) return;
                    long maxTokenValue = 0;
                    for (Map.Entry<String, String> entry : result.entrySet()) {
                        maxTokenValue = Math.max(maxTokenValue, Long.valueOf(entry.getKey()));
                    }

                    mTokenGenerator = new TokenGenerator(maxTokenValue + 1);
                    mRootPromise.fulfill(result);
                });

        // We need to add a placeholder exception handler so that Promise doesn't complain when we
        // call variants of then() that don't take a single callback. These variants set an
        // exception handler on the returned promise, so they expect there to be one on the root
        // promise.
        mRootPromise.except(CallbackUtils.<@Nullable Exception>emptyCallback());
    }

    void destroy() {
        List<Promise<?>> pendingWrites = new ArrayList<>(mPendingWrites);
        mPendingWrites.clear();
        for (Promise<?> writePromise : pendingWrites) {
            if (writePromise.isPending()) writePromise.reject();
        }
        if (mRootPromise.isPending()) mRootPromise.fulfill(new HashMap<>());
    }

    /**
     * Associate a new token with FQDN, and return that token. If we're already tracking FQDN,
     * return the corresponding token. The returned promise will be fulfilled once persistence
     * succeeds, and rejected if persistence fails.
     */
    public Promise<String> startTrackingWebsite(String fqdn) {
        if (mBridge.isDestroyed()) return Promise.rejected();
        Promise<String> writePromise = new Promise<>();
        mPendingWrites.add(writePromise);
        mRootPromise.then(
                (result) -> {
                    if (mBridge.isDestroyed()) {
                        rejectWrite(writePromise);
                        return;
                    }
                    if (result.containsValue(fqdn)) {
                        // getFirstKeyForValue should be non-null because result.containsValue
                        fulfillWrite(
                                writePromise, assumeNonNull(getFirstKeyForValue(result, fqdn)));
                        return;
                    }

                    UsageStatsMetricsReporter.reportMetricsEvent(
                            UsageStatsMetricsEvent.START_TRACKING_TOKEN);
                    // mTokenGenerator is non-null because it is set when we get a result from
                    // mBridge.getAllTokenMappings, after which we use mRootPromise.fulfill.
                    // If mBridge.getAllTokenMappings fails, then we use mRootPromise.except.
                    // Here, we are in mRootPromise.then, so mTokenGenerator should be non-null.
                    String token = assumeNonNull(mTokenGenerator).nextToken();
                    Map<String, String> resultCopy = new HashMap<>(result);
                    resultCopy.put(token, fqdn);
                    mBridge.setTokenMappings(
                            resultCopy,
                            (didSucceed) -> {
                                if (mBridge.isDestroyed()) {
                                    rejectWrite(writePromise);
                                    return;
                                }
                                if (didSucceed) {
                                    result.put(token, fqdn);
                                    fulfillWrite(writePromise, token);
                                } else {
                                    rejectWrite(writePromise);
                                }
                            });
                },
                CallbackUtils.<@Nullable Exception>emptyCallback());

        return writePromise;
    }

    /**
     * Remove token and its associated FQDN, if we're already tracking token. The returned promise
     * will be fulfilled once persistence succeeds, and rejected if persistence fails.
     */
    public Promise<@Nullable Void> stopTrackingToken(String token) {
        if (mBridge.isDestroyed()) return Promise.rejected();
        Promise<@Nullable Void> writePromise = new Promise<>();
        mPendingWrites.add(writePromise);
        mRootPromise.then(
                (result) -> {
                    if (mBridge.isDestroyed()) {
                        rejectWrite(writePromise);
                        return;
                    }
                    if (!result.containsKey(token)) {
                        fulfillWrite(writePromise, null);
                        return;
                    }

                    UsageStatsMetricsReporter.reportMetricsEvent(
                            UsageStatsMetricsEvent.STOP_TRACKING_TOKEN);
                    Map<String, String> resultCopy = new HashMap<>(result);
                    resultCopy.remove(token);
                    mBridge.setTokenMappings(
                            resultCopy,
                            (didSucceed) -> {
                                if (mBridge.isDestroyed()) {
                                    rejectWrite(writePromise);
                                    return;
                                }
                                if (didSucceed) {
                                    result.remove(token);
                                    fulfillWrite(writePromise, null);
                                } else {
                                    rejectWrite(writePromise);
                                }
                            });
                },
                CallbackUtils.<@Nullable Exception>emptyCallback());

        return writePromise;
    }

    private <T extends @Nullable Object> void fulfillWrite(Promise<T> writePromise, T value) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.fulfill(value);
    }

    private void rejectWrite(Promise<?> writePromise) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.reject();
    }

    /** Returns the token for a given FQDN, or null if we're not tracking that FQDN. */
    public Promise<@Nullable String> getTokenForFqdn(@Nullable String fqdn) {
        if (mBridge.isDestroyed()) return Promise.fulfilled(null);
        return mRootPromise.<@Nullable String>then(
                (Function<Map<String, String>, @Nullable String>)
                        (result) -> {
                            if (mBridge.isDestroyed()) return null;
                            return getFirstKeyForValue(result, fqdn);
                        });
    }

    /** Get all the tokens we're tracking. */
    public Promise<List<String>> getAllTrackedTokens() {
        if (mBridge.isDestroyed()) return Promise.fulfilled(new ArrayList<>());
        return mRootPromise.then(
                (Function<Map<String, String>, List<String>>)
                        (result) -> {
                            if (mBridge.isDestroyed()) return new ArrayList<>();
                            return new ArrayList<>(result.keySet());
                        });
    }

    private static @Nullable String getFirstKeyForValue(
            Map<String, String> map, @Nullable String value) {
        for (Map.Entry<String, String> entry : map.entrySet()) {
            if (entry.getValue().equals(value)) {
                return entry.getKey();
            }
        }

        return null;
    }
}
