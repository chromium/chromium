// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.ntp_cards;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.getSettingsPreferenceKey;
import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.getTitleForModuleType;
import static org.chromium.chrome.browser.magic_stack.HomeModulesUtils.updateBooleanUserPrefs;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationViewProperties.ALL_NTP_CARDS_SWITCH_ON_CHECKED_CHANGE_LISTENER;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationViewProperties.ARE_CARDS_MANAGED_BY_POLICY;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationViewProperties.BACK_PRESS_HANDLER;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationViewProperties.IS_ALL_CARDS_SWITCH_CHECKED;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationViewProperties.LIST_CONTAINER_VIEW_DELEGATE;

import android.content.Context;
import android.view.View;
import android.widget.CompoundButton;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager;
import org.chromium.chrome.browser.magic_stack.HomeModulesUtils;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.ntp_customization.BottomSheetDelegate;
import org.chromium.chrome.browser.ntp_customization.ListContainerViewDelegate;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationMetricsUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * A mediator class that manages navigation between bottom sheets and manages the container view on
 * the NTP cards bottom sheet.
 */
@NullMarked
public class NtpCardsMediator {

    private static final String TAG = "XplatSyncedSetup";

    // LINT.IfChange(HomeModuleTypes)
    public static final Map<Integer, String> MODULE_TYPE_TO_USER_PREFS_KEY =
            Map.of(
                    ModuleType.SINGLE_TAB, Pref.TAB_RESUMPTION_HOME_MODULE_ENABLED,
                    ModuleType.PRICE_CHANGE, Pref.PRICE_TRACKING_HOME_MODULE_ENABLED,
                    ModuleType.SAFETY_HUB, Pref.SAFETY_CHECK_HOME_MODULE_ENABLED,
                    // We only need one "Chrome Tips" module.
                    ModuleType.DEFAULT_BROWSER_PROMO, Pref.TIPS_HOME_MODULE_ENABLED);
    // LINT.ThenChange()

    private final PropertyModel mContainerPropertyModel;
    private final PropertyModel mBottomSheetPropertyModel;
    private final PropertyModel mNtpCardsPropertyModel;
    private final Supplier<@Nullable Profile> mProfileSupplier;
    private final @Nullable ModuleRegistry mModuleRegistry;
    private final HomeModulesConfigManager mHomeModulesConfigManager;

    public NtpCardsMediator(
            PropertyModel containerPropertyModel,
            PropertyModel bottomSheetPropertyModel,
            PropertyModel ntpCardsPropertyModel,
            BottomSheetDelegate delegate,
            Supplier<@Nullable Profile> profileSupplier,
            @Nullable ModuleRegistry moduleRegistry,
            HomeModulesConfigManager homeModulesConfigManager) {
        mContainerPropertyModel = containerPropertyModel;
        mBottomSheetPropertyModel = bottomSheetPropertyModel;
        mNtpCardsPropertyModel = ntpCardsPropertyModel;
        mProfileSupplier = profileSupplier;
        mModuleRegistry = moduleRegistry;
        mHomeModulesConfigManager = homeModulesConfigManager;

        // When the cards are managed by policy, the switches show the policy value instead of the
        // user's own prefs. Set before the list delegate, which reads it when the switches are
        // rendered, and before the "all NTP cards" switch's listener, so that showing the policy
        // value doesn't change the user's pref. The NTP customization bottom sheet is closed when
        // the policy changes, so the policy is only read here.
        PrefService prefService = getPrefService();
        boolean areCardsManagedByPolicy =
                prefService != null && HomeModulesUtils.areCardsManagedByPolicy(prefService);
        mNtpCardsPropertyModel.set(ARE_CARDS_MANAGED_BY_POLICY, areCardsManagedByPolicy);
        mNtpCardsPropertyModel.set(
                IS_ALL_CARDS_SWITCH_CHECKED,
                areCardsManagedByPolicy
                        ? HomeModulesUtils.areCardsEnabledByPolicy(assumeNonNull(prefService))
                        : mHomeModulesConfigManager.getPrefAllCardsEnabled());
        mContainerPropertyModel.set(LIST_CONTAINER_VIEW_DELEGATE, createListDelegate());
        // Hides the back button when the NTP Cards bottom sheet is displayed standalone.
        mBottomSheetPropertyModel.set(
                BACK_PRESS_HANDLER,
                delegate.shouldShowAlone() ? null : v -> delegate.backPressOnCurrentBottomSheet());

        mNtpCardsPropertyModel.set(
                ALL_NTP_CARDS_SWITCH_ON_CHECKED_CHANGE_LISTENER,
                (compoundButton, isChecked) -> {
                    NtpCustomizationMetricsUtils.recordAllCardsToggledInConfiguration(isChecked);
                    mHomeModulesConfigManager.setPrefAllCardsEnabled(isChecked);
                });
    }

    /** Returns {@link ListContainerViewDelegate} that defines the content of each list item. */
    @VisibleForTesting
    ListContainerViewDelegate createListDelegate() {
        return new ListContainerViewDelegate() {
            @Override
            public List<Integer> getListItems() {
                return mModuleRegistry != null
                        ? mModuleRegistry.getModuleListShownInSettings(
                                assumeNonNull(mProfileSupplier.get()).getOriginalProfile())
                        : new ArrayList<>();
            }

            @Override
            public String getListItemTitle(int type, Context context) {
                return getTitleForModuleType(type, context);
            }

            @Override
            public @Nullable String getListItemSubtitle(int type, Context context) {
                return null;
            }

            @Override
            public View.@Nullable OnClickListener getListener(int type) {
                return null;
            }

            @Override
            public @Nullable Integer getTrailingIcon(int type) {
                return null;
            }

            @Override
            public @Nullable Integer getTrailingIconDescriptionResId(int type) {
                return null;
            }

            @Override
            public boolean isListItemChecked(int type) {
                // Shows the policy value when the cards are managed by policy. The user's own pref
                // isn't changed, since the switch's listener is set after it's checked.
                return mNtpCardsPropertyModel.get(ARE_CARDS_MANAGED_BY_POLICY)
                        ? mNtpCardsPropertyModel.get(IS_ALL_CARDS_SWITCH_CHECKED)
                        : mHomeModulesConfigManager.getPrefModuleTypeEnabled(type);
            }

            @Override
            public CompoundButton.OnCheckedChangeListener getOnCheckedChangeListener(int type) {
                return (button, newValue) -> {
                    mHomeModulesConfigManager.setPrefModuleTypeEnabled(type, newValue);
                    NtpCustomizationMetricsUtils.recordModuleToggledInBottomSheet(type, newValue);
                };
            }
        };
    }

    @VisibleForTesting
    void updateUserPrefs() {
        @Nullable Profile profile = mProfileSupplier.get();
        if (profile == null) {
            if (ChromeFeatureList.isEnabled(
                    ChromeFeatureList.CROSS_DEVICE_PREF_TRACKER_EXTRA_LOGS)) {
                Log.i(
                        TAG,
                        "NtpCardsMediatorupdateUserPrefs - profile supplier gave null profile,"
                                + " return early");
            }
            return; // Return if profile not ready yet
        }

        updateBooleanUserPrefs(
                ChromePreferenceKeys.HOME_MODULE_CARDS_ENABLED,
                Pref.MAGIC_STACK_HOME_MODULE_ENABLED,
                profile);
        for (@ModuleType int moduleType : MODULE_TYPE_TO_USER_PREFS_KEY.keySet()) {
            updateBooleanUserPrefs(
                    getSettingsPreferenceKey(moduleType),
                    assumeNonNull(MODULE_TYPE_TO_USER_PREFS_KEY.get(moduleType)),
                    profile);
        }
    }

    /**
     * Reacts to a configuration change of the "all NTP cards" toggle. It's ignored when the cards
     * are managed by policy, since the switches show the policy value then.
     */
    void onAllCardsConfigChanged(boolean isEnabled) {
        if (mNtpCardsPropertyModel.get(ARE_CARDS_MANAGED_BY_POLICY)) return;

        mNtpCardsPropertyModel.set(IS_ALL_CARDS_SWITCH_CHECKED, isEnabled);
    }

    private @Nullable PrefService getPrefService() {
        Profile profile = mProfileSupplier.get();
        return profile != null ? UserPrefs.get(profile.getOriginalProfile()) : null;
    }

    /** Clears the back press handler and click listeners of NTP cards bottom sheet. */
    void destroy() {
        mBottomSheetPropertyModel.set(BACK_PRESS_HANDLER, null);
        mContainerPropertyModel.set(LIST_CONTAINER_VIEW_DELEGATE, null);
        mNtpCardsPropertyModel.set(ALL_NTP_CARDS_SWITCH_ON_CHECKED_CHANGE_LISTENER, null);
        updateUserPrefs();
    }
}
