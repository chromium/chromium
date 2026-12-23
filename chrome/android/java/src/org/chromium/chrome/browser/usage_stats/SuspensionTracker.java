// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import android.util.ArraySet;

import org.chromium.base.CallbackUtils;
import org.chromium.base.Promise;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.notifications.NotificationSuspender;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.function.Function;

/** Class that tracks which sites are currently suspended. */
@NullMarked
public class SuspensionTracker {
    private final UsageStatsBridge mBridge;
    private final NotificationSuspender mNotificationSuspender;
    private final Promise<List<String>> mRootPromise;
    private Promise<@Nullable Void> mWritePromise;
    private final Set<Promise<?>> mPendingWrites = new ArraySet<>();

    public SuspensionTracker(UsageStatsBridge bridge, Profile profile) {
        mBridge = bridge;
        mNotificationSuspender = new NotificationSuspender(profile);
        mRootPromise = new Promise<>();
        mBridge.getAllSuspensions(
                (result) -> {
                    if (mRootPromise.isPending()) mRootPromise.fulfill(result);
                });
        mWritePromise = Promise.fulfilled(null);
    }

    void destroy() {
        List<Promise<?>> pendingWrites = new ArrayList<>(mPendingWrites);
        mPendingWrites.clear();
        for (Promise<?> writePromise : pendingWrites) {
            if (writePromise.isPending()) writePromise.reject();
        }
        if (mRootPromise.isPending()) mRootPromise.fulfill(new ArrayList<>());
        // Drop the canceled write's callbacks without reporting a successful write.
        mWritePromise = Promise.fulfilled(null);
    }

    /**
     * Sets the status of <c>fqdns</c> to match <c>suspended</c>. The returned promise will be
     * fulfilled once persistence succeeds, and rejected if persistence fails.
     */
    public Promise<@Nullable Void> setWebsitesSuspended(List<String> fqdns, boolean suspended) {
        if (mBridge.isDestroyed()) return Promise.rejected();
        Promise<@Nullable Void> newWritePromise = new Promise<>();
        // Keep the internal queue separate so callers and write failures never affect chaining.
        Promise<@Nullable Void> nextWrite = new Promise<>();
        mPendingWrites.add(newWritePromise);
        mWritePromise.then(
                (placeholderResult) -> {
                    if (mBridge.isDestroyed()) {
                        rejectWrite(newWritePromise, nextWrite);
                        return;
                    }
                    mRootPromise.then(
                            (result) -> {
                                if (mBridge.isDestroyed()) {
                                    rejectWrite(newWritePromise, nextWrite);
                                    return;
                                }
                                // We copy result so that the mutation isn't reflected in result
                                // until persistence succeeds.
                                List<String> resultCopy = new ArrayList<>(result);
                                if (suspended) {
                                    UsageStatsMetricsReporter.reportMetricsEvent(
                                            UsageStatsMetricsEvent.SUSPEND_SITES);
                                    resultCopy.addAll(fqdns);
                                } else {
                                    UsageStatsMetricsReporter.reportMetricsEvent(
                                            UsageStatsMetricsEvent.UNSUSPEND_SITES);
                                    resultCopy.removeAll(fqdns);
                                }

                                mBridge.setSuspensions(
                                        resultCopy.toArray(new String[resultCopy.size()]),
                                        (didSucceed) -> {
                                            if (mBridge.isDestroyed()) {
                                                rejectWrite(newWritePromise, nextWrite);
                                                return;
                                            }
                                            if (didSucceed) {
                                                if (suspended) {
                                                    result.addAll(fqdns);
                                                    mNotificationSuspender
                                                            .suspendNotificationsFromDomains(fqdns);
                                                } else {
                                                    result.removeAll(fqdns);
                                                    mNotificationSuspender
                                                            .unsuspendNotificationsFromDomains(
                                                                    fqdns);
                                                }
                                                mPendingWrites.remove(newWritePromise);
                                                if (newWritePromise.isPending()) {
                                                    newWritePromise.fulfill(null);
                                                }
                                                if (nextWrite.isPending()) nextWrite.fulfill(null);
                                            } else {
                                                rejectWrite(newWritePromise, nextWrite);
                                            }
                                        });
                                // We need to add a placeholder exception handler so that Promise
                                // doesn't complain when we call variants of then() that don't
                                // take a single callback. These variants set an exception handler
                                // on the returned promise, so they expect
                                // there to be one on the root promise.
                            },
                            CallbackUtils.<@Nullable Exception>emptyCallback());
                });

        mWritePromise = nextWrite;
        return newWritePromise;
    }

    private void rejectWrite(
            Promise<@Nullable Void> writePromise, Promise<@Nullable Void> nextWrite) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.reject();
        if (nextWrite.isPending()) nextWrite.fulfill(null);
    }

    /**
     * Stores the notification's resources if the notification originates from a suspended domain,
     * so that in that case it will be shown later.
     *
     * @param notification The notification whose resources to store for later display.
     * @return A {@link Promise} that resolves to whether the domain is suspended and thus the
     *     resources were stored.
     */
    public Promise<Boolean> storeNotificationResourcesIfSuspended(
            NotificationWrapper notification) {
        if (mBridge.isDestroyed()) return Promise.fulfilled(false);
        return getAllSuspendedWebsites()
                .then(
                        (List<String> fqdns) -> {
                            if (mBridge.isDestroyed()) return false;
                            if (!fqdns.contains(
                                    NotificationSuspender.getValidFqdnOrEmptyString(
                                            notification))) {
                                return false;
                            }
                            mNotificationSuspender.storeNotificationResources(
                                    Collections.singletonList(notification));
                            return true;
                        });
    }

    public Promise<List<String>> getAllSuspendedWebsites() {
        if (mBridge.isDestroyed()) return Promise.fulfilled(new ArrayList<>());
        return mRootPromise.then(
                (Function<List<String>, List<String>>)
                        (result) -> {
                            if (mBridge.isDestroyed()) return new ArrayList<>();
                            return result;
                        });
    }

    public boolean isWebsiteSuspended(String fqdn) {
        if (mBridge.isDestroyed()) return false;
        // We special case isWebsiteSuspended to return a value immediately because its only
        // consumer(PageViewOsberver) only cares about immediate results.
        if (mRootPromise != null && mRootPromise.isFulfilled()) {
            return mRootPromise.getResult().contains(fqdn);
        }

        return false;
    }
}
