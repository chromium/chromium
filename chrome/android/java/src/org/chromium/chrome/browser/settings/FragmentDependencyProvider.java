// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import android.app.Activity;
import android.content.Context;
import android.os.Bundle;

import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.accessibility.settings.ChromeAccessibilitySettingsDelegate;
import org.chromium.chrome.browser.autofill.settings.AutofillAndPasswordsFragment;
import org.chromium.chrome.browser.autofill.settings.AutofillCreditCardEditor;
import org.chromium.chrome.browser.autofill.settings.AutofillLocalIbanEditor;
import org.chromium.chrome.browser.autofill.settings.options.AutofillOptionsCoordinator;
import org.chromium.chrome.browser.autofill.settings.options.AutofillOptionsFragment;
import org.chromium.chrome.browser.autofill.settings.personal_context.AutofillPersonalContextCoordinator;
import org.chromium.chrome.browser.autofill.settings.personal_context.AutofillPersonalContextFragment;
import org.chromium.chrome.browser.customtabs.CustomTabLauncherImpl;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.image_descriptions.ImageDescriptionsController;
import org.chromium.chrome.browser.image_descriptions.ImageDescriptionsSettings;
import org.chromium.chrome.browser.language.settings.LanguageSettings;
import org.chromium.chrome.browser.lifetime.ApplicationLifetime;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.password_manager.PasswordManagerHelper;
import org.chromium.chrome.browser.password_manager.PasswordStoreBridge;
import org.chromium.chrome.browser.privacy_guide.PrivacyGuideFragment;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.safety_check.SafetyCheckBridge;
import org.chromium.chrome.browser.safety_check.SafetyCheckCoordinator;
import org.chromium.chrome.browser.safety_check.SafetyCheckSettingsFragment;
import org.chromium.chrome.browser.safety_check.SafetyCheckUpdatesDelegateImpl;
import org.chromium.chrome.browser.safety_hub.SafetyHubBaseFragment;
import org.chromium.chrome.browser.safety_hub.SafetyHubFragment;
import org.chromium.chrome.browser.safety_hub.SafetyHubModuleDelegateImpl;
import org.chromium.chrome.browser.search_engines.settings.SearchEngineSettings;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.site_settings.ChromeSiteSettingsDelegate;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.settings.AccountManagementFragment;
import org.chromium.chrome.browser.sync.settings.GoogleServicesSettings;
import org.chromium.chrome.browser.sync.settings.ManageSyncSettings;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.accessibility.AccessibilitySettings;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.settings.FragmentSettingsNavigation;
import org.chromium.components.browser_ui.settings.SearchViewProvider;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.site_settings.BaseSiteSettingsFragment;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.Supplier;

/** Provides dependencies to fragments in the settings activity. */
@NullMarked
public class FragmentDependencyProvider extends FragmentManager.FragmentLifecycleCallbacks {
    // TODO(crbug.com/475144764): Use Context instead of Activity once sign-in launcher is
    // refactored.
    private final Activity mActivity;
    private final Profile mProfile;
    private final OneshotSupplier<WindowAndroid> mWindowAndroidSupplier;
    private final ActivityResultTracker mActivityResultTracker;

    // Here are UI dependencies, i.e. objects referencing UI objects (e.g. Views). They are
    // fundamentally circular dependencies because they are needed to construct UI objects.
    // Therefore we use suppliers to provide them once they become available.
    private final OneshotSupplier<SnackbarManager> mSnackbarManagerSupplier;
    private final OneshotSupplier<BottomSheetController> mBottomSheetControllerSupplier;
    // TODO(crbug.com/469772349): Simplify to Supplier<@Nullable ModalDialogManagerSupplier>
    private final MonotonicObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    private Supplier<@Nullable SettingsSearchCoordinator> mSearchCoordinatorSupplier;

    /**
     * Whether settings is being shown in a tab. Injected by the host so that the value stays
     * constant for the lifetime of this object, even if the screen width changes (e.g. the device
     * is folded or unfolded).
     */
    private final boolean mShownInTab;

    // The UI suppliers of a provider made by createPending(), until populateFrom() has resolved
    // them from the real provider. Null/false for a provider constructed with real suppliers.
    private @Nullable OneshotSupplierImpl<WindowAndroid> mPendingWindowAndroidSupplier;
    private @Nullable OneshotSupplierImpl<SnackbarManager> mPendingSnackbarManagerSupplier;
    private @Nullable OneshotSupplierImpl<BottomSheetController>
            mPendingBottomSheetControllerSupplier;
    private boolean mHasPendingSearchCoordinatorSupplier;

    public FragmentDependencyProvider(
            Activity activity,
            boolean shownInTab,
            Profile profile,
            OneshotSupplier<WindowAndroid> windowAndroidSupplier,
            ActivityResultTracker activityResultTracker,
            OneshotSupplier<SnackbarManager> snackbarManagerSupplier,
            OneshotSupplier<BottomSheetController> bottomSheetControllerSupplier,
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable SettingsSearchCoordinator> searchCoordinatorSupplier) {
        mActivity = activity;
        mShownInTab = shownInTab;
        mProfile = profile;
        mWindowAndroidSupplier = windowAndroidSupplier;
        mActivityResultTracker = activityResultTracker;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
        mBottomSheetControllerSupplier = bottomSheetControllerSupplier;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mSearchCoordinatorSupplier = searchCoordinatorSupplier;
    }

    @Override
    public void onFragmentAttached(
            FragmentManager fragmentManager, Fragment fragment, Context unusedContext) {
        attachDependencies(fragmentManager, fragment);
    }

    /**
     * Creates a provider for settings in a tab whose UI dependencies do not exist yet, e.g. for a
     * {@link SettingsHostFragment} the FragmentManager restores during an activity recreation,
     * before the activity has a WindowAndroid, SnackbarManager or BottomSheetController. Their
     * suppliers stay empty until {@link #populateFrom} resolves them. https://crbug.com/579078839
     */
    public static FragmentDependencyProvider createPending(
            Activity activity,
            Profile profile,
            ActivityResultTracker activityResultTracker,
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier) {
        OneshotSupplierImpl<WindowAndroid> windowAndroidSupplier = new OneshotSupplierImpl<>();
        OneshotSupplierImpl<SnackbarManager> snackbarManagerSupplier = new OneshotSupplierImpl<>();
        OneshotSupplierImpl<BottomSheetController> bottomSheetControllerSupplier =
                new OneshotSupplierImpl<>();
        FragmentDependencyProvider provider =
                new FragmentDependencyProvider(
                        activity,
                        /* shownInTab= */ true,
                        profile,
                        windowAndroidSupplier,
                        activityResultTracker,
                        snackbarManagerSupplier,
                        bottomSheetControllerSupplier,
                        modalDialogManagerSupplier,
                        SupplierUtils.ofNull());
        provider.mPendingWindowAndroidSupplier = windowAndroidSupplier;
        provider.mPendingSnackbarManagerSupplier = snackbarManagerSupplier;
        provider.mPendingBottomSheetControllerSupplier = bottomSheetControllerSupplier;
        provider.mHasPendingSearchCoordinatorSupplier = true;
        return provider;
    }

    /**
     * Resolves the suppliers of a provider made by {@link #createPending} from {@code source}, so
     * whatever a fragment captured from this provider early sees the source's values. Does nothing
     * once resolved, or on a provider constructed with real suppliers.
     */
    public void populateFrom(FragmentDependencyProvider source) {
        assert mActivity == source.mActivity;
        if (mPendingWindowAndroidSupplier != null) {
            forwardOneshot(source.mWindowAndroidSupplier, mPendingWindowAndroidSupplier);
            mPendingWindowAndroidSupplier = null;
        }
        if (mPendingSnackbarManagerSupplier != null) {
            forwardOneshot(source.mSnackbarManagerSupplier, mPendingSnackbarManagerSupplier);
            mPendingSnackbarManagerSupplier = null;
        }
        if (mPendingBottomSheetControllerSupplier != null) {
            forwardOneshot(
                    source.mBottomSheetControllerSupplier, mPendingBottomSheetControllerSupplier);
            mPendingBottomSheetControllerSupplier = null;
        }
        if (mHasPendingSearchCoordinatorSupplier) {
            mSearchCoordinatorSupplier = source.mSearchCoordinatorSupplier;
            mHasPendingSearchCoordinatorSupplier = false;
        }
    }

    /** Sets {@code target} from {@code source}, synchronously if {@code source} has a value. */
    private static <T> void forwardOneshot(
            OneshotSupplier<T> source, OneshotSupplierImpl<T> target) {
        T value = source.get();
        if (value != null) {
            target.set(value);
        } else {
            source.onAvailable(target::set);
        }
    }

    /** Attaches dependencies to a fragment. */
    public void attachDependencies(FragmentManager fragmentManager, Fragment fragment) {
        // Common dependencies attachments.
        if (fragment instanceof ProfileDependentSetting profileDependentSetting) {
            profileDependentSetting.setProfile(mProfile);
        }
        if (fragment instanceof FragmentSettingsNavigation fragmentSettingsNavigation) {
            SettingsHostFragment hostFragment = SettingsHostFragment.get(fragment);
            SettingsNavigation hostNavigation =
                    hostFragment != null ? hostFragment.getSettingsNavigation() : null;
            // The host only has a navigation under URL navigation in a tab. Everywhere else the
            // factory supplies the global instance, so a fragment is never left without one.
            SettingsNavigation settingsNavigation =
                    hostNavigation != null
                            ? hostNavigation
                            : SettingsNavigationFactory.createSettingsNavigation(mActivity);
            fragmentSettingsNavigation.setSettingsNavigation(settingsNavigation);
        }
        if (fragment instanceof CustomTabLauncher.CustomTabLauncherClient client) {
            client.setCustomTabLauncher(new CustomTabLauncherImpl());
        }

        if (!mShownInTab) {
            // SettingsInTab always keeps the main search bar visible, even when fragments are
            // searching.
            if (fragment instanceof SearchViewProvider f) {
                f.setSearchViewObserver(
                        (open) -> {
                            if (mSearchCoordinatorSupplier.get() != null) {
                                mSearchCoordinatorSupplier.get().showSearchBar(!open);
                            }
                        });
            }
        }

        // Settings screen specific attachments.
        if (fragment instanceof MainSettings mainSettings) {
            mainSettings.setDependencies(
                    mModalDialogManagerSupplier,
                    mWindowAndroidSupplier,
                    mActivityResultTracker,
                    mBottomSheetControllerSupplier,
                    mSnackbarManagerSupplier);
        }
        if (fragment instanceof BaseSiteSettingsFragment baseSiteSettingsFragment) {
            ChromeSiteSettingsDelegate delegate =
                    new ChromeSiteSettingsDelegate(mActivity, mProfile);
            delegate.setSnackbarManagerSupplier(mSnackbarManagerSupplier);
            baseSiteSettingsFragment.setSiteSettingsDelegate(delegate);
        }
        if (fragment instanceof SafetyCheckSettingsFragment safetyCheckSettingsFragment) {
            SafetyCheckCoordinator.create(
                    safetyCheckSettingsFragment,
                    new SafetyCheckUpdatesDelegateImpl(),
                    new SafetyCheckBridge(mProfile),
                    mModalDialogManagerSupplier,
                    SyncServiceFactory.getForProfile(mProfile),
                    new PasswordStoreBridge(mProfile),
                    PasswordManagerHelper.getForProfile(mProfile),
                    new CustomTabLauncherImpl());
        }
        if (fragment instanceof SearchEngineSettings settings) {
            settings.setDisableAutoSwitchRunnable(
                    () -> LocaleManager.getInstance().setSearchEngineAutoSwitch(false));
        }
        if (fragment instanceof ImageDescriptionsSettings imageFragment) {
            Bundle extras = imageFragment.getArguments();
            if (extras != null) {
                extras.putBoolean(
                        ImageDescriptionsSettings.IMAGE_DESCRIPTIONS,
                        ImageDescriptionsController.getInstance()
                                .imageDescriptionsEnabled(mProfile));
                extras.putBoolean(
                        ImageDescriptionsSettings.IMAGE_DESCRIPTIONS_DATA_POLICY,
                        ImageDescriptionsController.getInstance().onlyOnWifiEnabled(mProfile));
            }
            imageFragment.setDelegate(ImageDescriptionsController.getInstance().getDelegate());
        }
        if (fragment instanceof LanguageSettings languageSettings) {
            languageSettings.setRestartAction(() -> ApplicationLifetime.terminate(true));
        }
        if (fragment instanceof PrivacyGuideFragment pgFragment) {
            pgFragment.setBottomSheetControllerSupplier(mBottomSheetControllerSupplier);
        }
        if (fragment instanceof AccessibilitySettings accessibilitySettings) {
            accessibilitySettings.setDelegate(
                    new ChromeAccessibilitySettingsDelegate(mActivity, mProfile));
        }
        if (fragment instanceof AutofillOptionsFragment autofillOptionsFragment) {
            AutofillOptionsCoordinator.createFor(
                    autofillOptionsFragment,
                    mModalDialogManagerSupplier,
                    () -> ApplicationLifetime.terminate(true));
        }
        if (fragment instanceof AutofillPersonalContextFragment autofillPersonalContextFragment) {
            AutofillPersonalContextCoordinator.createFor(
                    autofillPersonalContextFragment, mActivity, mProfile);
        }
        if (fragment instanceof AutofillCreditCardEditor autofillCreditCardEditor) {
            autofillCreditCardEditor.setModalDialogManagerSupplier(mModalDialogManagerSupplier);
        }
        if (fragment instanceof AutofillLocalIbanEditor autofillLocalIbanEditor) {
            autofillLocalIbanEditor.setModalDialogManagerSupplier(mModalDialogManagerSupplier);
        }
        if (fragment instanceof SafetyHubFragment safetyHubFragment) {
            safetyHubFragment.setDelegate(
                    new SafetyHubModuleDelegateImpl(
                            mWindowAndroidSupplier,
                            mActivity,
                            mActivityResultTracker,
                            DeviceLockActivityLauncherImpl.get(),
                            mProfile,
                            mSnackbarManagerSupplier,
                            mBottomSheetControllerSupplier,
                            mModalDialogManagerSupplier,
                            SigninAndHistorySyncActivityLauncherImpl.get(),
                            new CustomTabLauncherImpl()));
        }
        if (fragment instanceof AccountManagementFragment accountManagementFragment) {
            accountManagementFragment.setSnackbarManagerSupplier(mSnackbarManagerSupplier);
        }
        if (fragment instanceof GoogleServicesSettings googleServicesSettings) {
            googleServicesSettings.setSnackbarManagerSupplier(mSnackbarManagerSupplier);
        }
        if (fragment instanceof ManageSyncSettings manageSyncSettings) {
            manageSyncSettings.setSnackbarManagerSupplier(mSnackbarManagerSupplier);
        }
        if (fragment instanceof SafetyHubBaseFragment safetyHubBaseFragment) {
            safetyHubBaseFragment.setSnackbarManagerSupplier(mSnackbarManagerSupplier);
        }
        if (fragment instanceof AutofillAndPasswordsFragment autofillAndPasswordsFragment) {
            autofillAndPasswordsFragment.setDependencies(
                    mModalDialogManagerSupplier,
                    mWindowAndroidSupplier,
                    mActivityResultTracker,
                    mBottomSheetControllerSupplier,
                    mSnackbarManagerSupplier);
        }
    }

    public @Nullable SettingsSearchCoordinator getSearchCoordinatorForTesting() {
        return mSearchCoordinatorSupplier.get();
    }
}
