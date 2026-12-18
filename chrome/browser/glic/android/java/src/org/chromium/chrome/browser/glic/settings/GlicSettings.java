// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.settings;

import static org.chromium.build.NullUtil.assertNonNull;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.method.LinkMovementMethod;
import android.text.style.ForegroundColorSpan;
import android.view.View;
import android.widget.TextView;

import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;
import androidx.preference.Preference;
import androidx.preference.Preference.OnPreferenceChangeListener;
import androidx.preference.PreferenceGroup.PreferencePositionCallback;
import androidx.preference.TwoStatePreference;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.GlicPrefNames;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.chrome.browser.settings.search.SettingsIndexDataHolder;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.toolbar.adaptive.settings.AdaptiveToolbarSettingsFragment;
import org.chromium.chrome.browser.ui.bottombar.BottomBarActionEligibility;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.components.browser_ui.settings.ChromeExpandableSwitchPreference;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.SettingsFragment;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.browser_ui.widget.containment.ContainerStyle;
import org.chromium.components.browser_ui.widget.containment.ContainmentItemDecoration;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightParams;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter.HighlightShape;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.util.AttrUtils;

/** Fragment for Glic configurations in Chrome. */
@NullMarked
public class GlicSettings extends ChromeBaseSettingsFragment {
    @VisibleForTesting static final String PREFERENCE_BUTTON = "glic_button";
    @VisibleForTesting static final String PREFERENCE_BUTTON_TOGGLE = "glic_button_toggle";

    @VisibleForTesting
    static final String PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE = "glic_bottom_bar_button_toggle";

    @VisibleForTesting static final String PERMISSION_LOCATION = "permissions_location";
    @VisibleForTesting static final String PERMISSION_MICROPHONE = "permissions_microphone";
    @VisibleForTesting static final String PERMISSION_CAMERA = "permissions_camera";
    private static final String PERMISSION_DEFAULT_TAB_ACCESS =
            "glic_permissions_default_tab_access";
    private static final String PERMISSION_AUTO_BROWSE = "glic_permissions_auto_browse";
    private static final String PERMISSION_SPARK_AUTO_BROWSE = "glic_permissions_spark_auto_browse";
    private static final String PERMISSION_ACTOR_LOGIN = "glic_actor_login_permissions";

    // TODO(b/498717684): Replace answer number urls with a p= identifier instead.
    private static final String LEARN_MORE_AI_URL = "https://support.google.com/a/answer/15706919";
    private static final String LEARN_MORE_MANAGED_AI_URL =
            "https://support.google.com/chrome/a/answer/14443058";
    private static final String AUTO_BROWSE_LEARN_MORE_URL =
            "https://support.google.com/gemini/answer/16821166";
    private static final String AUTO_BROWSE_CONSIDER_SAFELY_URL =
            "https://policies.google.com/terms/generative-ai/use-policy";
    private static final String AUTO_BROWSE_CONSIDER_UNEXPECTED_RESULTS_URL =
            "https://support.google.com/gemini/answer/16821166";
    private static final String SPARK_AUTO_BROWSE_LEARN_MORE_URL =
            "https://support.google.com/gemini/answer/17094507#spark_gic";
    private static final String SPARK_AUTO_BROWSE_REVIEW_RISKS_URL =
            "https://support.google.com/gemini/answer/17094507#spark_safety";
    private static final String ACTIVITY_URL =
            "https://myactivity.google.com/product/gemini?utm_source=gemini";
    private static final String EXTENSIONS_URL = "https://gemini.google.com/apps";

    public static final String PREF_KEY_GLIC_PERMISSIONS_ACTIVITY = "glic_permissions_activity";
    public static final String PREF_KEY_GLIC_EXTENSIONS = "glic_extensions";

    @VisibleForTesting static final String PREF_LAUNCHER_ENABLED = "glic_launcher_enabled";
    // TODO(b/531824318): Make the shortcut customizable.
    @VisibleForTesting static final String PREF_LAUNCHER_HOTKEY = "glic_launcher_hotkey";
    @VisibleForTesting static final String PREF_NAVIGATION_SHORTCUT = "glic_navigation_shortcut";

    // Request codes for runtime permissions requested from this fragment.
    @VisibleForTesting static final int LOCATION_PERMISSION_REQUEST_CODE = 1;
    @VisibleForTesting static final int MICROPHONE_PERMISSION_REQUEST_CODE = 2;

    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;
    private @Nullable ChromeSwitchPreference mLauncherEnabledPref;
    private @Nullable Preference mLauncherHotkeyPref;
    private @Nullable Preference mNavigationShortcutPref;
    private GlicKeyedService.@Nullable UserEnabledActuationOnWebObserver
            mUserEnabledActuationOnWebObserver;
    private GlicKeyedService.@Nullable ExperimentalTriggeringObserver
            mExperimentalTriggeringObserver;

    @Override
    public void onViewCreated(View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        String highlightField =
                getArguments() != null
                        ? getArguments().getString(GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD)
                        : null;
        String highlightPrefKey = null;
        if (GlicNavigationUtils.FIELD_LOCATION_PERMISSION.equals(highlightField)) {
            highlightPrefKey = PERMISSION_LOCATION;
        } else if (GlicNavigationUtils.FIELD_MICROPHONE_PERMISSION.equals(highlightField)) {
            highlightPrefKey = PERMISSION_MICROPHONE;
        } else if (GlicNavigationUtils.FIELD_CAMERA_PERMISSION.equals(highlightField)) {
            highlightPrefKey = PERMISSION_CAMERA;
        }
        if (highlightPrefKey == null) return;

        final String prefKey = highlightPrefKey;
        view.post(
                () -> {
                    if (!isAdded() || getView() == null) return;
                    scrollAndHighlightPreference(prefKey);
                });
    }

    private void scrollAndHighlightPreference(String key) {
        RecyclerView listView = getListView();
        if (listView == null) return;
        if (!(listView.getAdapter() instanceof PreferencePositionCallback callback)) return;
        int position = callback.getPreferenceAdapterPosition(key);
        if (position == RecyclerView.NO_POSITION) return;
        scrollToPreference(key);
        listView.post(
                () -> {
                    if (!isAdded() || getView() == null) return;
                    highlightPreferenceAtPosition(listView, position);
                });
    }

    private void highlightPreferenceAtPosition(RecyclerView listView, int position) {
        RecyclerView.ViewHolder viewHolder = listView.findViewHolderForAdapterPosition(position);
        if (viewHolder == null) return;
        View prefView = viewHolder.itemView;
        HighlightParams params = new HighlightParams(HighlightShape.RECTANGLE);
        params.setNumPulses(1);
        // Copy rounded corners from ContainmentItemDecoration if present.
        for (int i = 0; i < listView.getItemDecorationCount(); i++) {
            if (listView.getItemDecorationAt(i)
                    instanceof ContainmentItemDecoration containmentDec) {
                ContainerStyle style = containmentDec.getContainerStyle(position);
                if (style != null) {
                    params.setTopCornerRadius((int) style.getTopRadius());
                    params.setBottomCornerRadius((int) style.getBottomRadius());
                }
                break;
            }
        }
        ViewHighlighter.turnOnHighlight(prefView, params);
    }

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        SettingsUtils.addPreferencesFromResource(this, R.xml.glic_settings);
        mPageTitle.set(getString(R.string.glic_setting_label));

        CustomTabLauncher customTabLauncher = getCustomTabLauncher();

        PrefService prefService = UserPrefs.get(getProfile());
        mPrefChangeRegistrar = prefService.createPrefChangeRegistrar();

        GlicKeyedService glicService = GlicKeyedServiceFactory.getForProfile(getProfile());

        // Links to Adaptive Toolbar settings for Phone.
        Preference buttonPref = assertNonNull(findPreference(PREFERENCE_BUTTON));
        // Toggle for LFF.
        ChromeSwitchPreference buttonTogglePref =
                assertNonNull(findPreference(PREFERENCE_BUTTON_TOGGLE));

        // Toggle for Android Bottom Bar GLIC button.
        ChromeSwitchPreference bottomBarButtonTogglePref =
                assertNonNull(findPreference(PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE));

        Context context = getContext();

        boolean isBottomBarEnabled = BottomBarConfigUtils.isBottomBarEnabled(context, getProfile());
        // TODO(crbug.com/503082430): Change to tab strip visibility check once toolbar Glic
        // supported on LFF
        boolean isSidePanelFormFactor = GlicUtils.isSidePanelFormFactor(context);
        if (shouldShowGeminiShortcutPreference(context, getProfile())) {
            buttonTogglePref.setVisible(false);
            bottomBarButtonTogglePref.setVisible(false);
            updateGeminiShortcutPreference(buttonPref);
            // TODO(crbug.com/582747594): Remove this path once move_toolbar_settings_to_appearance
            // launches; AppearanceSettingsFragment owns the bottom bar Gemini switch then.
        } else if (isBottomBarEnabled) {
            updateBottomBarButtonPreference(
                    bottomBarButtonTogglePref,
                    buttonTogglePref,
                    buttonPref,
                    /* attachListener= */ true);
        } else if (isSidePanelFormFactor) {
            buttonPref.setVisible(false); // Hide the phone UI.
            bottomBarButtonTogglePref.setVisible(false);
            buttonTogglePref.setVisible(true);
            boolean isPinned = GlicUtils.isButtonPinnedToTabStrip(getProfile());
            buttonTogglePref.setChecked(isPinned);
            buttonTogglePref.setOnPreferenceChangeListener(
                    (preference, newValue) -> {
                        boolean enabled = (boolean) newValue;
                        if (enabled) {
                            RecordUserAction.record("Glic.Settings.TabstripButton.Enabled");
                        } else {
                            RecordUserAction.record("Glic.Settings.TabstripButton.Disabled");
                        }
                        GlicUtils.setButtonPinnedToTabStrip(getProfile(), enabled);
                        return true;
                    });

            if (mPrefChangeRegistrar != null) {
                mPrefChangeRegistrar.addObserver(
                        GlicPrefNames.GLIC_PINNED_TO_TABSTRIP,
                        () -> {
                            boolean newValue = GlicUtils.isButtonPinnedToTabStrip(getProfile());
                            if (buttonTogglePref.isChecked() != newValue) {
                                buttonTogglePref.setChecked(newValue);
                            }
                        });
            }
        } else {
            buttonTogglePref.setVisible(false); // Hide the toggle.
            bottomBarButtonTogglePref.setVisible(false);
            buttonPref.setVisible(true);
            updateButtonPreference(buttonPref);
        }

        mLauncherEnabledPref = findPreference(PREF_LAUNCHER_ENABLED);
        mLauncherHotkeyPref = findPreference(PREF_LAUNCHER_HOTKEY);
        mNavigationShortcutPref = findPreference(PREF_NAVIGATION_SHORTCUT);

        if (KeyboardUtils.isHardKeyboardConnected(context)) {
            PrefService localPrefs = LocalStatePrefs.get();
            // TODO(b/531824318): Remove after 2027-11 once users have migrated from
            // GLIC_LAUNCHER_ENABLED.
            if (localPrefs.hasPrefPath(GlicPrefNames.GLIC_LAUNCHER_ENABLED)) {
                if (!localPrefs.getBoolean(GlicPrefNames.GLIC_LAUNCHER_ENABLED)) {
                    localPrefs.setString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY, "");
                }
                localPrefs.clearPref(GlicPrefNames.GLIC_LAUNCHER_ENABLED);
            }
            boolean enabled =
                    !localPrefs.hasPrefPath(GlicPrefNames.GLIC_LAUNCHER_HOTKEY)
                            || !localPrefs.getString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY).isEmpty();
            if (mLauncherEnabledPref != null) {
                mLauncherEnabledPref.setChecked(enabled);
                mLauncherEnabledPref.setOnPreferenceChangeListener(
                        (preference, newValue) -> {
                            boolean boolValue = (boolean) newValue;
                            if (boolValue) {
                                localPrefs.clearPref(GlicPrefNames.GLIC_LAUNCHER_HOTKEY);
                            } else {
                                localPrefs.setString(GlicPrefNames.GLIC_LAUNCHER_HOTKEY, "");
                            }
                            updateHotkeyVisibility(boolValue);
                            return true;
                        });
            }
            updateHotkeyVisibility(enabled);
        } else {
            if (mLauncherEnabledPref != null) mLauncherEnabledPref.setVisible(false);
            updateHotkeyVisibility(false);
        }

        ChromeSwitchPreference locationPref =
                setupSwitchPreference(
                        PERMISSION_LOCATION,
                        GlicPrefNames.GLIC_GEOLOCATION_ENABLED,
                        (preference, newValue) -> {
                            boolean enabled = (boolean) newValue;
                            if (enabled) {
                                ensureFineLocationPermissionGranted();
                            }
                            return true;
                        });

        if (locationPref.isChecked()) {
            ensureFineLocationPermissionGranted();
        }

        if (GlicEnabling.isVoiceEnabled()) {
            ChromeSwitchPreference microphonePref =
                    setupSwitchPreference(
                            PERMISSION_MICROPHONE,
                            GlicPrefNames.GLIC_MICROPHONE_ENABLED,
                            (preference, newValue) -> {
                                boolean enabled = (boolean) newValue;
                                if (enabled) {
                                    RecordUserAction.record("Glic.Settings.Microphone.Enabled");
                                    ensureRecordAudioPermissionGranted();
                                } else {
                                    RecordUserAction.record("Glic.Settings.Microphone.Disabled");
                                }
                                return true;
                            });

            if (microphonePref.isChecked()) {
                ensureRecordAudioPermissionGranted();
            }
        } else {
            // Skip setup entirely rather than only hiding the preference: the setup path
            // requests the RECORD_AUDIO permission when the pref is already enabled, which
            // would prompt the user for a toggle they can no longer see.
            Preference microphonePref = findPreference(PERMISSION_MICROPHONE);
            if (microphonePref != null) {
                microphonePref.setVisible(false);
            }
        }

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.GLIC_CAMERA_SETTING)) {
            setupSwitchPreference(
                    PERMISSION_CAMERA,
                    GlicPrefNames.GLIC_CAMERA_ENABLED,
                    (preference, newValue) -> {
                        if ((boolean) newValue) {
                            RecordUserAction.record("Glic.Settings.Camera.Enabled");
                            // Gemini's camera dialog is shown again if Camera is turned off
                            // later, even if the user tapped "Don't allow" in it before.
                            UserPrefs.get(getProfile())
                                    .clearPref(
                                            GlicPrefNames.GLIC_CAMERA_PERMISSION_DIALOG_DECLINED);
                        } else {
                            RecordUserAction.record("Glic.Settings.Camera.Disabled");
                        }
                        return true;
                    });
        } else {
            Preference cameraPref = findPreference(PERMISSION_CAMERA);
            if (cameraPref != null) {
                cameraPref.setVisible(false);
            }
        }

        ChromeExpandableSwitchPreference tabAccessPref =
                setupSwitchPreference(
                        PERMISSION_DEFAULT_TAB_ACCESS,
                        GlicPrefNames.GLIC_DEFAULT_TAB_CONTEXT_ENABLED,
                        /* extraListener= */ null);
        String summary =
                getString(
                        R.string
                                .settings_glic_permissions_default_tab_access_toggle_sublabel_data_protected);
        tabAccessPref.setSummary(
                SpanApplier.applySpans(
                        summary, getLearnMoreSpanInfo(LEARN_MORE_AI_URL, tabAccessPref)));

        ChromeExpandableSwitchPreference autoBrowsePref =
                assertNonNull(findPreference(PERMISSION_AUTO_BROWSE));
        if (!GlicEnabling.shouldShowWebActuationToggle(getProfile())) {
            autoBrowsePref.setVisible(false);
        } else if (glicService != null) {
            setupServiceBackedSwitch(
                    autoBrowsePref,
                    glicService.getUserEnabledActuationOnWeb(),
                    glicService::setUserEnabledActuationOnWeb);
            mUserEnabledActuationOnWebObserver =
                    enabled -> {
                        if (autoBrowsePref.isChecked() != enabled) {
                            autoBrowsePref.setChecked(enabled);
                        }
                    };
            glicService.addUserEnabledActuationOnWebObserver(mUserEnabledActuationOnWebObserver);
        }

        String autoBrowseSummary =
                getString(R.string.settings_glic_permissions_chrome_web_actuation_toggle_sublabel);
        autoBrowsePref.setSummary(
                SpanApplier.applySpans(
                        autoBrowseSummary,
                        getLearnMoreSpanInfo(AUTO_BROWSE_LEARN_MORE_URL, autoBrowsePref)));
        autoBrowsePref.setOnBindExpandedAreaListener(this::setupAutoBrowseExpandedArea);

        // "Let Gemini Spark browse on this device" (experimental triggering).
        // Gated on the kGlicExperimentalTriggering flag. See b/551033026.
        ChromeExpandableSwitchPreference sparkAutoBrowsePref =
                assertNonNull(findPreference(PERMISSION_SPARK_AUTO_BROWSE));
        if (!GlicEnabling.shouldShowExperimentalTriggeringToggle(getProfile())) {
            sparkAutoBrowsePref.setVisible(false);
        } else if (glicService != null) {
            setupServiceBackedSwitch(
                    sparkAutoBrowsePref,
                    glicService.getExperimentalTriggeringEnabled(),
                    boolValue -> glicService.setExperimentalTriggeringEnabled(boolValue));
            mExperimentalTriggeringObserver =
                    enabled -> {
                        if (sparkAutoBrowsePref.isChecked() != enabled) {
                            sparkAutoBrowsePref.setChecked(enabled);
                        }
                    };
            glicService.addExperimentalTriggeringObserver(mExperimentalTriggeringObserver);

            String sparkSummary =
                    getString(R.string.settings_glic_experimental_triggering_sub_label);
            sparkAutoBrowsePref.setSummary(
                    SpanApplier.applySpans(
                            sparkSummary,
                            getLearnMoreSpanInfo(
                                    SPARK_AUTO_BROWSE_LEARN_MORE_URL, sparkAutoBrowsePref)));
            sparkAutoBrowsePref.setOnBindExpandedAreaListener(
                    this::setupSparkAutoBrowseExpandedArea);
        }

        Preference actorLoginPref = findPreference(PERMISSION_ACTOR_LOGIN);
        if (actorLoginPref != null) {
            actorLoginPref.setVisible(
                    ChromeFeatureList.isEnabled(ChromeFeatureList.ACTOR_LOGIN_PERMISSIONS_UI));
        }

        Preference permissionActivityPref =
                assertNonNull(findPreference(PREF_KEY_GLIC_PERMISSIONS_ACTIVITY));
        permissionActivityPref.setOnPreferenceClickListener(
                preference -> {
                    customTabLauncher.openUrlInCct(getActivity(), ACTIVITY_URL);
                    return true;
                });

        Preference permissionConnectedAppsPref = findPreference(PREF_KEY_GLIC_EXTENSIONS);
        if (permissionConnectedAppsPref != null) {
            permissionConnectedAppsPref.setOnPreferenceClickListener(
                    preference -> {
                        customTabLauncher.openUrlInCct(getActivity(), EXTENSIONS_URL);
                        return true;
                    });
        }

        GlicExtraInfoPreference aiInfoPref = findPreference("glic_custom_box_preference");
        if (aiInfoPref != null) {
            if (GlicEnabling.isProfileManaged(getProfile())) {
                aiInfoPref.setLayoutResource(R.layout.glic_settings_extra_info_enterprise);
                aiInfoPref.setTextResId(
                        R.string.glic_managed_by_organization, /* applySpan= */ false);
                aiInfoPref.setOrder(999);
                aiInfoPref.setOnLearnMoreClicked(
                        () ->
                                customTabLauncher.openUrlInCct(
                                        getActivity(), LEARN_MORE_MANAGED_AI_URL));
            } else {
                aiInfoPref.setLayoutResource(R.layout.glic_settings_extra_info);
                aiInfoPref.setOnLearnMoreClicked(
                        () -> customTabLauncher.openUrlInCct(getActivity(), LEARN_MORE_AI_URL));
            }
        }

        if (GlicEnabling.isDisabledByPolicy(getProfile())) {
            String[] prefsToDisable = {
                PREFERENCE_BUTTON,
                PREFERENCE_BUTTON_TOGGLE,
                PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE,
                PERMISSION_LOCATION,
                PERMISSION_MICROPHONE,
                PERMISSION_CAMERA,
                PREF_KEY_GLIC_PERMISSIONS_ACTIVITY,
                PREF_KEY_GLIC_EXTENSIONS,
                PREF_LAUNCHER_ENABLED,
                PREF_LAUNCHER_HOTKEY,
                PREF_NAVIGATION_SHORTCUT
            };
            for (String key : prefsToDisable) {
                Preference pref = findPreference(key);
                if (pref != null) {
                    pref.setEnabled(false);
                    if (pref instanceof TwoStatePreference twoStatePref) {
                        twoStatePref.setChecked(false);
                    }
                }
            }

            if (tabAccessPref != null) {
                setupDisabledPreference(
                        tabAccessPref,
                        R.string
                                .settings_glic_permissions_default_tab_access_toggle_sublabel_data_protected,
                        LEARN_MORE_AI_URL);
            }

            if (autoBrowsePref != null) {
                setupDisabledPreference(
                        autoBrowsePref,
                        R.string.settings_glic_permissions_chrome_web_actuation_toggle_sublabel,
                        AUTO_BROWSE_LEARN_MORE_URL);
            }

            if (sparkAutoBrowsePref != null) {
                setupDisabledPreference(
                        sparkAutoBrowsePref,
                        R.string.settings_glic_experimental_triggering_sub_label,
                        SPARK_AUTO_BROWSE_LEARN_MORE_URL);
            }
        }
    }

    @Override
    public void onResume() {
        super.onResume();
        ChromeSwitchPreference bottomBarButtonTogglePref =
                findPreference(PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
        ChromeSwitchPreference buttonTogglePref = findPreference(PREFERENCE_BUTTON_TOGGLE);
        Preference buttonPref = findPreference(PREFERENCE_BUTTON);

        Context context = getContext();
        if (shouldShowGeminiShortcutPreference(context, getProfile())) {
            // The bottom bar and toolbar shortcut can change on other settings pages.
            if (buttonPref != null) updateGeminiShortcutPreference(buttonPref);
        } else if (BottomBarConfigUtils.isBottomBarEnabled(context, getProfile())) {
            // Refresh preference UI state. Listener was already attached in onCreatePreferences.
            updateBottomBarButtonPreference(
                    bottomBarButtonTogglePref,
                    buttonTogglePref,
                    buttonPref,
                    /* attachListener= */ false);

            // TODO(crbug.com/503082430): Change to tab strip visibility check once toolbar Glic
            // supported on LFF
        } else if (GlicUtils.isSidePanelFormFactor(context)) {
            if (bottomBarButtonTogglePref != null) bottomBarButtonTogglePref.setVisible(false);
            if (buttonTogglePref != null) {
                boolean isPinned = GlicUtils.isButtonPinnedToTabStrip(getProfile());
                buttonTogglePref.setChecked(isPinned);
            }
        } else {
            if (bottomBarButtonTogglePref != null) bottomBarButtonTogglePref.setVisible(false);
            if (buttonTogglePref != null) buttonTogglePref.setVisible(false);

            if (buttonPref != null) {
                updateButtonPreference(buttonPref);
            }
        }
    }

    private void updateBottomBarButtonPreference(
            @Nullable ChromeSwitchPreference bottomBarButtonTogglePref,
            @Nullable ChromeSwitchPreference buttonTogglePref,
            @Nullable Preference buttonPref,
            boolean attachListener) {
        if (buttonPref != null) buttonPref.setVisible(false);
        if (buttonTogglePref != null) buttonTogglePref.setVisible(false);

        if (bottomBarButtonTogglePref != null) {
            boolean shouldShowToggle =
                    BottomBarActionEligibility.shouldShowBottomBarGlicSetting(getProfile());
            bottomBarButtonTogglePref.setVisible(shouldShowToggle);
            if (shouldShowToggle) {
                if (GlicEnabling.isDisabledByPolicy(getProfile())) {
                    bottomBarButtonTogglePref.setChecked(false);
                    bottomBarButtonTogglePref.setEnabled(false);
                } else {
                    bottomBarButtonTogglePref.setEnabled(true);
                    bottomBarButtonTogglePref.setChecked(
                            BottomBarConfigUtils.isGlicButtonEnabled(getProfile()));
                }
                if (attachListener) {
                    bottomBarButtonTogglePref.setOnPreferenceChangeListener(
                            (preference, newValue) -> {
                                boolean enabled = (boolean) newValue;
                                BottomBarConfigUtils.setGlicButtonEnabled(getProfile(), enabled);
                                if (enabled) {
                                    RecordUserAction.record(
                                            "Glic.Settings.BottomBarGlicButton.Enabled");
                                } else {
                                    RecordUserAction.record(
                                            "Glic.Settings.BottomBarGlicButton.Disabled");
                                }
                                return true;
                            });
                }
            }
        }
    }

    private void updateButtonPreference(Preference preference) {
        int currentSetting = AdaptiveToolbarPrefs.getCustomizationSetting(getProfile());
        int titleId;
        int summaryId;
        if (currentSetting == AdaptiveToolbarButtonVariant.GLIC) {
            titleId = R.string.glic_button_entrypoint_pinned_label;
            summaryId = R.string.glic_button_entrypoint_label;
        } else {
            titleId = R.string.glic_pin;
            summaryId = R.string.settings_glic_button_toggle_sublabel;
        }
        preference.setTitle(titleId);
        preference.setSummary(summaryId);
        updateButtonSearchIndexEntry(titleId, summaryId);
    }

    private void updateGeminiShortcutPreference(Preference preference) {
        Context context = getContext();
        boolean isBottomBarEnabled = BottomBarConfigUtils.isBottomBarEnabled(context, getProfile());
        if (isBottomBarEnabled
                && !BottomBarActionEligibility.shouldShowBottomBarGlicSetting(getProfile())) {
            preference.setVisible(false);
            return;
        }

        int summaryId = getGeminiShortcutSummaryRes(context, getProfile());
        preference.setVisible(true);
        preference.setTitle(R.string.settings_show_gemini_shortcut_title);
        preference.setSummary(summaryId);
        if (isBottomBarEnabled) {
            preference.setFragment(null);
            preference.setOnPreferenceClickListener(
                    pref -> {
                        SettingsNavigationFactory.createSettingsNavigation()
                                .startSettings(
                                        getContext(),
                                        SettingsNavigation.SettingsFragment.APPEARANCE,
                                        /* addToBackStack= */ true);
                        return true;
                    });
        } else {
            preference.setFragment(AdaptiveToolbarSettingsFragment.class.getName());
            preference.setOnPreferenceClickListener(null);
        }
        updateButtonSearchIndexEntry(R.string.settings_show_gemini_shortcut_title, summaryId);
    }

    private void updateButtonSearchIndexEntry(@StringRes int titleId, @StringRes int summaryId) {
        var indexData = SettingsIndexDataHolder.getForProfile(getProfile());
        String className = GlicSettings.class.getName();
        if (indexData.getEntryForKey(className, PREFERENCE_BUTTON) != null) {
            indexData.updateEntryForKey(className, PREFERENCE_BUTTON, titleId);
            indexData.updateEntrySummaryForKey(className, PREFERENCE_BUTTON, summaryId);
            indexData.setRefreshResult(true);
        }
    }

    /**
     * Returns whether the Gemini toolbar button row should summarize where the Gemini shortcut is
     * shown and link to the page that controls it, instead of hosting the bottom bar toggle.
     */
    private static boolean shouldShowGeminiShortcutPreference(Context context, Profile profile) {
        if (!BottomBarConfigUtils.shouldMoveToolbarSettingsToAppearance(context)) return false;
        return BottomBarConfigUtils.isBottomBarEnabled(context, profile)
                || !GlicUtils.isSidePanelFormFactor(context);
    }

    /** Returns the summary describing where the Gemini shortcut is shown, if anywhere. */
    private static @StringRes int getGeminiShortcutSummaryRes(Context context, Profile profile) {
        if (GlicEnabling.isDisabledByPolicy(profile)) return R.string.text_off;
        if (BottomBarConfigUtils.isBottomBarEnabled(context, profile)) {
            return BottomBarConfigUtils.isGlicButtonEnabled(profile)
                    ? R.string.settings_show_gemini_shortcut_in_toolbar
                    : R.string.text_off;
        }
        return AdaptiveToolbarPrefs.isCustomizationPreferenceEnabled(profile)
                        && AdaptiveToolbarPrefs.getCustomizationSetting(profile)
                                == AdaptiveToolbarButtonVariant.GLIC
                ? R.string.settings_show_gemini_shortcut_in_address_bar
                : R.string.text_off;
    }

    @Override
    public void onDestroy() {
        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.removeObserver(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP);
            mPrefChangeRegistrar.removeObserver(GlicPrefNames.GLIC_GEOLOCATION_ENABLED);
            mPrefChangeRegistrar.removeObserver(GlicPrefNames.GLIC_MICROPHONE_ENABLED);
            mPrefChangeRegistrar.removeObserver(GlicPrefNames.GLIC_CAMERA_ENABLED);
            mPrefChangeRegistrar.removeObserver(GlicPrefNames.GLIC_DEFAULT_TAB_CONTEXT_ENABLED);
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }

        if (mUserEnabledActuationOnWebObserver != null) {
            GlicKeyedService glicService = GlicKeyedServiceFactory.getForProfile(getProfile());
            if (glicService != null) {
                glicService.removeUserEnabledActuationOnWebObserver(
                        mUserEnabledActuationOnWebObserver);
            }
            mUserEnabledActuationOnWebObserver = null;
        }

        if (mExperimentalTriggeringObserver != null) {
            GlicKeyedService glicService = GlicKeyedServiceFactory.getForProfile(getProfile());
            if (glicService != null) {
                glicService.removeExperimentalTriggeringObserver(mExperimentalTriggeringObserver);
            }
            mExperimentalTriggeringObserver = null;
        }
        super.onDestroy();
    }

    private void ensureFineLocationPermissionGranted() {
        if (ContextCompat.checkSelfPermission(
                        getContext(), Manifest.permission.ACCESS_FINE_LOCATION)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(
                    new String[] {Manifest.permission.ACCESS_FINE_LOCATION},
                    LOCATION_PERMISSION_REQUEST_CODE);
        }
    }

    private void ensureRecordAudioPermissionGranted() {
        if (ContextCompat.checkSelfPermission(getContext(), Manifest.permission.RECORD_AUDIO)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(
                    new String[] {Manifest.permission.RECORD_AUDIO},
                    MICROPHONE_PERMISSION_REQUEST_CODE);
        }
    }

    /**
     * Sets up a switch preference by syncing its state between the UI and the Profile PrefService.
     *
     * <p>This helper:
     *
     * <ol>
     *   <li>Finds the preference in the hierarchy.
     *   <li>Initializes its state from the Profile preference (native).
     *   <li>Updates the Profile preference when the UI value changes.
     *   <li>Listens for changes in the Profile preference (e.g. from the Glic web client) to update
     *       the UI.
     * </ol>
     *
     * @param preferenceKey The key used to find the preference in the XML layout.
     * @param profilePreferenceKey The key for the native Profile PrefService.
     * @param extraListener Optional extra listener to handle preference changes.
     * @return The configured preference.
     */
    private <T extends ChromeSwitchPreference> T setupSwitchPreference(
            String preferenceKey,
            String profilePreferenceKey,
            @Nullable OnPreferenceChangeListener extraListener) {
        T preference = assertNonNull(findPreference(preferenceKey));
        PrefService prefService = UserPrefs.get(getProfile());
        boolean value = prefService.getBoolean(profilePreferenceKey);

        preference.setChecked(value);
        preference.setOnPreferenceChangeListener(
                (pref, newValue) -> {
                    boolean boolValue = (boolean) newValue;
                    prefService.setBoolean(profilePreferenceKey, boolValue);
                    if (extraListener != null) {
                        return extraListener.onPreferenceChange(pref, newValue);
                    }
                    return true;
                });

        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.addObserver(
                    profilePreferenceKey,
                    () -> {
                        boolean newValue = prefService.getBoolean(profilePreferenceKey);
                        if (preference.isChecked() != newValue) {
                            preference.setChecked(newValue);
                        }
                    });
        }
        return preference;
    }

    @Override
    public void onRequestPermissionsResult(
            int requestCode, String[] permissions, int[] grantResults) {
        String preferenceKey;
        String profilePreferenceKey;
        if (requestCode == LOCATION_PERMISSION_REQUEST_CODE) {
            preferenceKey = PERMISSION_LOCATION;
            profilePreferenceKey = GlicPrefNames.GLIC_GEOLOCATION_ENABLED;
        } else if (requestCode == MICROPHONE_PERMISSION_REQUEST_CODE) {
            preferenceKey = PERMISSION_MICROPHONE;
            profilePreferenceKey = GlicPrefNames.GLIC_MICROPHONE_ENABLED;
        } else {
            return;
        }
        boolean granted =
                grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED;
        if (granted) return;

        ChromeSwitchPreference preference = findPreference(preferenceKey);
        if (preference != null) {
            preference.setChecked(false);
        }
        UserPrefs.get(getProfile()).setBoolean(profilePreferenceKey, false);
    }

    private void setupDisabledPreference(
            ChromeExpandableSwitchPreference pref, int summaryResId, String url) {
        pref.setChecked(false);
        pref.setEnabled(false);
        pref.setSelectable(false);
        pref.setExpanded(true);

        String summary = getString(summaryResId);
        SpannableString spannable =
                SpanApplier.applySpans(summary, getLearnMoreSpanInfo(url, pref));
        spannable.setSpan(
                new ForegroundColorSpan(pref.getDisabledColor()),
                0,
                spannable.length(),
                Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        pref.setSummary(spannable);
    }

    @SuppressWarnings("checkstyle:SetTextColorAndSetTextSizeCheck")
    private void setupAutoBrowseExpandedArea(View expandedArea) {
        TextView consider2 =
                expandedArea.findViewById(
                        R.id.glic_auto_browse_consider_user_responsibility_description);
        if (consider2 != null && consider2.getMovementMethod() == null) {
            ChromeExpandableSwitchPreference autoBrowsePref =
                    assertNonNull(findPreference(PERMISSION_AUTO_BROWSE));
            int stringId =
                    GlicEnabling.shouldUseWebActuationDisclosureCountryVariant()
                            ? R.string
                                    .settings_glic_permissions_web_actuation_toggle_consider_2_country_variant
                            : R.string.settings_glic_permissions_web_actuation_toggle_consider_2;
            String text = getString(stringId);
            consider2.setText(
                    SpanApplier.applySpans(
                            text,
                            createLinkSpanInfo(
                                    "$1", AUTO_BROWSE_CONSIDER_SAFELY_URL, autoBrowsePref),
                            createLinkSpanInfo(
                                    "$2",
                                    AUTO_BROWSE_CONSIDER_UNEXPECTED_RESULTS_URL,
                                    autoBrowsePref)));
            consider2.setMovementMethod(LinkMovementMethod.getInstance());

            if (GlicEnabling.isDisabledByPolicy(getProfile())) {
                consider2.setTextColor(autoBrowsePref.getDisabledColor());
                // Re-enable the view so links remain clickable, even though it looks disabled.
                consider2.setEnabled(true);
            }
        }
    }

    /**
     * Applies the shared wiring for a service-backed expandable switch preference: sets its initial
     * checked state and installs a change listener that forwards user toggles to {@code
     * onUserToggled}. The caller creates and registers the type-specific observer that keeps the
     * switch in sync with the service.
     */
    private static void setupServiceBackedSwitch(
            ChromeExpandableSwitchPreference pref,
            boolean checked,
            Callback<Boolean> onUserToggled) {
        pref.setChecked(checked);
        pref.setOnPreferenceChangeListener(
                (preference, newValue) -> {
                    onUserToggled.onResult((boolean) newValue);
                    return true;
                });
    }

    @SuppressWarnings("checkstyle:SetTextColorAndSetTextSizeCheck")
    private void setupSparkAutoBrowseExpandedArea(View expandedArea) {
        TextView considerUserResponsibility =
                expandedArea.findViewById(
                        R.id.glic_spark_auto_browse_consider_user_responsibility_description);
        if (considerUserResponsibility != null
                && considerUserResponsibility.getMovementMethod() == null) {
            ChromeExpandableSwitchPreference sparkAutoBrowsePref =
                    assertNonNull(findPreference(PERMISSION_SPARK_AUTO_BROWSE));
            String text = getString(R.string.settings_glic_experimental_triggering_consider_3);
            considerUserResponsibility.setText(
                    SpanApplier.applySpans(
                            text,
                            createLinkSpanInfo(
                                    "$1",
                                    SPARK_AUTO_BROWSE_REVIEW_RISKS_URL,
                                    sparkAutoBrowsePref)));
            considerUserResponsibility.setMovementMethod(LinkMovementMethod.getInstance());

            if (GlicEnabling.isDisabledByPolicy(getProfile())) {
                considerUserResponsibility.setTextColor(sparkAutoBrowsePref.getDisabledColor());
                // Re-enable the view so links remain clickable, even though it looks disabled.
                considerUserResponsibility.setEnabled(true);
            }
        }
    }

    private SpanApplier.SpanInfo createSpanInfo(
            String openTag, String url, ChromeExpandableSwitchPreference pref) {
        CustomTabLauncher customTabLauncher = getCustomTabLauncher();
        int color;
        if (GlicEnabling.isDisabledByPolicy(getProfile())) {
            color = pref.getDisabledColor();
        } else {
            int defaultColor = getContext().getColor(R.color.default_text_color_link_baseline);
            color =
                    AttrUtils.resolveColor(
                            getContext().getTheme(), R.attr.globalClickableSpanColor, defaultColor);
        }
        return new SpanApplier.SpanInfo(
                openTag,
                "</a>",
                new ChromeClickableSpan(
                        color,
                        v -> {
                            customTabLauncher.openUrlInCct(getContext(), url);
                        }));
    }

    private SpanApplier.SpanInfo createLinkSpanInfo(
            String placeholderIndex, String url, ChromeExpandableSwitchPreference pref) {
        return createSpanInfo("<a href=\"" + placeholderIndex + "\" target=\"_blank\">", url, pref);
    }

    private SpanApplier.SpanInfo getLearnMoreSpanInfo(
            String url, ChromeExpandableSwitchPreference pref) {
        return createSpanInfo("<a href=\"#\">", url, pref);
    }

    private void updateHotkeyVisibility(boolean enabled) {
        if (mLauncherHotkeyPref != null) {
            mLauncherHotkeyPref.setVisible(enabled);
        }
        if (mNavigationShortcutPref != null) {
            mNavigationShortcutPref.setVisible(
                    enabled && GlicUtils.isSidePanelFormFactor(getContext()));
        }
        notifyPreferencesUpdated();
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    @Override
    public @Nullable String getMainMenuKey() {
        return "glic";
    }

    @Override
    public @SettingsFragment.AnimationType int getAnimationType() {
        return SettingsFragment.AnimationType.PROPERTY;
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(GlicSettings.class.getName(), R.xml.glic_settings) {
                @Override
                public void updateDynamicPreferences(
                        Context context, SettingsIndexData indexData, Profile profile) {
                    String prefFrag = GlicSettings.class.getName();
                    if (shouldShowGeminiShortcutPreference(context, profile)) {
                        indexData.removeEntryForKey(prefFrag, PREFERENCE_BUTTON_TOGGLE);
                        indexData.removeEntryForKey(prefFrag, PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
                        if (!GlicUtils.isSidePanelFormFactor(context)) {
                            indexData.removeEntryForKey(prefFrag, PREF_NAVIGATION_SHORTCUT);
                        }
                        if (BottomBarConfigUtils.isBottomBarEnabled(context, profile)
                                && !BottomBarActionEligibility.shouldShowBottomBarGlicSetting(
                                        profile)) {
                            indexData.removeEntryForKey(prefFrag, PREFERENCE_BUTTON);
                        } else {
                            indexData.updateEntryForKey(
                                    prefFrag,
                                    PREFERENCE_BUTTON,
                                    R.string.settings_show_gemini_shortcut_title);
                            indexData.updateEntrySummaryForKey(
                                    prefFrag,
                                    PREFERENCE_BUTTON,
                                    getGeminiShortcutSummaryRes(context, profile));
                        }
                        // TODO(crbug.com/503082430): Change to tab strip visibility check once
                        // toolbar Glic supported on LFF
                    } else if (GlicUtils.isSidePanelFormFactor(context)) {
                        indexData.removeEntryForKey(prefFrag, PREFERENCE_BUTTON);
                    } else {
                        indexData.removeEntryForKey(prefFrag, PREFERENCE_BUTTON_TOGGLE);
                        indexData.removeEntryForKey(prefFrag, PREF_NAVIGATION_SHORTCUT);
                        if (BottomBarConfigUtils.isBottomBarEnabled(context, profile)) {
                            indexData.removeEntryForKey(prefFrag, PREFERENCE_BUTTON);
                        } else {
                            int currentSetting =
                                    AdaptiveToolbarPrefs.getCustomizationSetting(profile);
                            if (currentSetting == AdaptiveToolbarButtonVariant.GLIC) {
                                indexData.updateEntryForKey(
                                        prefFrag,
                                        PREFERENCE_BUTTON,
                                        R.string.glic_button_entrypoint_pinned_label);
                                indexData.updateEntrySummaryForKey(
                                        prefFrag,
                                        PREFERENCE_BUTTON,
                                        R.string.glic_button_entrypoint_label);
                            } else {
                                indexData.updateEntryForKey(
                                        prefFrag, PREFERENCE_BUTTON, R.string.glic_pin);
                                indexData.updateEntrySummaryForKey(
                                        prefFrag,
                                        PREFERENCE_BUTTON,
                                        R.string.settings_glic_button_toggle_sublabel);
                            }
                        }
                    }
                    if (!KeyboardUtils.isHardKeyboardConnected(context)) {
                        indexData.removeEntryForKey(prefFrag, PREF_LAUNCHER_ENABLED);
                        indexData.removeEntryForKey(prefFrag, PREF_LAUNCHER_HOTKEY);
                        indexData.removeEntryForKey(prefFrag, PREF_NAVIGATION_SHORTCUT);
                    }
                    if (!BottomBarConfigUtils.isBottomBarEnabled(context, profile)
                            || !BottomBarActionEligibility.shouldShowBottomBarGlicSetting(
                                    profile)) {
                        indexData.removeEntryForKey(prefFrag, PREFERENCE_BOTTOM_BAR_BUTTON_TOGGLE);
                    }
                    if (!ChromeFeatureList.isEnabled(
                            ChromeFeatureList.ACTOR_LOGIN_PERMISSIONS_UI)) {
                        indexData.removeEntryForKey(prefFrag, PERMISSION_ACTOR_LOGIN);
                    }
                    if (!GlicEnabling.isVoiceEnabled()) {
                        indexData.removeEntryForKey(prefFrag, PERMISSION_MICROPHONE);
                    }
                    if (!ChromeFeatureList.isEnabled(ChromeFeatureList.GLIC_CAMERA_SETTING)) {
                        indexData.removeEntryForKey(prefFrag, PERMISSION_CAMERA);
                    }
                    boolean shouldShowWebActuation =
                            GlicEnabling.shouldShowWebActuationToggle(profile);
                    if (!shouldShowWebActuation) {
                        indexData.removeEntryForKey(prefFrag, PERMISSION_AUTO_BROWSE);
                    }
                    if (!GlicEnabling.shouldShowExperimentalTriggeringToggle(profile)) {
                        indexData.removeEntryForKey(prefFrag, PERMISSION_SPARK_AUTO_BROWSE);
                    }
                }
            };
}
