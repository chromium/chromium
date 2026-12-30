// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.visited_url_ranking.url_grouping;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;

/** Information about a group suggestion. */
@JNINamespace("visited_url_ranking")
@NullMarked
public class GroupSuggestion {
    public final int[] tabIds;
    public final int suggestionId;
    public final int suggestionReason;
    public final String suggestedName;
    public final String promoHeader;
    public final String promoContents;

    public GroupSuggestion(
            int[] tabIds,
            int suggestionId,
            int suggestionReason,
            String suggestedName,
            String promoHeader,
            String promoContents) {
        this.tabIds = tabIds;
        this.suggestionId = suggestionId;
        this.suggestionReason = suggestionReason;
        this.suggestedName = suggestedName;
        this.promoHeader = promoHeader;
        this.promoContents = promoContents;
    }

    @CalledByNative
    private static GroupSuggestion createGroupSuggestion(
            @JniType("std::vector<int32_t>") int[] tabIds,
            int suggestionId,
            int suggestionReason,
            @JniType("std::u16string") String suggestedName,
            @JniType("std::string") String promoHeader,
            @JniType("std::string") String promoContents) {
        return new GroupSuggestion(
                tabIds, suggestionId, suggestionReason, suggestedName, promoHeader, promoContents);
    }
}
