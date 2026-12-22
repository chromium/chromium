// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.printing;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.printing.PrintingController;
import org.chromium.printing.PrintingControllerImpl;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.widget.Toast;

/** Helper class for triggering print flow for a Tab. */
@NullMarked
class PrintHelper {
    static @Nullable Activity getLiveActivity(WindowAndroid windowAndroid) {
        if (windowAndroid.isDestroyed()) return null;
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return null;
        return activity;
    }

    /**
     * Triggers printing for the specified tab.
     *
     * @param tab The tab to print.
     * @return true if printing was successfully started, false otherwise.
     */
    static boolean printTab(@Nullable Tab tab) {
        return printTabInternal(tab, /* preparedNativePage= */ null);
    }

    private static void startPrintAfterPrepare(Tab tab, NativePage preparedNativePage) {
        printTabInternal(tab, preparedNativePage);
    }

    private static boolean printTabInternal(
            @Nullable Tab tab, @Nullable NativePage preparedNativePage) {
        if (tab == null || !tab.isInitialized()) {
            return false;
        }

        if (!UserPrefs.get(tab.getProfile()).getBoolean(Pref.PRINTING_ENABLED)) {
            return false;
        }

        WindowAndroid windowAndroid = tab.getWindowAndroid();
        if (windowAndroid == null) return false;
        Activity activity = getLiveActivity(windowAndroid);
        if (activity == null) return false;

        PrintingController printingController = PrintingControllerImpl.getInstance(windowAndroid);
        if (printingController.isBusy()) return false;

        if (preparedNativePage == null) {
            if (tab.isNativePage()) {
                NativePage nativePage = tab.getNativePage();
                if (nativePage != null && !nativePage.isPdf()) {
                    Toast.makeText(activity, R.string.toast_disallow_print, Toast.LENGTH_LONG)
                            .show();
                    return false;
                }
                if (nativePage != null
                        && nativePage.onStartingPrint(
                                () -> startPrintAfterPrepare(tab, nativePage))) {
                    return true;
                }
            }
        } else if (!tab.isNativePage()
                || tab.getNativePage() != preparedNativePage
                || !preparedNativePage.isPdf()) {
            return false;
        }

        return printingController.startPrint(new TabPrinter(tab));
    }
}
