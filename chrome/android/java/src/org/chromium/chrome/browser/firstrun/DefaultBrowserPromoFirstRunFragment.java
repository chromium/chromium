// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.annotation.VisibleForTesting;
import androidx.fragment.app.Fragment;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils.DefaultBrowserPromoEntryPoint;

@NullMarked
public class DefaultBrowserPromoFirstRunFragment extends Fragment implements FirstRunFragment {

    // If we are not triggering the RMD, use a small delay (500ms) that is greater than 450ms
    // (TRANSITION_DELAY_MS).
    private static final int ADVANCE_TO_NEXT_PAGE_DELAY_MS = 500;

    // Checks whether the Role Manager Dialog (RMD) has been shown. This local state is synchronized
    // with the {@link FirstRunPageDelegate} to survive Fragment recreation.
    @VisibleForTesting boolean mDialogHasTriggered;

    @Override
    public void onResume() {
        super.onResume();

        mDialogHasTriggered = assumeNonNull(getPageDelegate()).getPromoRoleManagerDialogTriggered();

        // onResume -> Trigger RMD -> the user finishes the RMD and the OS returns focus to Chrome
        // -> onResume is triggered the 2nd time -> advance to the next page.
        if (mDialogHasTriggered) {
            assumeNonNull(getPageDelegate()).advanceToNextPage();
            return;
        }

        triggerRoleManagerDialog();
    }

    private void triggerRoleManagerDialog() {
        mDialogHasTriggered = true;
        FirstRunPageDelegate delegate = assumeNonNull(getPageDelegate());

        assert !delegate.getPromoRoleManagerDialogTriggered()
                : "Role Manager Dialog should only be shown once.";
        delegate.setPromoRoleManagerDialogTriggered(true);

        // Get the standard, non-incognito user profile.
        var profileProvider = assumeNonNull(delegate.getProfileProviderSupplier().get());
        Profile profile = profileProvider.getOriginalProfile();

        // Trigger the RMD.
        boolean didTrigger =
                DefaultBrowserPromoUtils.getInstance()
                        .prepareLaunchPromoIfNeeded(
                                getActivity(),
                                delegate.getWindowAndroid(),
                                TrackerFactory.getTrackerForProfile(profile),
                                DefaultBrowserPromoEntryPoint.FRE);

        if (!didTrigger) {
            assert false : "Expected RMD to trigger because Gatekeeper conditions were met.";
            // Safeguard: The BooleanSupplier in FirstRunActivity should prevent reaching this
            // fragment if the promo shouldn't be shown. If we reach here but fail to trigger,
            // we advance after a short delay to ensure the previous page's transition is
            // complete to avoid a stuck pager.
            View root = getView();
            if (root != null) {
                root.postDelayed(delegate::advanceToNextPage, ADVANCE_TO_NEXT_PAGE_DELAY_MS);
            }
        }
    }

    @Override
    public View onCreateView(
            LayoutInflater inflater,
            @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        // Return an empty FrameLayout and let onResume handle the Role Manager Dialog.
        return new FrameLayout(getActivity());
    }

    /** Implements {@link FirstRunFragment}. */
    @Override
    public void setInitialA11yFocus() {
        // No dedicated primer UI to focus; the OS Role Manager Dialog handles focus.
    }
}
