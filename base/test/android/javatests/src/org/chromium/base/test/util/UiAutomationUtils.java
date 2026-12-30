// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.util;

import android.app.UiAutomation;
import android.view.KeyEvent;

import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.uiautomator.Configurator;

import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;

/** Helper methods built around {@link UiAutomation}. */
@NullMarked
public final class UiAutomationUtils {
    private UiAutomationUtils() {}

    /**
     * Flushes pending WindowManager surface placement and SurfaceFlinger-to-{@code InputDispatcher}
     * input-window transactions.
     *
     * <p>There is no public API to wait for {@code WindowManagerService.syncInputTransactions()}
     * directly, so this injects an orphan {@link KeyEvent#ACTION_UP} {@link
     * KeyEvent#KEYCODE_UNKNOWN} event with {@code sync = true}, which {@code InputDispatcher} drops
     * as inconsistent so the app never sees it.
     */
    public static void syncInputTransactions() {
        if (BuildConfig.IS_ROBOLECTRIC) return;

        UiAutomation uiAutomation =
                InstrumentationRegistry.getInstrumentation()
                        .getUiAutomation(Configurator.getInstance().getUiAutomationFlags());
        assert uiAutomation != null : "UiAutomation is null";
        uiAutomation.injectInputEvent(
                new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_UNKNOWN), /* sync= */ true);
    }
}
