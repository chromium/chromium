// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.safety_hub;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.view.LayoutInflater;
import android.view.ViewGroup;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.magic_stack.ModuleProvider;
import org.chromium.chrome.browser.magic_stack.ModuleProviderBuilder;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.function.Supplier;

/** {@link ModuleProviderBuilder} that builds the Safety Hub Magic Stack module. */
@NullMarked
public class SafetyHubMagicStackBuilder implements ModuleProviderBuilder {
    private final Context mContext;
    private final OneshotSupplier<ProfileProvider> mProfileProviderSupplier;
    private final TabModelSelector mTabModelSelector;
    private final Supplier<ModalDialogManager> mModalDialogManagerSupplier;

    public SafetyHubMagicStackBuilder(
            Context context,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            TabModelSelector tabModelSelector,
            Supplier<ModalDialogManager> modalDialogManagerSupplier) {
        mContext = context;
        mProfileProviderSupplier = profileProviderSupplier;
        mTabModelSelector = tabModelSelector;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;

        recordMetricForMagicStackSettingState();
    }

    /**
     * Records the metric related to the settings state of the safety hub magic stack module. This
     * should only be recorded on start up.
     */
    private void recordMetricForMagicStackSettingState() {
        // On a cold start this runs before native is initialized, when there is no profile yet.
        // When the activity is recreated after native is initialized, its profile is already set.
        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        Profile profile = profileProvider == null ? null : profileProvider.getOriginalProfile();
        boolean magicStackModuleEnabled =
                HomeModulesConfigManager.getForProfile(profile)
                        .getPrefModuleTypeEnabled(ModuleType.SAFETY_HUB);
        RecordHistogram.recordBooleanHistogram(
                "Settings.SafetyHub.MagicStack.StateOnStartup", magicStackModuleEnabled);
    }

    @Override
    public boolean build(
            ModuleDelegate moduleDelegate, Callback<ModuleProvider> onModuleBuiltCallback) {
        Profile profile = assumeNonNull(mProfileProviderSupplier.get()).getOriginalProfile();
        SafetyHubMagicStackCoordinator coordinator =
                new SafetyHubMagicStackCoordinator(
                        mContext,
                        profile,
                        mTabModelSelector,
                        moduleDelegate,
                        mModalDialogManagerSupplier);
        onModuleBuiltCallback.onResult(coordinator);
        return true;
    }

    @Override
    public ViewGroup createView(ViewGroup parentView) {
        return (ViewGroup)
                LayoutInflater.from(mContext)
                        .inflate(R.layout.safety_hub_magic_stack_view, parentView, false);
    }

    @Override
    public void bind(PropertyModel model, ViewGroup view, PropertyKey propertyKey) {
        SafetyHubMagicStackViewBinder.bind(model, view, propertyKey);
    }

    @Override
    public boolean isEligible() {
        // The Safety Hub is not fully supported on Automotive.
        if (DeviceInfo.isAutomotive()) return false;

        return mProfileProviderSupplier.get() != null;
    }
}
