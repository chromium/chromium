// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.glic.GlicActivityIcon;
import org.chromium.chrome.browser.tab.Tab;

/** Data representation of an Activity Hub row displayed in the activity list menu/bubble. */
@JNINamespace("glic")
@NullMarked
public class GlicActivityRowData {
    static final int NO_TASK_ID = -1;

    public final int taskId;
    public final @Nullable String conversationId;
    public final String title;
    public final String subtitle;
    public final @GlicActivityIcon int iconType;
    public final boolean isEnabled;
    public final boolean hasTab;
    public final boolean needsReview;
    public final boolean isHighlighted;

    /**
     * Android ID of the tab associated with the activity, or {@link Tab#INVALID_TAB_ID} if none.
     */
    public final int tabId;

    /** Constructs a {@link GlicActivityRowData} instance. */
    @CalledByNative
    private GlicActivityRowData(
            int taskId,
            @JniType("std::optional<std::string>") @Nullable String conversationId,
            @JniType("std::u16string") String title,
            @JniType("std::u16string") String subtitle,
            @JniType("glic::GlicActivityIcon") @GlicActivityIcon int iconType,
            boolean isEnabled,
            boolean hasTab,
            boolean needsReview,
            boolean isHighlighted,
            int tabId) {
        this.taskId = taskId;
        this.conversationId = conversationId;
        this.title = title;
        this.subtitle = subtitle;
        this.iconType = iconType;
        this.isEnabled = isEnabled;
        this.hasTab = hasTab;
        this.needsReview = needsReview;
        this.isHighlighted = isHighlighted;
        this.tabId = tabId;
    }

    /** Creates row data representing an actor task entry. */
    @VisibleForTesting
    public static GlicActivityRowData forTask(
            int taskId,
            String title,
            String subtitle,
            @GlicActivityIcon int iconType,
            boolean isEnabled,
            boolean hasTab,
            boolean needsReview,
            boolean isHighlighted,
            int tabId) {
        return new GlicActivityRowData(
                taskId,
                /* conversationId= */ null,
                title,
                subtitle,
                iconType,
                isEnabled,
                hasTab,
                needsReview,
                isHighlighted,
                tabId);
    }

    /** Creates row data representing an actor task entry with an explicit conversation id. */
    static GlicActivityRowData forTaskWithConversationIdForTesting(
            int taskId,
            @Nullable String conversationId,
            String title,
            String subtitle,
            @GlicActivityIcon int iconType,
            boolean isEnabled,
            boolean hasTab,
            boolean needsReview,
            boolean isHighlighted,
            int tabId) {
        return new GlicActivityRowData(
                taskId,
                conversationId,
                title,
                subtitle,
                iconType,
                isEnabled,
                hasTab,
                needsReview,
                isHighlighted,
                tabId);
    }

    /** Creates row data representing a background conversation entry. */
    @VisibleForTesting
    public static GlicActivityRowData forConversation(
            String conversationId,
            String title,
            String subtitle,
            @GlicActivityIcon int iconType,
            boolean isHighlighted) {
        return new GlicActivityRowData(
                NO_TASK_ID,
                conversationId,
                title,
                subtitle,
                iconType,
                /* isEnabled= */ true,
                /* hasTab= */ true,
                /* needsReview= */ false,
                isHighlighted,
                Tab.INVALID_TAB_ID);
    }

    /** Returns whether this row represents an actor task. */
    boolean isTaskRow() {
        return taskId != NO_TASK_ID;
    }
}
