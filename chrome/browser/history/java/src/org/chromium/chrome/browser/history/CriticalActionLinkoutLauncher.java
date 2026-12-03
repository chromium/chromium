// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.critical_actions.ActionType;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/**
 * Opens the Chrome surface where a critical action can be reviewed, like the critical action
 * linkouts on chrome://history.
 */
@NullMarked
public interface CriticalActionLinkoutLauncher {
    /** Creates a {@link CriticalActionLinkoutLauncher} for a history UI. */
    @FunctionalInterface
    interface Factory {
        /**
         * @param activity The activity that hosts the history UI.
         * @param profile The profile of the history UI.
         * @param modalDialogManagerSupplier Supplies the {@link ModalDialogManager} that Password
         *     Manager needs. Null if there's none, e.g. in Page Info.
         * @param tabSupplier Supplies the current tab. Null if the history UI is shown in a
         *     separate activity.
         */
        CriticalActionLinkoutLauncher create(
                Activity activity,
                Profile profile,
                @Nullable Supplier<ModalDialogManager> modalDialogManagerSupplier,
                @Nullable Supplier<@Nullable Tab> tabSupplier);
    }

    /**
     * Returns whether {@link #open} can currently open a surface for critical actions of the given
     * type.
     */
    boolean canLinkout(@ActionType int actionType);

    /**
     * Records the click and opens the surface for a critical action. Must only be called for action
     * types that {@link #canLinkout} when the action's row was bound.
     *
     * @param actionType The type of the critical action.
     * @param visitUrl The URL of the visit the action was performed on.
     */
    void open(@ActionType int actionType, GURL visitUrl);
}
