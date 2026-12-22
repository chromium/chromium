// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import android.content.Context;
import android.content.res.Configuration;
import android.view.View;

import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.base.Callback;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ConfigurationChangedObserver;
import org.chromium.chrome.browser.tab.CurrentTabObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.optional_button.BaseButtonDataProvider;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData.ButtonSpec;
import org.chromium.chrome.browser.user_education.IphCommandBuilder;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.Objects;
import java.util.function.Supplier;

/** Defines a toolbar button to add the current web page to bookmarks. */
@NullMarked
public class AddToBookmarksToolbarButtonController extends BaseButtonDataProvider
        implements ConfigurationChangedObserver {
    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    private final Supplier<@Nullable TabBookmarker> mTabBookmarkerSupplier;
    private final Supplier<@Nullable Tracker> mTrackerSupplier;
    private final NullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    private final ButtonSpec mFilledButtonSpec;
    private final ButtonSpec mEmptyButtonSpec;
    private final Context mContext;
    private @Nullable BookmarkModel mObservedBookmarkModel;
    private CurrentTabObserver mCurrentTabObserver;
    private boolean mIsTablet;

    private final Callback<@Nullable BookmarkModel> mBookmarkModelSupplierObserver =
            new Callback<>() {
                @Override
                public void onResult(@Nullable BookmarkModel result) {
                    if (mObservedBookmarkModel != null) {
                        mObservedBookmarkModel.removeObserver(mBookmarkModelObserver);
                    }

                    mObservedBookmarkModel = result;
                    if (mObservedBookmarkModel != null) {
                        mObservedBookmarkModel.addObserver(mBookmarkModelObserver);
                    }
                }
            };

    private final BookmarkModelObserver mBookmarkModelObserver =
            new BookmarkModelObserver() {
                @Override
                public void bookmarkModelChanged() {
                    refreshBookmarkIcon();
                }
            };

    /**
     * Creates a new instance of {@code AddToBookmarksToolbarButtonController}
     *
     * @param activeTabSupplier Supplier for the current active tab.
     * @param context Android context, used to retrieve resources.
     * @param activityLifecycleDispatcher Dispatcher this controller registers with to observe
     *     activity lifecycle events, and unregisters from on destroy.
     * @param tabBookmarkerSupplier Supplier of a {@code TabBookmarker} instance.
     * @param trackerSupplier Supplier for the current profile tracker. Used for IPH.
     * @param bookmarkModelSupplier Supplier for bookmark model, used to observe for bookmark
     *     changes and checking if the current tab is bookmarked.
     */
    public AddToBookmarksToolbarButtonController(
            NullableObservableSupplier<Tab> activeTabSupplier,
            Context context,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            Supplier<@Nullable TabBookmarker> tabBookmarkerSupplier,
            Supplier<@Nullable Tracker> trackerSupplier,
            NullableObservableSupplier<BookmarkModel> bookmarkModelSupplier) {
        // By default use the empty star drawable with an "Add to bookmarks" description.
        super(
                activeTabSupplier,
                /* modalDialogManager= */ null,
                new ButtonSpec.Builder(
                                AppCompatResources.getDrawable(context, R.drawable.ic_star_24dp),
                                context.getString(R.string.accessibility_menu_bookmark),
                                /* supportsTinting= */ true)
                        .setButtonVariant(AdaptiveToolbarButtonVariant.ADD_TO_BOOKMARKS)
                        .build());
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mTabBookmarkerSupplier = tabBookmarkerSupplier;
        mTrackerSupplier = trackerSupplier;
        mContext = context;

        mIsTablet = DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext);

        mBookmarkModelSupplier = bookmarkModelSupplier;
        mActivityLifecycleDispatcher.register(this);
        mBookmarkModelSupplier.addSyncObserverAndPostIfNonNull(mBookmarkModelSupplierObserver);
        mCurrentTabObserver =
                new CurrentTabObserver(
                        activeTabSupplier,
                        new TabObserver() {
                            @Override
                            public void onUrlUpdated(Tab tab) {
                                refreshBookmarkIcon();
                            }
                        },
                        result -> refreshBookmarkIcon());

        mEmptyButtonSpec = mButtonData.getButtonSpec();
        // Create another ButtonSpec with a filled star icon and a "Edit bookmark" description.
        mFilledButtonSpec =
                new ButtonSpec.Builder(
                                AppCompatResources.getDrawable(
                                        context, R.drawable.ic_star_filled_24dp),
                                context.getString(R.string.menu_edit_bookmark),
                                /* supportsTinting= */ true)
                        .setOnClickListener(this)
                        .setButtonVariant(AdaptiveToolbarButtonVariant.ADD_TO_BOOKMARKS)
                        .build();
    }

    private void refreshBookmarkIcon() {
        if (mIsTablet) return;
        Tab activeTab = mActiveTabSupplier.get();
        if (activeTab == null) return;
        BookmarkModel bookmarkModel = mBookmarkModelSupplier.get();
        if (bookmarkModel == null || !bookmarkModel.isBookmarkModelLoaded()) {
            return;
        }

        boolean isCurrentTabBookmarked = bookmarkModel.hasBookmarkIdForTab(activeTab);
        ButtonSpec buttonSpecForCurrentTab =
                isCurrentTabBookmarked ? mFilledButtonSpec : mEmptyButtonSpec;
        if (!Objects.equals(mButtonData.getButtonSpec(), buttonSpecForCurrentTab)) {
            mButtonData.setButtonSpec(buttonSpecForCurrentTab);
            notifyObservers(mButtonData.canShow());
        }
    }

    @Override
    protected boolean shouldShowButton(@Nullable Tab tab) {
        if (mIsTablet) return false;

        return super.shouldShowButton(tab);
    }

    @Override
    protected IphCommandBuilder getIphCommandBuilder(Tab tab) {
        return new IphCommandBuilder(
                tab.getContext().getResources(),
                FeatureConstants
                        .ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_ADD_TO_BOOKMARKS_FEATURE,
                /* stringId= */ R.string.adaptive_toolbar_button_add_to_bookmarks_iph,
                /* accessibilityStringId= */ R.string.adaptive_toolbar_button_add_to_bookmarks_iph);
    }

    @Override
    public void onConfigurationChanged(Configuration configuration) {
        boolean isTablet = DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext);
        if (mIsTablet == isTablet) {
            return;
        }
        mIsTablet = isTablet;

        mButtonData.setCanShow(shouldShowButton(mActiveTabSupplier.get()));
        if (!mIsTablet) {
            refreshBookmarkIcon();
        }
    }

    @Override
    public void onClick(View view) {
        var tabBookmarker = mTabBookmarkerSupplier.get();
        Tab activeTab = mActiveTabSupplier.get();
        if (tabBookmarker == null || activeTab == null) return;

        Tracker tracker = mTrackerSupplier.get();
        if (tracker != null) {
            tracker.notifyEvent(
                    EventConstants.ADAPTIVE_TOOLBAR_CUSTOMIZATION_ADD_TO_BOOKMARKS_OPENED);
        }

        RecordUserAction.record("MobileTopToolbarAddToBookmarksButton");
        tabBookmarker.addOrEditBookmark(activeTab, view);
    }

    @Override
    @SuppressWarnings("NullAway")
    public void destroy() {
        if (mObservedBookmarkModel != null) {
            mObservedBookmarkModel.removeObserver(mBookmarkModelObserver);
            mObservedBookmarkModel = null;
        }

        mBookmarkModelSupplier.removeObserver(mBookmarkModelSupplierObserver);

        if (mCurrentTabObserver != null) {
            mCurrentTabObserver.destroy();
            mCurrentTabObserver = null;
        }

        if (mActivityLifecycleDispatcher != null) {
            mActivityLifecycleDispatcher.unregister(this);
        }

        super.destroy();
    }
}
