// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import android.app.Activity;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.DownloadOpenSource;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.password_manager.ManagePasswordsReferrer;
import org.chromium.chrome.browser.password_manager.PasswordManagerLauncher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.critical_actions.ActionType;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/** {@link CriticalActionLinkoutLauncher} implementation backed by Chrome's settings surfaces. */
@NullMarked
public final class CriticalActionLinkoutLauncherImpl implements CriticalActionLinkoutLauncher {
    private final Activity mActivity;
    private final Profile mProfile;
    private final @Nullable Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final @Nullable Supplier<@Nullable Tab> mTabSupplier;

    /** See {@link CriticalActionLinkoutLauncher.Factory#create}. */
    public CriticalActionLinkoutLauncherImpl(
            Activity activity,
            Profile profile,
            @Nullable Supplier<ModalDialogManager> modalDialogManagerSupplier,
            @Nullable Supplier<@Nullable Tab> tabSupplier) {
        mActivity = activity;
        mProfile = profile;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mTabSupplier = tabSupplier;
    }

    /**
     * {@inheritDoc}
     *
     * <p>Password Manager needs a {@link ModalDialogManager}, so for password actions, this depends
     * on whether one is available when it's called.
     */
    @Override
    public boolean canLinkout(@ActionType int actionType) {
        if (actionType == ActionType.WEB_MCP_TOOL) return false;
        return !isPasswordAction(actionType) || getModalDialogManager() != null;
    }

    /**
     * {@inheritDoc}
     *
     * <p>Does nothing if Password Manager can no longer be opened.
     */
    @Override
    public void open(@ActionType int actionType, GURL visitUrl) {
        assert actionType != ActionType.WEB_MCP_TOOL : "WebMCP tool use has no linkout";
        if (isPasswordAction(actionType)) {
            ModalDialogManager modalDialogManager = getModalDialogManager();
            if (modalDialogManager == null) return;
            recordClick(actionType);
            // The passwords belong to the original profile, like the history. In Incognito, this
            // also opens the user's account passwords rather than the local ones.
            // TODO(crbug.com/579834304): Use a referrer for history once Password Manager has one.
            PasswordManagerLauncher.showPasswordSettings(
                    mActivity,
                    mProfile.getOriginalProfile(),
                    ManagePasswordsReferrer.CHROME_SETTINGS,
                    modalDialogManager,
                    /* managePasskeys= */ false);
            return;
        }
        recordClick(actionType);

        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        switch (actionType) {
            case ActionType.FORM_FILL:
            case ActionType.FORM_FILL_CONTACT_INFO:
                settingsNavigation.startSettings(mActivity, SettingsFragment.AUTOFILL_PROFILES);
                return;
            case ActionType.FORM_FILL_PAYMENTS:
                settingsNavigation.startSettings(mActivity, SettingsFragment.PAYMENT_METHODS);
                return;
            case ActionType.DOWNLOAD:
                // Unlike Settings and Password Manager, Downloads has separate Incognito UI. Like
                // other entry points, open the one of the current profile rather than switching
                // out of Incognito, even though Incognito Downloads don't list the regular
                // profile's downloads, which history shows even in Incognito.
                DownloadUtils.showDownloadManager(
                        mActivity,
                        getCurrentTabOfProfile(),
                        mProfile.getOtrProfileId(),
                        DownloadOpenSource.UNKNOWN);
                return;
            case ActionType.SETTING_CHANGE:
                Origin origin = Origin.create(visitUrl.getSpec());
                if (origin != null) {
                    settingsNavigation.startSettings(
                            mActivity,
                            SingleWebsiteSettings.class,
                            SingleWebsiteSettings.createFragmentArgsForSite(origin.toString()));
                    return;
                }
                break;
            default:
                break;
        }
        // Like on Desktop, unknown actions and setting changes on visits without a valid origin
        // open Chrome settings.
        settingsNavigation.startSettings(mActivity);
    }

    private static void recordClick(@ActionType int actionType) {
        RecordHistogram.recordEnumeratedHistogram(
                "HistoryPage.CriticalAction.Click", actionType, ActionType.MAX_VALUE + 1);
    }

    private static boolean isPasswordAction(@ActionType int actionType) {
        return actionType == ActionType.CREDENTIAL_ACCESS
                || actionType == ActionType.GOOGLE_PASSWORD_MANAGER
                || actionType == ActionType.FEDERATED_LOGIN
                || actionType == ActionType.CREDENTIALS_OTP;
    }

    private @Nullable ModalDialogManager getModalDialogManager() {
        return mModalDialogManagerSupplier != null ? mModalDialogManagerSupplier.get() : null;
    }

    /**
     * Returns the current tab if it belongs to the history UI's profile. Downloads of the tab's
     * profile are shown when there's one, but e.g. the Hub's History pane shows the original
     * profile's history while its current tab may be Incognito.
     */
    private @Nullable Tab getCurrentTabOfProfile() {
        Tab tab = mTabSupplier != null ? mTabSupplier.get() : null;
        return tab != null && mProfile.equals(tab.getProfile()) ? tab : null;
    }
}
