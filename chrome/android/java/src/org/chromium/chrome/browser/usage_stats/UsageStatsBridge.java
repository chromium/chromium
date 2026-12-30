// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import com.google.protobuf.InvalidProtocolBufferException;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.usage_stats.WebsiteEventProtos.WebsiteEvent;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/** Provides access to native implementation of usage stats storage. */
@JNINamespace("usage_stats")
@NullMarked
public class UsageStatsBridge {
    private final UsageStatsService mUsageStatsService;

    private long mNativeUsageStatsBridge;

    /**
     * Creates a {@link UsageStatsBridge} for accessing native usage stats storage implementation
     * for the current user, and initial native side bridge.
     *
     * @param profile {@link Profile} of the user for whom we are tracking usage stats.
     */
    public UsageStatsBridge(Profile profile, UsageStatsService usageStatsService) {
        mNativeUsageStatsBridge = UsageStatsBridgeJni.get().init(this, profile);
        mUsageStatsService = usageStatsService;
    }

    /** Returns whether the native side of this bridge has been destroyed. */
    public boolean isDestroyed() {
        return mNativeUsageStatsBridge == 0;
    }

    /** Cleans up native side of this bridge. Safe to call multiple times. */
    public void destroy() {
        if (isDestroyed()) return;
        long nativePtr = mNativeUsageStatsBridge;
        mNativeUsageStatsBridge = 0;
        UsageStatsBridgeJni.get().destroy(nativePtr);
    }

    private <T> boolean failIfDestroyed(Callback<T> callback, Supplier<T> fallback) {
        if (!isDestroyed()) return false;
        callback.onResult(fallback.get());
        return true;
    }

    public void getAllEvents(Callback<List<WebsiteEvent>> callback) {
        if (failIfDestroyed(callback, ArrayList::new)) return;
        UsageStatsBridgeJni.get().getAllEvents(mNativeUsageStatsBridge, callback);
    }

    public void queryEventsInRange(
            long startMs, long endMs, Callback<List<WebsiteEvent>> callback) {
        if (failIfDestroyed(callback, ArrayList::new)) return;
        long startSeconds = TimeUnit.MILLISECONDS.toSeconds(startMs);
        long endSeconds = TimeUnit.MILLISECONDS.toSeconds(endMs);
        UsageStatsBridgeJni.get()
                .queryEventsInRange(mNativeUsageStatsBridge, startSeconds, endSeconds, callback);
    }

    public void addEvents(List<WebsiteEvent> events, Callback<Boolean> callback) {
        if (failIfDestroyed(callback, () -> false)) return;

        byte[][] serializedEvents = new byte[events.size()][];

        for (int i = 0; i < events.size(); i++) {
            WebsiteEvent event = events.get(i);
            serializedEvents[i] = event.toByteArray();
        }

        UsageStatsBridgeJni.get().addEvents(mNativeUsageStatsBridge, serializedEvents, callback);
    }

    public void deleteAllEvents(Callback<Boolean> callback) {
        if (failIfDestroyed(callback, () -> false)) return;
        UsageStatsBridgeJni.get().deleteAllEvents(mNativeUsageStatsBridge, callback);
    }

    public void deleteEventsInRange(long startMs, long endMs, Callback<Boolean> callback) {
        if (failIfDestroyed(callback, () -> false)) return;
        long startSeconds = TimeUnit.MILLISECONDS.toSeconds(startMs);
        long endSeconds = TimeUnit.MILLISECONDS.toSeconds(endMs);
        UsageStatsBridgeJni.get()
                .deleteEventsInRange(mNativeUsageStatsBridge, startSeconds, endSeconds, callback);
    }

    public void deleteEventsWithMatchingDomains(String[] domains, Callback<Boolean> callback) {
        if (failIfDestroyed(callback, () -> false)) return;
        UsageStatsBridgeJni.get()
                .deleteEventsWithMatchingDomains(mNativeUsageStatsBridge, domains, callback);
    }

    public void getAllSuspensions(Callback<List<String>> callback) {
        if (failIfDestroyed(callback, ArrayList::new)) return;
        UsageStatsBridgeJni.get()
                .getAllSuspensions(
                        mNativeUsageStatsBridge,
                        arr -> {
                            callback.onResult(new ArrayList<>(Arrays.asList(arr)));
                        });
    }

    public void setSuspensions(String[] domains, Callback<Boolean> callback) {
        if (failIfDestroyed(callback, () -> false)) return;
        UsageStatsBridgeJni.get().setSuspensions(mNativeUsageStatsBridge, domains, callback);
    }

    public void getAllTokenMappings(Callback<Map<String, String>> callback) {
        if (failIfDestroyed(callback, HashMap::new)) return;
        // Copy into a HashMap because JNI returns an unmodifiable map when empty, and callers
        // (such as TokenTracker) mutate the returned map.
        UsageStatsBridgeJni.get()
                .getAllTokenMappings(
                        mNativeUsageStatsBridge, map -> callback.onResult(new HashMap<>(map)));
    }

    public void setTokenMappings(Map<String, String> mappings, Callback<Boolean> callback) {
        if (failIfDestroyed(callback, () -> false)) return;

        UsageStatsBridgeJni.get().setTokenMappings(mNativeUsageStatsBridge, mappings, callback);
    }

    @CalledByNative
    private static void createEventListAndRunCallback(
            @JniType("std::vector<std::string>") byte[][] serializedEvents,
            Callback<List<WebsiteEvent>> callback) {
        List<WebsiteEvent> events = new ArrayList<>(serializedEvents.length);

        for (byte[] serialized : serializedEvents) {
            try {
                WebsiteEvent event = WebsiteEvent.parseFrom(serialized);
                events.add(event);
            } catch (InvalidProtocolBufferException e) {
                // Consume exception for now, ignoring unparseable events.
            }
        }

        callback.onResult(events);
    }

    @CalledByNative
    private void onAllHistoryDeleted() {
        mUsageStatsService.onAllHistoryDeleted();
    }

    @CalledByNative
    private void onHistoryDeletedInRange(long startTimeMs, long endTimeMs) {
        mUsageStatsService.onHistoryDeletedInRange(startTimeMs, endTimeMs);
    }

    @CalledByNative
    private void onHistoryDeletedForDomains(
            @JniType("std::vector<std::string>") List<String> fqdns) {
        mUsageStatsService.onHistoryDeletedForDomains(fqdns);
    }

    @NativeMethods
    interface Natives {
        long init(UsageStatsBridge self, @JniType("Profile*") Profile profile);

        void destroy(long nativeUsageStatsBridge);

        void getAllEvents(long nativeUsageStatsBridge, Callback<List<WebsiteEvent>> callback);

        void queryEventsInRange(
                long nativeUsageStatsBridge,
                long start,
                long end,
                Callback<List<WebsiteEvent>> callback);

        void addEvents(
                long nativeUsageStatsBridge,
                @JniType("std::vector<std::string>") byte[][] events,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);

        void deleteAllEvents(
                long nativeUsageStatsBridge,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);

        void deleteEventsInRange(
                long nativeUsageStatsBridge,
                long start,
                long end,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);

        void deleteEventsWithMatchingDomains(
                long nativeUsageStatsBridge,
                @JniType("std::vector<std::string>") String[] domains,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);

        void getAllSuspensions(
                long nativeUsageStatsBridge,
                @JniType("base::OnceCallback<void(const std::vector<std::string>&)>")
                        Callback<String[]> callback);

        void setSuspensions(
                long nativeUsageStatsBridge,
                @JniType("std::vector<std::string>") String[] domains,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);

        void getAllTokenMappings(
                long nativeUsageStatsBridge,
                @JniType("base::OnceCallback<void(const std::map<std::string, std::string>&)>")
                        Callback<Map<String, String>> callback);

        void setTokenMappings(
                long nativeUsageStatsBridge,
                @JniType("std::map<std::string, std::string>") Map<String, String> mappings,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);
    }
}
