// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import android.animation.Animator.AnimatorListener;
import android.graphics.drawable.Animatable;
import android.graphics.drawable.Drawable;
import android.text.method.LinkMovementMethod;
import android.transition.AutoTransition;
import android.transition.ChangeBounds;
import android.transition.Fade;
import android.transition.Transition;
import android.transition.TransitionManager;
import android.transition.TransitionSet;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.widget.ProgressBar;

import com.airbnb.lottie.LottieAnimationView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.SigninUtils;
import org.chromium.chrome.browser.ui.signin.account_picker.ExistingAccountRowViewBinder;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Objects;

/** Stateless FullscreenSignin view binder. */
@NullMarked
class FullscreenSigninViewBinder {
    static void bind(PropertyModel model, FullscreenSigninView view, PropertyKey propertyKey) {
        if (propertyKey == FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED) {
            view.getContinueButtonView()
                    .setOnClickListener(
                            model.get(FullscreenSigninProperties.ON_CONTINUE_AS_CLICKED));
        } else if (propertyKey == FullscreenSigninProperties.ON_DISMISS_CLICKED) {
            view.getDismissButtonView()
                    .setOnClickListener(model.get(FullscreenSigninProperties.ON_DISMISS_CLICKED));
        } else if ((propertyKey == FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER)
                || (propertyKey
                        == FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT)) {
            updateVisibilityOnButtonClick(view, model);
            updateTopAndBottomGroupVisibilities(view, model);
        } else if (propertyKey == FullscreenSigninProperties.ON_SELECTED_ACCOUNT_CLICKED) {
            view.getSelectedAccountView()
                    .setOnClickListener(
                            model.get(FullscreenSigninProperties.ON_SELECTED_ACCOUNT_CLICKED));
        } else if (propertyKey == FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA) {
            updateSelectedAccount(view, model);
            updateBottomGroupVisibility(view, model);
        } else if (propertyKey == FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER) {
            final boolean showInitialLoadProgressSpinner =
                    model.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER);
            final ProgressBar initialLoadProgressSpinner = view.getInitialLoadProgressSpinnerView();
            if (showInitialLoadProgressSpinner) {
                // The progress spinner is shown at the beginning when layout inflation may not be
                // complete. So it is not possible to use TransitionManager with a startDelay in
                // this case.
                initialLoadProgressSpinner.animate().alpha(1.0f).setStartDelay(500);
            } else {
                // Cancel any pending load spinner animations to prevent possible layout race
                // conditions that could abort the incoming transition.
                initialLoadProgressSpinner.animate().cancel();
                TransitionManager.beginDelayedTransition(view, createTransitionToLoadedState());
                initialLoadProgressSpinner.setVisibility(View.GONE);
            }
            updateTopAndBottomGroupVisibilities(view, model);
            updateBrowserManagedHeaderView(view, model);
        } else if ((propertyKey == FullscreenSigninProperties.SHOW_ENTERPRISE_MANAGEMENT_NOTICE)
                || (propertyKey == FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE)) {
            updateTitleAndSubtitleVisibility(view, model);
            updateBrowserManagedHeaderView(view, model);
        } else if (propertyKey == FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON) {
            updateBottomGroupVisibility(view, model);
        } else if (propertyKey == FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION) {
            final boolean enableAccountSelection =
                    model.get(FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION);
            view.getExpandIconView()
                    .setVisibility(enableAccountSelection ? View.VISIBLE : View.GONE);
            view.getSelectedAccountView().setEnabled(enableAccountSelection);
        } else if (propertyKey == FullscreenSigninProperties.IS_SIGNIN_SUPPORTED) {
            updateSelectedAccount(view, model);
            updateBottomGroupVisibility(view, model);
        } else if ((propertyKey == FullscreenSigninProperties.LOGO_DRAWABLE_ID)
                || (propertyKey == FullscreenSigninProperties.PROFILE_PICTURE)) {
            @Nullable Drawable profilePicture =
                    model.get(FullscreenSigninProperties.PROFILE_PICTURE);
            if (profilePicture != null) {
                view.getIcon().setImageDrawable(profilePicture);
            } else {
                int logoId = model.get(FullscreenSigninProperties.LOGO_DRAWABLE_ID);
                LayoutParams params = view.getIcon().getLayoutParams();

                // TODO(crbug.com/390418475): Remove the if block below and
                // fullscreen_signin_logo_default_height when fre_product_logo will be a
                // VectorDrawable with appropriate height.
                if (logoId == 0) {
                    logoId = R.drawable.fre_product_logo;
                    params.height =
                            view.getContext()
                                    .getResources()
                                    .getDimensionPixelSize(
                                            R.dimen.fullscreen_signin_logo_default_height);
                } else {
                    params.height = LayoutParams.WRAP_CONTENT;
                }
                view.getIcon().setImageResource(logoId);
                view.getIcon().setLayoutParams(params);
            }
        } else if (propertyKey == FullscreenSigninProperties.SHOW_ANIMATION) {
            boolean visible = model.get(FullscreenSigninProperties.SHOW_ANIMATION);
            view.getAnimationView().setVisibility(visible ? View.VISIBLE : View.GONE);
        } else if (propertyKey == FullscreenSigninProperties.START_ANIMATION) {
            boolean startAnimation = model.get(FullscreenSigninProperties.START_ANIMATION);
            LottieAnimationView animation = view.getAnimationView();
            if (startAnimation) {
                animation.playAnimation();
            } else {
                animation.cancelAnimation();
                animation.setProgress(0.0f);
            }
        } else if (propertyKey == FullscreenSigninProperties.ANIMATOR_LISTENER) {
            LottieAnimationView animation = view.getAnimationView();
            animation.removeAllAnimatorListeners();
            AnimatorListener listener = model.get(FullscreenSigninProperties.ANIMATOR_LISTENER);
            if (listener != null) {
                animation.addAnimatorListener(listener);
            }
        } else if (Objects.equals(propertyKey, FullscreenSigninProperties.TITLE_STRING)) {
            String text = model.get(FullscreenSigninProperties.TITLE_STRING);
            view.getTitle().setText(text);
            updateTitleAndSubtitleVisibility(view, model);
        } else if (Objects.equals(propertyKey, FullscreenSigninProperties.SUBTITLE_STRING)) {
            String text = model.get(FullscreenSigninProperties.SUBTITLE_STRING);
            view.getSubtitle().setText(text);
            updateTitleAndSubtitleVisibility(view, model);
        } else if (Objects.equals(propertyKey, FullscreenSigninProperties.DISMISS_BUTTON_STRING)) {
            String text = model.get(FullscreenSigninProperties.DISMISS_BUTTON_STRING);
            view.getDismissButtonView().setText(text);
        } else if (propertyKey == FullscreenSigninProperties.FOOTER_STRING) {
            final CharSequence footerText = model.get(FullscreenSigninProperties.FOOTER_STRING);
            if (footerText == null) {
                view.getFooterView().setVisibility(View.GONE);
            } else {
                view.getFooterView().setVisibility(View.VISIBLE);
                view.getFooterView().setText(footerText);
                view.getFooterView().setMovementMethod(LinkMovementMethod.getInstance());
            }
        } else {
            throw new IllegalArgumentException("Unknown property key:" + propertyKey);
        }
    }

    private static void updateBrowserManagedHeaderView(
            FullscreenSigninView view, PropertyModel model) {
        // Supervised accounts do not have any enterprise policy set, but they set app restrictions
        // which the policy load listener considers as policy. But if child accounts are loaded
        // dynamically, policy load listener may say there are no policies on device. Because of the
        // entangled nature of IS_SELECTED_ACCOUNT_SUPERVISED and SHOW_ENTERPRISE_MANAGEMENT_NOTICE
        // they are both handled in this function as one of these properties will get updated before
        // the other.

        // Only display the managed header after all other elements have loaded
        if (model.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER)) {
            return;
        }
        if (model.get(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE)) {
            view.getBrowserManagedHeaderView().setVisibility(View.VISIBLE);
            view.getPrivacyDisclaimer().setText(R.string.fre_browser_managed_by_parent);
            view.getPrivacyDisclaimer()
                    .setCompoundDrawablesRelativeWithIntrinsicBounds(
                            R.drawable.ic_account_child_20dp, 0, 0, 0);
        } else if (model.get(FullscreenSigninProperties.SHOW_ENTERPRISE_MANAGEMENT_NOTICE)) {
            view.getBrowserManagedHeaderView().setVisibility(View.VISIBLE);
            view.getPrivacyDisclaimer().setText(R.string.fre_browser_managed_by_organization);
            view.getPrivacyDisclaimer()
                    .setCompoundDrawablesRelativeWithIntrinsicBounds(R.drawable.ic_domain, 0, 0, 0);
        } else {
            view.getBrowserManagedHeaderView().setVisibility(View.GONE);
        }
    }

    private static void updateSelectedAccount(FullscreenSigninView view, PropertyModel model) {
        if (!model.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED)) {
            view.getContinueButtonView().setText(R.string.continue_button);
            return;
        }
        final @Nullable DisplayableProfileData profileData =
                model.get(FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA);
        if (profileData == null) {
            view.getContinueButtonView().setText(R.string.signin_add_account_to_device);
        } else {
            ExistingAccountRowViewBinder.bindAccountView(
                    profileData, view.getSelectedAccountView(), /* isCurrentlySelected= */ true);
            view.getContinueButtonView()
                    .setText(SigninUtils.getContinueAsButtonText(view.getContext(), profileData));
        }
    }

    private static void updateTopAndBottomGroupVisibilities(
            FullscreenSigninView view, PropertyModel model) {
        updateTitleAndSubtitleVisibility(view, model);
        updateBottomGroupVisibility(view, model);
    }

    private static void updateTitleAndSubtitleVisibility(
            FullscreenSigninView view, PropertyModel model) {
        final boolean showSigninProgressSpinner =
                model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT)
                        || model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
        if (showSigninProgressSpinner) {
            // Don't update the UI when sign-in progress spinner is being shown.
            return;
        }

        final boolean showInitialLoadProgressSpinner =
                model.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER);
        view.getTitle().setVisibility(showInitialLoadProgressSpinner ? View.GONE : View.VISIBLE);

        final String text = model.get(FullscreenSigninProperties.SUBTITLE_STRING);
        view.getSubtitle()
                .setVisibility(
                        showInitialLoadProgressSpinner || text == null ? View.GONE : View.VISIBLE);
    }

    private static void updateBottomGroupVisibility(
            FullscreenSigninView view, PropertyModel model) {
        // TODO(crbug.com/349973162): Add a regression test that updates profile data after continue
        // button has been pressed.
        final boolean showSigninProgressSpinner =
                model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT)
                        || model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
        if (showSigninProgressSpinner) {
            // Don't update the UI when sign-in progress spinner is being shown.
            return;
        }

        final boolean showInitialLoadProgressSpinner =
                model.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER);
        final int selectedAccountVisibility =
                !showInitialLoadProgressSpinner
                                && model.get(FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA)
                                        != null
                                && model.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED)
                        ? View.VISIBLE
                        : View.GONE;
        view.getSelectedAccountView().setVisibility(selectedAccountVisibility);

        final boolean shouldHideDismissButton =
                model.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON);
        final int dismissButtonVisibility =
                showInitialLoadProgressSpinner
                                || shouldHideDismissButton
                                || !model.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED)
                        ? View.GONE
                        : View.VISIBLE;
        view.getDismissButtonView().setVisibility(dismissButtonVisibility);

        final int otherElementsVisibility =
                showInitialLoadProgressSpinner ? View.GONE : View.VISIBLE;
        view.getContinueButtonView().setVisibility(otherElementsVisibility);
        final CharSequence footerText = model.get(FullscreenSigninProperties.FOOTER_STRING);
        view.getFooterView()
                .setVisibility(footerText == null ? View.GONE : otherElementsVisibility);
    }

    private static void updateVisibilityOnButtonClick(
            FullscreenSigninView view, PropertyModel model) {
        final boolean showSigninProgressSpinner =
                model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT)
                        || model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
        final boolean shouldHideDismissButton =
                model.get(FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON);
        final boolean showSigningInText =
                model.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT);

        if (showSigninProgressSpinner) {
            // Transition is only used when the progress spinner is shown.
            // Exclude icon and animation so the spin animation plays immediately without 300ms
            // delay.
            TransitionManager.beginDelayedTransition(
                    view,
                    new AutoTransition()
                            .excludeTarget(R.id.fre_icon, true)
                            .excludeTarget(R.id.signin_animation, true)
                            .setStartDelay(300)
                            .setDuration(300));
        } else {
            TransitionManager.endTransitions(view);
        }
        final int bottomGroupVisibility = showSigninProgressSpinner ? View.INVISIBLE : View.VISIBLE;
        view.getSelectedAccountView().setVisibility(bottomGroupVisibility);
        if (!shouldHideDismissButton) {
            // Only adjust dismiss button visibility if it's not already removed.
            view.getDismissButtonView().setVisibility(bottomGroupVisibility);
        }
        view.getContinueButtonView().setVisibility(bottomGroupVisibility);
        final CharSequence footerText = model.get(FullscreenSigninProperties.FOOTER_STRING);
        view.getFooterView().setVisibility(footerText == null ? View.GONE : bottomGroupVisibility);

        ProgressBar spinner = view.getSigninProgressSpinner();
        spinner.setVisibility(showSigninProgressSpinner ? View.VISIBLE : View.GONE);
        // Restart the indeterminate animation when re-showing the spinner after a reset. Guard on
        // window attachment and visibility to avoid leaking a running animator on a detached or
        // hidden view; ProgressBar starts it automatically once attached to a visible window.
        if (showSigninProgressSpinner
                && spinner.isAttachedToWindow()
                && spinner.getWindowVisibility() == View.VISIBLE
                && spinner.getIndeterminateDrawable() instanceof Animatable animatable) {
            animatable.start();
        }
        view.getSigninProgressText().setVisibility(showSigningInText ? View.VISIBLE : View.GONE);
    }

    private static Transition createTransitionToLoadedState() {
        // Replace the default AutoTransition with a custom TransitionSet. Instead of running
        // everything sequentially, running Fade(OUT) and ChangeBounds in parallel avoids a 300ms UI
        // freeze on fast startups when the load spinner was never made visible.
        return new TransitionSet()
                .setOrdering(TransitionSet.ORDERING_SEQUENTIAL)
                .addTransition(
                        new TransitionSet()
                                .setOrdering(TransitionSet.ORDERING_TOGETHER)
                                .addTransition(new Fade(Fade.OUT))
                                .addTransition(new ChangeBounds()))
                .addTransition(new Fade(Fade.IN));
    }

    private FullscreenSigninViewBinder() {}
}
