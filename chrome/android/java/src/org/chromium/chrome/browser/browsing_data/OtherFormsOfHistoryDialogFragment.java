// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browsing_data;

import android.app.Dialog;
import android.content.DialogInterface;
import android.os.Bundle;
import android.text.SpannableString;
import android.text.method.LinkMovementMethod;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.TextView;

import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.DialogFragment;
import androidx.fragment.app.FragmentManager;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.ProfileDependentSetting;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.document.ChromeAsyncTabLauncher;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;

/** Informs the user about the existence of other forms of browsing history. */
@NullMarked
public class OtherFormsOfHistoryDialogFragment extends DialogFragment
        implements DialogInterface.OnClickListener, ProfileDependentSetting {
    private static final String TAG = "OtherFormsOfHistoryDialogFragment";

    /**
     * The key under which dismissal via the positive button is posted as a fragment result to the
     * {@link FragmentManager} showing this dialog.
     */
    static final String REQUEST_KEY = "OtherFormsOfHistoryDialogFragment.RequestKey";

    private @Nullable Profile mProfile;

    /**
     * Show the dialog.
     *
     * @param fragmentManager The {@link FragmentManager} in which to show the dialog.
     * @param profile The profile whose browsing data was cleared.
     */
    public void show(FragmentManager fragmentManager, Profile profile) {
        mProfile = profile;
        show(fragmentManager, TAG);
    }

    @Override
    public void setProfile(Profile profile) {
        mProfile = profile;
    }

    @Override
    public Dialog onCreateDialog(@Nullable Bundle savedInstanceState) {
        super.onCreateDialog(savedInstanceState);
        LayoutInflater inflater = getActivity().getLayoutInflater();
        View view = inflater.inflate(R.layout.other_forms_of_history_dialog, null);

        // Linkify the <link></link> span in the dialog text.
        TextView textView = view.findViewById(R.id.text);
        ChromeClickableSpan linkSpan =
                new ChromeClickableSpan(
                        getContext(),
                        _ ->
                                new ChromeAsyncTabLauncher(/* incognito= */ false, getActivity())
                                        .launchUrl(
                                                UrlConstants.MY_ACTIVITY_URL_IN_CBD_NOTICE,
                                                TabLaunchType.FROM_CHROME_UI));
        final SpannableString textWithLink =
                SpanApplier.applySpans(
                        textView.getText().toString(),
                        new SpanApplier.SpanInfo("<link>", "</link>", linkSpan));

        textView.setText(textWithLink);
        textView.setMovementMethod(LinkMovementMethod.getInstance());

        // Construct the dialog.
        AlertDialog dialog =
                new AlertDialog.Builder(getActivity(), R.style.ThemeOverlay_BrowserUI_AlertDialog)
                        .setView(view)
                        .setTitle(R.string.clear_browsing_data_history_dialog_title)
                        .setPositiveButton(R.string.ok_got_it, this)
                        .create();

        dialog.setCanceledOnTouchOutside(false);
        return dialog;
    }

    @Override
    public void onClick(DialogInterface dialog, int which) {
        assert which == AlertDialog.BUTTON_POSITIVE;

        // Remember that the dialog about other forms of browsing history has been shown
        // to the user.
        if (mProfile != null) recordDialogWasShown(mProfile, true);

        // Notify the parent ClearBrowsingDataFragment to finish the settings page rather than
        // finishing the host activity directly (which would close the browser under SettingsInTab).
        getParentFragmentManager().setFragmentResult(REQUEST_KEY, Bundle.EMPTY);
    }

    /**
     * Sets the preference indicating whether this dialog was already shown.
     *
     * @param profile The profile for which to record the preference.
     * @param shown Whether the dialog was shown.
     */
    private static void recordDialogWasShown(Profile profile, boolean shown) {
        // Incognito shares the original profile's value.
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.CLEAR_BROWSING_DATA_OTHER_FORMS_OF_HISTORY_DIALOG_SHOWN, shown);
    }

    /**
     * @param profile The profile to check.
     * @return Whether the dialog has already been shown to the user before.
     */
    static boolean wasDialogShown(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getBoolean(Pref.CLEAR_BROWSING_DATA_OTHER_FORMS_OF_HISTORY_DIALOG_SHOWN);
    }
}
