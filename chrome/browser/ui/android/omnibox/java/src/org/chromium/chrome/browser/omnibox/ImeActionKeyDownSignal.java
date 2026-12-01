// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import android.os.Bundle;
import android.text.TextUtils;

import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownTimestampStatus;

/**
 * Contract of the IME action key-down signal, an IME-agnostic private IME protocol that lets the
 * editor react to a touch-down on the IME action key (e.g. Go/Search) before the key is released
 * and the editor action is performed.
 *
 * <ul>
 *   <li>The editor opts in by listing {@code "<host app package>.sendImeActionKeyDown"} in {@code
 *       EditorInfo#privateImeOptions}, where the host app package is the editor's own package name
 *       (i.e. {@code EditorInfo#packageName}).
 *   <li>A supporting IME (e.g. Gboard) then sends the private IME command {@code "<IME
 *       package>.IME_ACTION_KEY_DOWN"} on touch-down of its action key. The IME package is not
 *       known in advance, so any non-empty package prefix is accepted.
 *   <li>The command data carries the touch-down time ({@link #EXTRA_DOWN_TIME_MS}, a {@code long}
 *       in the {@code SystemClock#uptimeMillis()} time base) and the editor action ({@code
 *       "imeAction"}, an {@code int}). The editor action is intentionally not checked: it is
 *       derived from the {@code EditorInfo} supplied by the editor itself, and IMEs that omit it
 *       should still be supported.
 * </ul>
 *
 * <p>Only the IME currently bound to the editor can send private commands, and the signal only
 * triggers work that a touch-down on a suggestion could trigger as well.
 */
@NullMarked
final class ImeActionKeyDownSignal {
    /** Key added to {@code EditorInfo#privateImeOptions}, prefixed by the host app package. */
    private static final String OPT_IN_KEY = "sendImeActionKeyDown";

    /** Suffix of the private IME command action, prefixed by the sending IME's package name. */
    private static final String COMMAND_SUFFIX = ".IME_ACTION_KEY_DOWN";

    /** Bundle key of the touch-down time, in the {@code SystemClock#uptimeMillis()} time base. */
    static final String EXTRA_DOWN_TIME_MS = "downTimeMs";

    /** Separator between entries of {@code EditorInfo#privateImeOptions}. */
    private static final String PRIVATE_IME_OPTIONS_SEPARATOR = ",";

    private ImeActionKeyDownSignal() {}

    /**
     * Returns {@code privateImeOptions} with the opt-in entry appended.
     *
     * @param privateImeOptions The current {@code EditorInfo#privateImeOptions}, preserved as is.
     * @param hostPackageName The package name of the app hosting the editor.
     */
    static String appendOptIn(@Nullable String privateImeOptions, String hostPackageName) {
        String optIn = hostPackageName + "." + OPT_IN_KEY;
        if (TextUtils.isEmpty(privateImeOptions)) return optIn;
        return privateImeOptions + PRIVATE_IME_OPTIONS_SEPARATOR + optIn;
    }

    /**
     * Returns whether {@code action} is the IME action key-down command, i.e. {@code "<IME
     * package>.IME_ACTION_KEY_DOWN"} with a non-empty IME package.
     */
    static boolean isCommand(@Nullable String action) {
        return action != null
                && action.length() > COMMAND_SUFFIX.length()
                && action.endsWith(COMMAND_SUFFIX);
    }

    /**
     * Returns the touch-down time carried by the command, in the {@code SystemClock#uptimeMillis()}
     * time base, and records its validation status. Returns {@code null} when the {@link Bundle} is
     * missing or cannot be unparcelled, or when the timestamp is missing, not a {@code long}, not
     * positive, or in the future.
     */
    static @Nullable Long getDownTimeMs(@Nullable Bundle data) {
        if (data == null) {
            OmniboxMetrics.recordImeActionKeyDownTimestampStatus(
                    ImeActionKeyDownTimestampStatus.MISSING_OR_MALFORMED_BUNDLE);
            return null;
        }

        long downTimeMs;
        try {
            if (!data.containsKey(EXTRA_DOWN_TIME_MS)) {
                OmniboxMetrics.recordImeActionKeyDownTimestampStatus(
                        ImeActionKeyDownTimestampStatus.MISSING_TIMESTAMP);
                return null;
            }
            // Distinguish a non-long (or null) value from a legitimate 0L without deprecated
            // Bundle#get(String): getLong() returns its defaultValue whenever the value is null or
            // not a Long, so two calls with different defaults disagree only for non-long values.
            downTimeMs = data.getLong(EXTRA_DOWN_TIME_MS, 0L);
            if (downTimeMs == 0L && data.getLong(EXTRA_DOWN_TIME_MS, 1L) != 0L) {
                OmniboxMetrics.recordImeActionKeyDownTimestampStatus(
                        ImeActionKeyDownTimestampStatus.NOT_A_LONG);
                return null;
            }
        } catch (Throwable t) {
            // Catches un-parceling exceptions (e.g. BadParcelableException) from untrusted IMEs.
            OmniboxMetrics.recordImeActionKeyDownTimestampStatus(
                    ImeActionKeyDownTimestampStatus.MISSING_OR_MALFORMED_BUNDLE);
            return null;
        }

        if (downTimeMs <= 0L) {
            OmniboxMetrics.recordImeActionKeyDownTimestampStatus(
                    ImeActionKeyDownTimestampStatus.NON_POSITIVE);
            return null;
        }
        if (downTimeMs > TimeUtils.uptimeMillis()) {
            OmniboxMetrics.recordImeActionKeyDownTimestampStatus(
                    ImeActionKeyDownTimestampStatus.IN_FUTURE);
            return null;
        }

        OmniboxMetrics.recordImeActionKeyDownTimestampStatus(ImeActionKeyDownTimestampStatus.VALID);
        return downTimeMs;
    }
}
