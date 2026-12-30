// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.chromium.build.NullUtil.assumeNonNull;

import org.chromium.base.Promise;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.BiConsumer;
import java.util.function.Function;

/** Class that tracks the mapping between tokens and fully-qualified domain names (FQDNs). */
@NullMarked
public class TokenTracker {
    private interface WriteCallback<T extends @Nullable Object> {
        void onSuccess(T value);

        void onFailure();
    }

    private Promise<Map<String, String>> mStatePromise;
    private @MonotonicNonNull TokenGenerator mTokenGenerator;
    private final UsageStatsBridge mBridge;
    private final Set<Promise<?>> mPendingWrites = new LinkedHashSet<>();
    private final Set<Promise<Map<String, String>>> mPendingStates = new LinkedHashSet<>();
    private boolean mIsDestroyed;

    public TokenTracker(UsageStatsBridge bridge) {
        mBridge = bridge;
        Promise<Map<String, String>> initialPromise = new Promise<>();
        mStatePromise = initialPromise;
        mPendingStates.add(initialPromise);
        mBridge.getAllTokenMappings(
                (result) -> {
                    if (isDestroyed()) {
                        fulfillState(initialPromise, new HashMap<>());
                        return;
                    }
                    if (!initialPromise.isPending()) {
                        mPendingStates.remove(initialPromise);
                        return;
                    }
                    long maxTokenValue = 0;
                    for (Map.Entry<String, String> entry : result.entrySet()) {
                        maxTokenValue = Math.max(maxTokenValue, Long.valueOf(entry.getKey()));
                    }

                    mTokenGenerator = new TokenGenerator(maxTokenValue + 1);
                    fulfillState(initialPromise, result);
                });
    }

    /** Marks this tracker as destroyed and settles any pending operations. */
    void destroy() {
        mIsDestroyed = true;
        List<Promise<?>> pendingWrites = new ArrayList<>(mPendingWrites);
        mPendingWrites.clear();
        List<Promise<Map<String, String>>> pendingStates = new ArrayList<>(mPendingStates);
        mPendingStates.clear();
        try {
            for (Promise<?> writePromise : pendingWrites) {
                if (writePromise.isPending()) writePromise.reject();
            }
        } finally {
            for (Promise<Map<String, String>> statePromise : pendingStates) {
                if (statePromise.isPending()) statePromise.fulfill(new HashMap<>());
            }
        }
    }

    private boolean isDestroyed() {
        return mIsDestroyed || mBridge.isDestroyed();
    }

    /**
     * Associate a new token with FQDN, and return that token. If we're already tracking FQDN,
     * return the corresponding token. The returned promise will be fulfilled once persistence
     * succeeds, and rejected if persistence fails.
     */
    public Promise<String> startTrackingWebsite(String fqdn) {
        return enqueueWrite(
                (result, callback) -> {
                    if (result.containsValue(fqdn)) {
                        // getFirstKeyForValue is non-null because result.containsValue
                        callback.onSuccess(assumeNonNull(getFirstKeyForValue(result, fqdn)));
                        return;
                    }

                    UsageStatsMetricsReporter.reportMetricsEvent(
                            UsageStatsMetricsEvent.START_TRACKING_TOKEN);
                    // mTokenGenerator is non-null because it is set when we get a result from
                    // mBridge.getAllTokenMappings, after which initialPromise is fulfilled.
                    // Here, we are in mStatePromise.then, so mTokenGenerator should be non-null.
                    String token = assumeNonNull(mTokenGenerator).nextToken();
                    Map<String, String> resultCopy = new HashMap<>(result);
                    resultCopy.put(token, fqdn);
                    mBridge.setTokenMappings(
                            resultCopy,
                            (didSucceed) -> {
                                if (isDestroyed()) {
                                    callback.onFailure();
                                    return;
                                }
                                if (didSucceed) {
                                    result.put(token, fqdn);
                                    callback.onSuccess(token);
                                } else {
                                    callback.onFailure();
                                }
                            });
                });
    }

    /**
     * Remove token and its associated FQDN, if we're already tracking token. The returned promise
     * will be fulfilled once persistence succeeds, and rejected if persistence fails.
     */
    public Promise<@Nullable Void> stopTrackingToken(String token) {
        return enqueueWrite(
                (Map<String, String> result, WriteCallback<@Nullable Void> callback) -> {
                    if (!result.containsKey(token)) {
                        callback.onSuccess(null);
                        return;
                    }

                    UsageStatsMetricsReporter.reportMetricsEvent(
                            UsageStatsMetricsEvent.STOP_TRACKING_TOKEN);
                    Map<String, String> resultCopy = new HashMap<>(result);
                    resultCopy.remove(token);
                    mBridge.setTokenMappings(
                            resultCopy,
                            (didSucceed) -> {
                                if (isDestroyed()) {
                                    callback.onFailure();
                                    return;
                                }
                                if (didSucceed) {
                                    result.remove(token);
                                    callback.onSuccess(null);
                                } else {
                                    callback.onFailure();
                                }
                            });
                });
    }

    /** Returns the token for a given FQDN, or null if we're not tracking that FQDN. */
    public Promise<@Nullable String> getTokenForFqdn(@Nullable String fqdn) {
        if (isDestroyed()) return Promise.<@Nullable String>fulfilled(null);
        return mStatePromise.<@Nullable String>then(
                (Function<Map<String, String>, @Nullable String>)
                        (result) -> {
                            if (isDestroyed()) return null;
                            return getFirstKeyForValue(result, fqdn);
                        });
    }

    /** Get all the tokens we're tracking. */
    public Promise<List<String>> getAllTrackedTokens() {
        if (isDestroyed()) return Promise.fulfilled(new ArrayList<>());
        return mStatePromise.then(
                (Function<Map<String, String>, List<String>>)
                        (result) -> {
                            if (isDestroyed()) return new ArrayList<>();
                            return new ArrayList<>(result.keySet());
                        });
    }

    private <T extends @Nullable Object> Promise<T> enqueueWrite(
            BiConsumer<Map<String, String>, WriteCallback<T>> operation) {
        if (isDestroyed()) return Promise.rejected();
        Promise<T> resultPromise = new Promise<>();
        Promise<Map<String, String>> nextStatePromise = new Promise<>();
        mPendingWrites.add(resultPromise);
        mPendingStates.add(nextStatePromise);
        mStatePromise.then(
                (result) -> {
                    if (isDestroyed()) {
                        try {
                            rejectWrite(resultPromise);
                        } finally {
                            fulfillState(nextStatePromise, result);
                        }
                        return;
                    }
                    WriteCallback<T> callback =
                            new WriteCallback<>() {
                                @Override
                                public void onSuccess(T value) {
                                    try {
                                        if (isDestroyed()) {
                                            rejectWrite(resultPromise);
                                        } else {
                                            fulfillWrite(resultPromise, value);
                                        }
                                    } finally {
                                        fulfillState(nextStatePromise, result);
                                    }
                                }

                                @Override
                                public void onFailure() {
                                    try {
                                        rejectWrite(resultPromise);
                                    } finally {
                                        fulfillState(nextStatePromise, result);
                                    }
                                }
                            };
                    operation.accept(result, callback);
                },
                (e) -> {
                    try {
                        rejectWrite(resultPromise, e);
                    } finally {
                        rejectState(nextStatePromise, e);
                    }
                });

        mStatePromise = nextStatePromise;
        return resultPromise;
    }

    private <T extends @Nullable Object> void fulfillWrite(Promise<T> writePromise, T value) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.fulfill(value);
    }

    private void rejectWrite(Promise<?> writePromise) {
        rejectWrite(writePromise, null);
    }

    private void rejectWrite(Promise<?> writePromise, @Nullable Exception reason) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.reject(reason);
    }

    private void fulfillState(
            Promise<Map<String, String>> statePromise, Map<String, String> result) {
        mPendingStates.remove(statePromise);
        if (statePromise.isPending()) statePromise.fulfill(result);
    }

    private void rejectState(
            Promise<Map<String, String>> statePromise, @Nullable Exception reason) {
        mPendingStates.remove(statePromise);
        if (statePromise.isPending()) statePromise.reject(reason);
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
