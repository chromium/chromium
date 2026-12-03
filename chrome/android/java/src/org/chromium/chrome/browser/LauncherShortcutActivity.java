// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.graphics.drawable.Icon;
import android.os.Bundle;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.send_tab_to_self.OtherDevicesShortcutController;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.List;

/** A helper activity for routing launcher shortcut intents. */
@NullMarked
public class LauncherShortcutActivity extends Activity {
    public static final String ACTION_OPEN_NEW_TAB = "chromium.shortcut.action.OPEN_NEW_TAB";
    public static final String ACTION_OPEN_NEW_WINDOW = "chromium.shortcut.action.OPEN_NEW_WINDOW";
    public static final String ACTION_OPEN_NEW_INCOGNITO_TAB =
            "chromium.shortcut.action.OPEN_NEW_INCOGNITO_TAB";
    public static final String ACTION_OPEN_NEW_INCOGNITO_WINDOW =
            "chromium.shortcut.action.OPEN_NEW_INCOGNITO_WINDOW";

    @VisibleForTesting
    static final String DYNAMIC_OPEN_NEW_WINDOW_ID = "dynamic-new-window-shortcut";

    static final String DYNAMIC_OPEN_NEW_INCOGNITO_TAB_ID = "dynamic-new-incognito-tab-shortcut";

    private static final List<String> ALL_DYNAMIC_SHORTCUT_IDS =
            List.of(DYNAMIC_OPEN_NEW_WINDOW_ID, DYNAMIC_OPEN_NEW_INCOGNITO_TAB_ID);

    private static final String TAG = "LauncherShortcut";

    private static final SequencedTaskRunner sTaskRunner =
            PostTask.createSequencedTaskRunner(TaskTraits.USER_VISIBLE_MAY_BLOCK);

    // LINT.IfChange(UpdateFailure)
    @IntDef({UpdateFailure.RATE_LIMITED, UpdateFailure.LIMIT_EXCEEDED, UpdateFailure.ILLEGAL_STATE})
    @Retention(RetentionPolicy.SOURCE)
    private @interface UpdateFailure {
        int RATE_LIMITED = 0;
        int LIMIT_EXCEEDED = 1;
        int ILLEGAL_STATE = 2;
        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:LauncherShortcutUpdateFailure)

    private static @Nullable volatile String sLabelForTesting;

    private boolean mIsProcessingIntent;

    @Override
    public void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // Do not re-dispatch the shortcut intent if the activity is recreated from saved state
        // (e.g., due to an unhandled configuration change or OS state restoration).
        if (savedInstanceState != null) {
            finish();
            return;
        }
        mIsProcessingIntent = false;
        handleIntent(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleIntent(intent);
    }

    private void handleIntent(Intent intent) {

        // Guard: Drop incoming duplicate intents if we are already handling a routing pipeline.
        if (mIsProcessingIntent || isFinishing()) {
            return;
        }

        String intentAction = intent.getAction();
        assumeNonNull(intentAction);

        // Exit early if the original intent action isn't for opening a new tab.
        if (!intentAction.equals(ACTION_OPEN_NEW_TAB)
                && !intentAction.equals(ACTION_OPEN_NEW_WINDOW)
                && !intentAction.equals(ACTION_OPEN_NEW_INCOGNITO_TAB)
                && !intentAction.equals(ACTION_OPEN_NEW_INCOGNITO_WINDOW)
                && !intentAction.equals(OtherDevicesShortcutController.ACTION_OPEN_RECENT_TABS)) {
            finish();
            return;
        }

        mIsProcessingIntent = true;

        if (intentAction.equals(OtherDevicesShortcutController.ACTION_OPEN_RECENT_TABS)) {
            OtherDevicesShortcutController.handleLauncherShortcutIntent(this, intent);
            finish();
            return;
        }

        Intent newIntent = getChromeLauncherActivityIntent(this, intentAction);
        // Retain FLAG_ACTIVITY_MULTIPLE_TASK in the intent if present, to support multi-instance
        // launch behavior.
        if ((intent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0) {
            newIntent.setFlags(newIntent.getFlags() | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        }

        startActivity(newIntent);
        finish();
    }

    /**
     * Updates the dynamic launcher shortcuts.
     *
     * <p>This method performs the ShortcutManager updates asynchronously on a background thread to
     * avoid blocking the main thread. However, the shortcut info itself is pre-built on the UI
     * thread to comply with thread constraints of display utilities.
     *
     * @param profile The profile used to check whether incognito mode is enabled.
     */
    public static void updateDynamicLauncherShortcuts(Profile profile) {
        boolean incognitoEnabled = IncognitoUtils.isIncognitoModeEnabled(profile);
        List<ShortcutInfo> shortcuts = getExtraLauncherShortcuts(incognitoEnabled);
        sTaskRunner.execute(
                () -> {
                    SharedPreferencesManager preferences = ChromeSharedPreferences.getInstance();
                    boolean dynamicShortcutsAdded =
                            preferences.readBoolean(
                                    ChromePreferenceKeys.DYNAMIC_SHORTCUTS_ADDED, false);

                    // Re-add the shortcuts regardless of whether they were previously added, in
                    // case the locale has changed since the last addition.
                    // TODO(crbug.com/40125673): Investigate better locale change handling.
                    if (!shortcuts.isEmpty()) {
                        ShortcutManager shortcutManager =
                                ContextUtils.getApplicationContext()
                                        .getSystemService(ShortcutManager.class);

                        List<String> idsToRemove = new ArrayList<>(ALL_DYNAMIC_SHORTCUT_IDS);
                        for (ShortcutInfo s : shortcuts) {
                            idsToRemove.remove(s.getId());
                        }
                        try {
                            if (!idsToRemove.isEmpty()) {
                                shortcutManager.disableShortcuts(idsToRemove);
                                shortcutManager.removeDynamicShortcuts(idsToRemove);
                            }
                            if (shortcutManager.addDynamicShortcuts(shortcuts)) {
                                preferences.writeBoolean(
                                        ChromePreferenceKeys.DYNAMIC_SHORTCUTS_ADDED, true);
                            } else {
                                Log.e(TAG, "addDynamicShortcuts is rate-limited");
                                RecordHistogram.recordEnumeratedHistogram(
                                        "Android.LauncherShortcut.UpdateFailure",
                                        UpdateFailure.RATE_LIMITED,
                                        UpdateFailure.NUM_ENTRIES);
                            }
                        } catch (IllegalArgumentException e) {
                            Log.e(TAG, "Max number of dynamic shortcuts exceeded", e);
                            RecordHistogram.recordEnumeratedHistogram(
                                    "Android.LauncherShortcut.UpdateFailure",
                                    UpdateFailure.LIMIT_EXCEEDED,
                                    UpdateFailure.NUM_ENTRIES);
                        } catch (IllegalStateException e) {
                            Log.e(TAG, "Failed to set dynamic shortcuts", e);
                            RecordHistogram.recordEnumeratedHistogram(
                                    "Android.LauncherShortcut.UpdateFailure",
                                    UpdateFailure.ILLEGAL_STATE,
                                    UpdateFailure.NUM_ENTRIES);
                        }
                    } else if (dynamicShortcutsAdded) {
                        removeLauncherShortcuts();
                        preferences.writeBoolean(
                                ChromePreferenceKeys.DYNAMIC_SHORTCUTS_ADDED, false);
                    }
                });
    }

    /**
     * Builds a list of "New incognito tab" or "New window" and "New incognito window" dynamic
     * launcher shortcuts based on whether mixed windows are supported and whether incognito mode is
     * enabled.
     *
     * @param incognitoEnabled Whether incognito mode is enabled.
     * @return List of shortcuts to be set.
     */
    private static List<ShortcutInfo> getExtraLauncherShortcuts(boolean incognitoEnabled) {
        List<ShortcutInfo> shortcuts = new ArrayList<>();
        int nextRank = 0;
        boolean supportedMixedWindows = !IncognitoUtils.shouldOpenIncognitoAsWindow();
        if (supportedMixedWindows) {
            if (incognitoEnabled) {
                shortcuts.add(
                        buildLauncherShortcut(
                                DYNAMIC_OPEN_NEW_INCOGNITO_TAB_ID,
                                LauncherShortcutActivity.ACTION_OPEN_NEW_INCOGNITO_TAB,
                                R.string.menu_new_incognito_tab,
                                R.drawable.shortcut_incognito,
                                nextRank++));
            }
        } else {
            if (!DeviceInfo.isDesktop()) {
                shortcuts.add(
                        buildLauncherShortcut(
                                DYNAMIC_OPEN_NEW_WINDOW_ID,
                                LauncherShortcutActivity.ACTION_OPEN_NEW_WINDOW,
                                R.string.menu_new_window,
                                R.drawable.shortcut_newwindow,
                                nextRank++));
            }
            if (incognitoEnabled) {
                shortcuts.add(
                        buildLauncherShortcut(
                                DYNAMIC_OPEN_NEW_INCOGNITO_TAB_ID,
                                LauncherShortcutActivity.ACTION_OPEN_NEW_INCOGNITO_WINDOW,
                                R.string.menu_new_incognito_window,
                                R.drawable.shortcut_incognito,
                                nextRank++));
            }
        }
        return shortcuts;
    }

    private static ShortcutInfo buildLauncherShortcut(
            String shortcutId, String action, int labelResId, int iconResId, int rank) {
        Context context = ContextUtils.getApplicationContext();
        Intent intent = new Intent(action);
        intent.setPackage(context.getPackageName());
        intent.setClass(context, LauncherShortcutActivity.class);

        // Note: The rank determines the order of shortcuts. We start from 0 to ensure these
        // appear before shortcuts added by OtherDevicesShortcutController.
        return new ShortcutInfo.Builder(context, shortcutId)
                .setShortLabel(context.getString(labelResId))
                .setLongLabel(
                        sLabelForTesting != null ? sLabelForTesting : context.getString(labelResId))
                .setIcon(Icon.createWithResource(context, iconResId))
                .setRank(rank)
                .setIntent(intent)
                .build();
    }

    /** Removes the dynamic "New incognito tab" and "New window" launcher shortcut. */
    private static void removeLauncherShortcuts() {
        ShortcutManager shortcutManager =
                ContextUtils.getApplicationContext().getSystemService(ShortcutManager.class);
        try {
            shortcutManager.disableShortcuts(ALL_DYNAMIC_SHORTCUT_IDS);
            shortcutManager.removeDynamicShortcuts(ALL_DYNAMIC_SHORTCUT_IDS);
        } catch (IllegalStateException e) {
            Log.e(TAG, "Failed to remove dynamic shortcuts", e);
        }
    }

    /**
     * @param context The context used to get the package and set the intent class.
     * @param launcherShortcutIntentAction The intent action that launched the
     *     LauncherShortcutActivity.
     * @return An intent for ChromeLauncherActivity that will open a new regular or incognito tab.
     */
    private static Intent getChromeLauncherActivityIntent(
            Context context, String launcherShortcutIntentAction) {
        Intent newIntent;
        boolean isIncognito = launcherShortcutIntentAction.equals(ACTION_OPEN_NEW_INCOGNITO_TAB);
        if (launcherShortcutIntentAction.equals(ACTION_OPEN_NEW_TAB) || isIncognito) {
            if (!isIncognito && IncognitoUtils.shouldOpenIncognitoAsWindow()) {
                @SupportedProfileType
                int lastActiveProfileType =
                        MultiWindowUtils.getLastActiveTabbedActivityProfileType(context);
                if (lastActiveProfileType == SupportedProfileType.OFF_THE_RECORD) {
                    isIncognito = true;
                }
            }
            newIntent = IntentHandler.createTrustedOpenNewTabIntent(context, isIncognito);
        } else {
            newIntent =
                    IntentHandler.createTrustedOpenNewWindowIntent(
                            context,
                            launcherShortcutIntentAction.equals(ACTION_OPEN_NEW_INCOGNITO_WINDOW));
        }
        newIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_SHORTCUT, true);

        return newIntent;
    }

    public static void setDynamicShortcutStringForTesting(String label) {
        sLabelForTesting = label;
        ResettersForTesting.register(() -> sLabelForTesting = null);
    }

    static void clearDynamicShortcutsForTesting(Runnable onComplete) {
        sTaskRunner.execute(
                () -> {
                    removeLauncherShortcuts();
                    onComplete.run();
                });
    }
}
