// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.signin.metrics.SigninAccessPoint;

/** The delegate to provide actions for the educational tips module. */
@NullMarked
public interface EducationTipModuleActionDelegate {

    /** Gets the application context. */
    Context getContext();

    /** Gets the tab model selector. */
    TabModelSelector getTabModelSelector();

    /** Gets the instance of {@link BottomSheetController}. */
    BottomSheetController getBottomSheetController();

    /**
     * Opens the Hub layout and displays a specific pane.
     *
     * @param paneId The id of the pane to show.
     */
    void openHubPane(@PaneId int paneId);

    /** Opens the grid tab switcher and show the tab grip Iph dialog. */
    void openTabGroupIphDialog();

    /** Opens the app menu and highlights the quick delete menu item. */
    void openAndHighlightQuickDeleteMenuItem();

    /**
     * Opens the NTP theme customization bottom sheet.
     *
     * @param profile The profile of the magic stack.
     */
    void openNtpThemeCustomizationBottomSheet(Profile profile);

    /** Opts the user in to Tips notifications and confirms it with a snackbar. */
    void optInToTipsNotifications();

    /**
     * Opens the history sync opt in page.
     *
     * @param profile The profile of the magic stack.
     * @param removeModuleCallback The callback to remove the module after the flow is complete.
     * @deprecated Use {@link #createBottomSheetSigninAndHistorySyncCoordinator} and {@link
     *     BottomSheetSigninAndHistorySyncCoordinator#startSigninFlow} instead.
     */
    void showHistorySyncOptInLegacy(Profile profile, Runnable removeModuleCallback);

    /**
     * Returns the total number of tabs for relaunch across both regular and incognito browsing
     * modes from persisted state.
     */
    int getTabCountForRelaunchFromPersistentStore();

    /**
     * Creates a coordinator for the history sync opt-in page.
     *
     * @param profile The profile of the magic stack.
     * @param delegate The delegate to notify when the flow is complete.
     * @param accessPoint The access point from which the flow was triggered.
     * @return The created {@link BottomSheetSigninAndHistorySyncCoordinator}.
     */
    BottomSheetSigninAndHistorySyncCoordinator createBottomSheetSigninAndHistorySyncCoordinator(
            Profile profile,
            BottomSheetSigninAndHistorySyncCoordinator.Delegate delegate,
            @SigninAccessPoint int accessPoint);

    /** Creates a configuration for the history sync opt in page. */
    BottomSheetSigninAndHistorySyncConfig createHistorySyncBottomSheetConfig();

    /**
     * Returns whether customized NTP background can be displayed on this device. It returns true on
     * tablets, while checks whether edge-to-edge is enabled on phones.
     */
    boolean supportCustomizedNtpTheme();

    /**
     * Returns whether the Fusebox guided tour is currently eligible on this device and profile.
     *
     * @param profile The profile of the magic stack.
     */
    boolean isFuseboxGuidedTourEligible(Profile profile);

    /** Starts the Fusebox guided tour in the Omnibox. */
    void startFuseboxGuidedTour();
}
