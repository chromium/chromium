// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.usage_stats.WebsiteEventProtos.Timestamp;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Iterator;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;
import java.util.function.Function;

/**
 * In-memory store of {@link org.chromium.chrome.browser.usage_stats.WebsiteEvent} objects. Allows
 * for addition of events and querying for all events in a time interval.
 */
@NullMarked
public class EventTracker {
    private final UsageStatsBridge mBridge;
    private Promise<List<WebsiteEvent>> mStatePromise;
    private final Set<Promise<@Nullable Void>> mPendingWrites = new LinkedHashSet<>();
    private final Set<Promise<List<WebsiteEvent>>> mPendingStates = new LinkedHashSet<>();
    private boolean mIsDestroyed;

    public EventTracker(UsageStatsBridge bridge) {
        mBridge = bridge;
        Promise<List<WebsiteEvent>> initialPromise = new Promise<>();
        mStatePromise = initialPromise;
        mPendingStates.add(initialPromise);
        mBridge.getAllEvents(
                (result) -> {
                    if (isDestroyed()) {
                        fulfillState(initialPromise, new ArrayList<>());
                        return;
                    }
                    if (!initialPromise.isPending()) {
                        mPendingStates.remove(initialPromise);
                        return;
                    }
                    List<WebsiteEvent> events = new ArrayList<>(result.size());
                    for (WebsiteEventProtos.WebsiteEvent protoEvent : result) {
                        events.add(
                                new WebsiteEvent(
                                        getJavaTimestamp(protoEvent.getTimestamp()),
                                        protoEvent.getFqdn(),
                                        protoEvent.getType().getNumber()));
                    }
                    fulfillState(initialPromise, events);
                });
    }

    /** Marks this tracker as destroyed and settles any pending operations. */
    void destroy() {
        mIsDestroyed = true;
        List<Promise<@Nullable Void>> pendingWrites = new ArrayList<>(mPendingWrites);
        mPendingWrites.clear();
        List<Promise<List<WebsiteEvent>>> pendingStates = new ArrayList<>(mPendingStates);
        mPendingStates.clear();
        try {
            for (Promise<@Nullable Void> writePromise : pendingWrites) {
                if (writePromise.isPending()) writePromise.reject();
            }
        } finally {
            for (Promise<List<WebsiteEvent>> statePromise : pendingStates) {
                if (statePromise.isPending()) statePromise.fulfill(new ArrayList<>());
            }
        }
    }

    private boolean isDestroyed() {
        return mIsDestroyed || mBridge.isDestroyed();
    }

    /** Query all events in the half-open range [start, end) */
    public Promise<List<WebsiteEvent>> queryWebsiteEvents(long start, long end) {
        assert start < end;
        if (isDestroyed()) return Promise.fulfilled(new ArrayList<>());
        return mStatePromise.then(
                (Function<List<WebsiteEvent>, List<WebsiteEvent>>)
                        (result) -> {
                            if (isDestroyed()) return new ArrayList<>();
                            UsageStatsMetricsReporter.reportMetricsEvent(
                                    UsageStatsMetricsEvent.QUERY_EVENTS);
                            List<WebsiteEvent> sublist = sublistFromTimeRange(start, end, result);
                            List<WebsiteEvent> sublistCopy = new ArrayList<>(sublist.size());
                            sublistCopy.addAll(sublist);
                            return sublistCopy;
                        });
    }

    /**
     * Adds an event to the end of the list of events. Adding an event whose timestamp precedes the
     * last event in the list is illegal. The returned promise will be fulfilled once persistence
     * succeeds, and rejected if persistence fails.
     */
    public Promise<@Nullable Void> addWebsiteEvent(WebsiteEvent event) {
        return enqueueWrite(
                (callback) ->
                        mBridge.addEvents(
                                Collections.singletonList(getProtoEvent(event)), callback),
                (events) -> events.add(event));
    }

    /** Remove every item in the list of events. */
    public Promise<@Nullable Void> clearAll() {
        return enqueueWrite(mBridge::deleteAllEvents, List::clear);
    }

    /** Removes items in the list in the half-open range [startTimeMs, endTimeMs). */
    public Promise<@Nullable Void> clearRange(long startTimeMs, long endTimeMs) {
        return enqueueWrite(
                (callback) -> mBridge.deleteEventsInRange(startTimeMs, endTimeMs, callback),
                (events) -> sublistFromTimeRange(startTimeMs, endTimeMs, events).clear());
    }

    /** Clear any events that have a domain in fqdns. */
    public Promise<@Nullable Void> clearDomains(List<String> fqdns) {
        return enqueueWrite(
                (callback) ->
                        mBridge.deleteEventsWithMatchingDomains(
                                fqdns.toArray(new String[fqdns.size()]), callback),
                (events) -> filterMatchingDomains(fqdns, events));
    }

    private Promise<@Nullable Void> enqueueWrite(
            Consumer<Callback<Boolean>> bridgeWrite, Consumer<List<WebsiteEvent>> onSuccess) {
        if (isDestroyed()) return Promise.rejected();
        Promise<@Nullable Void> resultPromise = new Promise<>();
        Promise<List<WebsiteEvent>> nextStatePromise = new Promise<>();
        mPendingWrites.add(resultPromise);
        mPendingStates.add(nextStatePromise);
        mStatePromise.then(
                (events) -> {
                    if (isDestroyed()) {
                        try {
                            rejectWrite(resultPromise);
                        } finally {
                            fulfillState(nextStatePromise, events);
                        }
                        return;
                    }
                    bridgeWrite.accept(
                            (didSucceed) -> {
                                try {
                                    if (isDestroyed()) {
                                        rejectWrite(resultPromise);
                                    } else if (didSucceed) {
                                        onSuccess.accept(events);
                                        fulfillWrite(resultPromise);
                                    } else {
                                        rejectWrite(resultPromise);
                                    }
                                } finally {
                                    fulfillState(nextStatePromise, events);
                                }
                            });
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

    private void fulfillWrite(Promise<@Nullable Void> writePromise) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.fulfill(null);
    }

    private void rejectWrite(Promise<@Nullable Void> writePromise) {
        rejectWrite(writePromise, null);
    }

    private void rejectWrite(Promise<@Nullable Void> writePromise, @Nullable Exception reason) {
        mPendingWrites.remove(writePromise);
        if (writePromise.isPending()) writePromise.reject(reason);
    }

    private void fulfillState(Promise<List<WebsiteEvent>> statePromise, List<WebsiteEvent> events) {
        mPendingStates.remove(statePromise);
        if (statePromise.isPending()) statePromise.fulfill(events);
    }

    private void rejectState(Promise<List<WebsiteEvent>> statePromise, @Nullable Exception reason) {
        mPendingStates.remove(statePromise);
        if (statePromise.isPending()) statePromise.reject(reason);
    }

    private WebsiteEventProtos.WebsiteEvent getProtoEvent(WebsiteEvent event) {
        return WebsiteEventProtos.WebsiteEvent.newBuilder()
                .setFqdn(event.getFqdn())
                .setTimestamp(getProtoTimestamp(event.getTimestamp()))
                .setType(getProtoEventType(event.getType()))
                .build();
    }

    private Timestamp getProtoTimestamp(long timestampMs) {
        return Timestamp.newBuilder()
                .setSeconds(TimeUnit.MILLISECONDS.toSeconds(timestampMs))
                .setNanos((int) TimeUnit.MILLISECONDS.toNanos(timestampMs % 1000))
                .build();
    }

    private WebsiteEventProtos.WebsiteEvent.EventType getProtoEventType(
            @WebsiteEvent.EventType int eventType) {
        switch (eventType) {
            case WebsiteEvent.EventType.START:
                return WebsiteEventProtos.WebsiteEvent.EventType.START_BROWSING;
            case WebsiteEvent.EventType.STOP:
                return WebsiteEventProtos.WebsiteEvent.EventType.STOP_BROWSING;
            default:
                return WebsiteEventProtos.WebsiteEvent.EventType.UNKNOWN;
        }
    }

    private long getJavaTimestamp(Timestamp protoTimestamp) {
        return TimeUnit.SECONDS.toMillis(protoTimestamp.getSeconds())
                + TimeUnit.NANOSECONDS.toMillis(protoTimestamp.getNanos());
    }

    private static List<WebsiteEvent> sublistFromTimeRange(
            long start, long end, List<WebsiteEvent> websiteList) {
        return websiteList.subList(indexOf(start, websiteList), indexOf(end, websiteList));
    }

    private static int indexOf(long time, List<WebsiteEvent> websiteList) {
        for (int i = 0; i < websiteList.size(); i++) {
            if (time <= websiteList.get(i).getTimestamp()) return i;
        }
        return websiteList.size();
    }

    private static void filterMatchingDomains(List<String> fqdns, List<WebsiteEvent> websiteList) {
        Iterator<WebsiteEvent> eventsIterator = websiteList.iterator();
        while (eventsIterator.hasNext()) {
            if (fqdns.contains(eventsIterator.next().getFqdn())) {
                eventsIterator.remove();
            }
        }
    }
}
