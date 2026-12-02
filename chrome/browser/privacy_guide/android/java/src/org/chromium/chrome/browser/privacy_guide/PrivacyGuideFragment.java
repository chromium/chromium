// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.privacy_guide;

import static org.chromium.chrome.browser.privacy_guide.PrivacyGuideUtils.getFragmentFocusViewId;

import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.Menu;
import android.view.MenuInflater;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityEvent;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.IntDef;
import androidx.fragment.app.Fragment;
import androidx.recyclerview.widget.RecyclerView;
import androidx.viewpager2.widget.ViewPager2;
import androidx.viewpager2.widget.ViewPager2.OnPageChangeCallback;

import com.google.android.material.tabs.TabLayout;
import com.google.android.material.tabs.TabLayoutMediator;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.ProfileDependentSetting;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.settings.EmbeddableSettingsPage;
import org.chromium.ui.widget.ButtonCompat;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Fragment containing the Privacy Guide (a walk-through of the most important privacy settings).
 */
@NullMarked
public class PrivacyGuideFragment extends Fragment
        implements ProfileDependentSetting, EmbeddableSettingsPage {
    /**
     * The types of fragments supported. Each fragment corresponds to a step in the privacy guide.
     */
    @Retention(RetentionPolicy.SOURCE)
    @IntDef({
        FragmentType.WELCOME,
        FragmentType.MSBB,
        FragmentType.HISTORY_SYNC,
        FragmentType.SAFE_BROWSING,
        FragmentType.COOKIES,
        FragmentType.DONE,
    })
    @interface FragmentType {
        int WELCOME = 0;
        int MSBB = 1;
        int HISTORY_SYNC = 2;
        int SAFE_BROWSING = 3;
        int COOKIES = 4;
        int DONE = 5;
        int MAX_VALUE = DONE;
    }

    public static final List<Integer> ALL_FRAGMENT_TYPE_ORDER =
            Collections.unmodifiableList(
                    Arrays.asList(
                            FragmentType.WELCOME,
                            FragmentType.MSBB,
                            FragmentType.HISTORY_SYNC,
                            FragmentType.SAFE_BROWSING,
                            FragmentType.COOKIES,
                            FragmentType.DONE));

    private OneshotSupplier<BottomSheetController> mBottomSheetControllerSupplier;
    private OnBackPressedCallback mOnBackPressedCallback;
    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();

    private @Nullable ViewHolder mViewHolder;
    private PrivacyGuideMetricsDelegate mPrivacyGuideMetricsDelegate;
    private Profile mProfile;

    @Override
    public void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        mOnBackPressedCallback =
                new OnBackPressedCallback(false) {
                    @Override
                    public void handleOnBackPressed() {
                        // The callback is only enabled while there is a previous step to return
                        // to, so there is nothing else to check here.
                        previousStep();
                    }
                };
        requireActivity().getOnBackPressedDispatcher().addCallback(this, mOnBackPressedCallback);
        setHasOptionsMenu(true);
        mPrivacyGuideMetricsDelegate = new PrivacyGuideMetricsDelegate(mProfile);
        if (savedInstanceState != null) {
            mPrivacyGuideMetricsDelegate.restoreState(savedInstanceState);
        }
    }

    @Override
    public @Nullable View onCreateView(
            LayoutInflater inflater,
            @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        modifyAppBar();
        return inflater.inflate(R.layout.privacy_guide_steps, container, false);
    }

    @Override
    public void onViewCreated(View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        mViewHolder =
                new ViewHolder(
                        this,
                        view,
                        new PrivacyGuidePagerAdapter(
                                getChildFragmentManager(),
                                getViewLifecycleOwner().getLifecycle(),
                                new StepDisplayHandlerImpl(mProfile),
                                ALL_FRAGMENT_TYPE_ORDER),
                        createOnPageChangeCallback());
    }

    private OnPageChangeCallback createOnPageChangeCallback() {
        return new OnPageChangeCallback() {
            @Override
            public void onPageScrollStateChanged(int state) {
                super.onPageScrollStateChanged(state);

                // We only want to send the accessibility event when the view pager
                // transition is complete.
                if (state != ViewPager2.SCROLL_STATE_IDLE) {
                    return;
                }

                ViewHolder viewHolder = mViewHolder;
                if (viewHolder == null) {
                    return;
                }

                View targetView =
                        viewHolder.mView.findViewById(
                                getFragmentFocusViewId(
                                        viewHolder.mPagerAdapter.getFragmentType(
                                                viewHolder.mViewPager.getCurrentItem())));
                if (targetView != null) {
                    targetView.sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_FOCUSED);
                }
            }
        };
    }

    @Override
    public void onStart() {
        super.onStart();
        updateButtonVisibility();
    }

    @Override
    public void onResume() {
        super.onResume();
        updateBackPressState();
    }

    @Override
    public void onDestroyView() {
        if (mViewHolder != null) {
            mViewHolder.destroy();
            mViewHolder = null;
        }
        super.onDestroyView();
    }

    @Override
    public void onDestroy() {
        super.onDestroy();
        if (mOnBackPressedCallback != null) {
            mOnBackPressedCallback.remove();
        }
    }

    private void modifyAppBar() {
        mPageTitle.set(getString(R.string.privacy_guide_fragment_title));
    }

    private void nextStep() {
        ViewHolder viewHolder = mViewHolder;
        if (viewHolder == null) {
            return;
        }

        int currentIdx = viewHolder.mViewPager.getCurrentItem();
        int nextIdx = currentIdx + 1;

        if (nextIdx >= viewHolder.mPagerAdapter.getItemCount()) {
            // There are no allowed next steps.
            return;
        }

        viewHolder.mViewPager.setCurrentItem(nextIdx);
        updateButtonVisibility();
        updateBackPressState();
        recordMetricsOnButtonPress(currentIdx, nextIdx);
    }

    private void previousStep() {
        ViewHolder viewHolder = mViewHolder;
        if (viewHolder == null) {
            return;
        }

        int currentIdx = viewHolder.mViewPager.getCurrentItem();
        int prevIdx = currentIdx - 1;

        if (currentIdx <= 0) {
            // There are no allowed previous steps.
            return;
        }

        viewHolder.mViewPager.setCurrentItem(prevIdx);
        updateButtonVisibility();
        updateBackPressState();
        recordMetricsOnButtonPress(currentIdx, prevIdx);
    }

    private void updateButtonVisibility() {
        ViewHolder viewHolder = mViewHolder;
        if (viewHolder == null) {
            return;
        }

        int currentIdx = viewHolder.mViewPager.getCurrentItem();

        viewHolder.mStartButton.setVisibility(
                viewHolder.mNavbarVisibilityDelegate.getStartButtonVisibility(currentIdx));
        viewHolder.mNextButton.setVisibility(
                viewHolder.mNavbarVisibilityDelegate.getNextButtonVisibility(currentIdx));
        viewHolder.mBackButton.setVisibility(
                viewHolder.mNavbarVisibilityDelegate.getBackButtonVisibility(currentIdx));
        viewHolder.mFinishButton.setVisibility(
                viewHolder.mNavbarVisibilityDelegate.getFinishButtonVisibility(currentIdx));
        viewHolder.mDoneButton.setVisibility(
                viewHolder.mNavbarVisibilityDelegate.getDoneButtonVisibility(currentIdx));

        viewHolder.mTabLayout.setVisibility(
                viewHolder.mNavbarVisibilityDelegate.getProgressIndicatorVisibility(currentIdx));
    }

    private void recordMetricsOnButtonPress(int currentStepIdx, int followingStepIdx) {
        ViewHolder viewHolder = mViewHolder;
        if (viewHolder == null) {
            return;
        }
        assert currentStepIdx != followingStepIdx : "currentStepIdx is equal to followingStepIdx";

        // Record metrics when the user clicks the next/back button
        if (currentStepIdx > followingStepIdx) {
            PrivacyGuideMetricsDelegate.recordMetricsOnBackForCard(
                    viewHolder.mPagerAdapter.getFragmentType(currentStepIdx));
        } else {
            mPrivacyGuideMetricsDelegate.recordMetricsOnNextForCard(
                    viewHolder.mPagerAdapter.getFragmentType(currentStepIdx));
        }

        // Record the initial state of the next/previous card
        mPrivacyGuideMetricsDelegate.setInitialStateForCard(
                viewHolder.mPagerAdapter.getFragmentType(followingStepIdx));
    }

    @Override
    public void onAttachFragment(Fragment childFragment) {
        if (childFragment instanceof ProfileDependentSetting) {
            ((ProfileDependentSetting) childFragment).setProfile(mProfile);
        }

        if (childFragment instanceof SafeBrowsingFragment) {
            ((SafeBrowsingFragment) childFragment)
                    .setBottomSheetControllerSupplier(mBottomSheetControllerSupplier);
        }
    }

    @Override
    public void onCreateOptionsMenu(Menu menu, MenuInflater inflater) {
        super.onCreateOptionsMenu(menu, inflater);
        menu.clear();
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item.getItemId() == android.R.id.home) {
            SettingsNavigationFactory.createSettingsNavigation(requireActivity())
                    .finishCurrentSettings(this);
            return true;
        }

        return false;
    }

    @Override
    public void onSaveInstanceState(Bundle outState) {
        mPrivacyGuideMetricsDelegate.saveState(outState);
        super.onSaveInstanceState(outState);
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    private boolean shouldHandleBackPress() {
        return mViewHolder != null && mViewHolder.mViewPager.getCurrentItem() > 0;
    }

    /**
     * Syncs the back press callback with the current step. The callback is only enabled while there
     * is a previous step to return to; otherwise back is left to the host so that it can close the
     * guide.
     */
    private void updateBackPressState() {
        // Defensive: the callback is created in onCreate(), which precedes every caller below.
        if (mOnBackPressedCallback == null) {
            return;
        }
        mOnBackPressedCallback.setEnabled(shouldHandleBackPress());
    }

    @Initializer
    public void setBottomSheetControllerSupplier(
            OneshotSupplier<BottomSheetController> bottomSheetControllerSupplier) {
        mBottomSheetControllerSupplier = bottomSheetControllerSupplier;
    }

    void setPrivacyGuideMetricsDelegateForTesting(
            PrivacyGuideMetricsDelegate privacyGuideMetricsDelegate) {
        var oldValue = mPrivacyGuideMetricsDelegate;
        mPrivacyGuideMetricsDelegate = privacyGuideMetricsDelegate;
        ResettersForTesting.register(() -> mPrivacyGuideMetricsDelegate = oldValue);
    }

    boolean isViewPagerIdleForTesting() {
        return mViewHolder != null
                && mViewHolder.mViewPager.getScrollState() == ViewPager2.SCROLL_STATE_IDLE;
    }

    boolean hasViewHolderForTesting() {
        return mViewHolder != null;
    }

    @Nullable OnPageChangeCallback getOnPageChangeCallbackForTesting() {
        return mViewHolder != null ? mViewHolder.mOnPageChangeCallback : null;
    }

    @Initializer
    @Override
    public void setProfile(Profile profile) {
        mProfile = profile;
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    private static final class ViewHolder {
        final View mView;
        final ViewPager2 mViewPager;
        final PrivacyGuidePagerAdapter mPagerAdapter;
        final TabLayout mTabLayout;
        final ButtonCompat mStartButton;
        final ButtonCompat mNextButton;
        final ButtonCompat mBackButton;
        final ButtonCompat mFinishButton;
        final ButtonCompat mDoneButton;
        final NavbarVisibilityDelegate mNavbarVisibilityDelegate;
        final OnPageChangeCallback mOnPageChangeCallback;
        final TabLayoutMediator mTabLayoutMediator;

        ViewHolder(
                PrivacyGuideFragment fragment,
                View view,
                PrivacyGuidePagerAdapter pagerAdapter,
                OnPageChangeCallback onPageChangeCallback) {
            mView = view;
            View mainContentView = mView.findViewById(R.id.main_content);
            mainContentView.setBackgroundResource(R.drawable.privacy_guide_containment_background);

            mViewPager = mView.findViewById(R.id.review_viewpager);
            mPagerAdapter = pagerAdapter;
            mNavbarVisibilityDelegate = new NavbarVisibilityDelegate(mPagerAdapter.getItemCount());
            mViewPager.setAdapter(mPagerAdapter);
            mViewPager.setPageTransformer(new PrivacyGuidePageTransformer());
            mViewPager.setUserInputEnabled(false);

            // Workaround for ViewPager2 bug: https://issuetracker.google.com/issues/284429851.
            for (int i = 0; i < mViewPager.getChildCount(); i++) {
                var child = mViewPager.getChildAt(i);
                if (child instanceof RecyclerView) {
                    child.setFocusable(false);
                }
            }

            mOnPageChangeCallback = onPageChangeCallback;

            mTabLayout = mView.findViewById(R.id.tab_layout);
            mTabLayout.setFocusable(false);
            mTabLayoutMediator =
                    new TabLayoutMediator(
                            mTabLayout,
                            mViewPager,
                            (tab, position) -> {
                                tab.view.setFocusable(false);
                                tab.view.setClickable(false);
                                tab.view.setImportantForAccessibility(
                                        View.IMPORTANT_FOR_ACCESSIBILITY_NO);
                                if (position == 0 || position == pagerAdapter.getItemCount() - 1) {
                                    tab.view.setVisibility(View.GONE);
                                }
                            });

            mStartButton = mView.findViewById(R.id.start_button);
            mStartButton.setOnClickListener((View v) -> fragment.nextStep());

            mNextButton = mView.findViewById(R.id.next_button);
            mNextButton.setOnClickListener((View v) -> fragment.nextStep());

            mBackButton = mView.findViewById(R.id.back_button);
            mBackButton.setOnClickListener((View v) -> fragment.previousStep());

            mFinishButton = mView.findViewById(R.id.finish_button);
            mFinishButton.setOnClickListener((View v) -> fragment.nextStep());

            mDoneButton = mView.findViewById(R.id.done_button);
            mDoneButton.setOnClickListener(
                    (View v) -> {
                        PrivacyGuideMetricsDelegate.recordMetricsForDoneButton();
                        SettingsNavigationFactory.createSettingsNavigation(
                                        fragment.requireActivity())
                                .finishCurrentSettings(fragment);
                    });

            mViewPager.registerOnPageChangeCallback(mOnPageChangeCallback);
            mTabLayoutMediator.attach();
        }

        void destroy() {
            mTabLayoutMediator.detach();
            mViewPager.unregisterOnPageChangeCallback(mOnPageChangeCallback);
        }
    }
}
