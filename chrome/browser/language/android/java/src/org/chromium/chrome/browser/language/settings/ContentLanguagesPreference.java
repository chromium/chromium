// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.language.settings;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.components.browser_ui.widget.ListItemBuilder.buildSimpleMenuItem;

import android.content.Context;
import android.content.res.Resources;
import android.util.AttributeSet;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.annotation.VisibleForTesting;
import androidx.preference.Preference;
import androidx.preference.PreferenceViewHolder;
import androidx.recyclerview.widget.DividerItemDecoration;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.ViewHolder;

import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.language.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.browser_ui.widget.TintedDrawable;
import org.chromium.components.prefs.PrefService;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.SimpleModalDialogController;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/** A preference that displays the current accept language list. */
@NullMarked
public class ContentLanguagesPreference extends Preference {
    @VisibleForTesting
    static class LanguageListAdapter extends LanguageListBaseAdapter
            implements LanguagesManager.AcceptLanguageObserver {
        private final Context mContext;
        private final PrefService mPrefService;

        /**
         * The instance this adapter observes. Reads and writes go through it rather than through
         * {@link LanguagesManager#getForProfile}: {@link LanguagesManager#recycle()}, called when
         * any language settings page is detached, drops the cached instance, and a write through a
         * new one would not notify this adapter.
         */
        private final LanguagesManager mLanguagesManager;

        private final Supplier<@Nullable ModalDialogManager> mModalDialogManagerSupplier;
        private final @ModalDialogType int mDialogType;

        private Set<String> mForcedLanguages = Collections.emptySet();
        private int mForcedItemCount;
        private @Nullable PropertyModel mManagedDialogModel;

        LanguageListAdapter(
                Context context,
                Profile profile,
                PrefService prefService,
                LanguagesManager languagesManager,
                Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
                @ModalDialogType int dialogType) {
            super(context, profile);
            mContext = context;
            mPrefService = prefService;
            mLanguagesManager = languagesManager;
            mModalDialogManagerSupplier = modalDialogManagerSupplier;
            mDialogType = dialogType;
        }

        @Override
        protected boolean isForcedLanguage(LanguageItem item) {
            return mForcedLanguages.contains(item.getCode());
        }

        @Override
        protected int getForcedItemCount() {
            return mForcedItemCount;
        }

        @VisibleForTesting
        ModelList buildMenuItems(LanguageItem info, int position) {
            ModelList menuItems = new ModelList();
            boolean isForced = isForcedLanguage(info);

            // Show "Offer to translate" option if "Chrome Translate" is enabled and
            // the detailed languages settings page is not active.
            if (mPrefService.getBoolean(Pref.OFFER_TRANSLATE_ENABLED)
                    && !ChromeFeatureList.isEnabled(ChromeFeatureList.DETAILED_LANGUAGE_SETTINGS)) {
                // Set this row checked if the language is unblocked.
                boolean enabled = info.isTranslateSupported();
                @DrawableRes
                int endIconRes =
                        TranslateBridge.isBlockedLanguage(getProfile(), info.getCode())
                                ? Resources.ID_NULL
                                : R.drawable.ic_check_googblue_24dp;
                ListItem item =
                        new ListItemBuilder()
                                .withTitleRes(R.string.languages_item_option_offer_to_translate)
                                .withEndIconRes(endIconRes)
                                .withEnabled(enabled)
                                .build();
                item.model.set(
                        ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID,
                        R.color.default_icon_color_accent1_tint_list);

                // Add checked icon at the end.
                menuItems.add(item);
            }

            int languageCount = getItemCount();
            // Enable "Remove" when there are multiple accept languages; clicking "Remove" on a
            // policy-forced language shows the managed-language dialog instead of removing it.
            menuItems.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.remove)
                            .withEnabled(languageCount > 1)
                            .build());

            // Add movement options even if not in accessibility mode https://crbug.com/40909332.
            // Forced languages cannot be reordered, and unforced languages cannot be moved above
            // forced languages.
            if (!isForced) {
                // Add "Move to top" and "Move up" menu when it's not the first unforced one.
                if (position > getForcedItemCount()) {
                    menuItems.add(buildSimpleMenuItem(R.string.menu_item_move_to_top));
                    menuItems.add(buildSimpleMenuItem(R.string.menu_item_move_up));
                }

                // Add "Move down" menu when it's not the last one.
                if (position < (languageCount - 1)) {
                    menuItems.add(buildSimpleMenuItem(R.string.menu_item_move_down));
                }
            }

            return menuItems;
        }

        @Override
        public void onBindViewHolder(ViewHolder holder, int position) {
            super.onBindViewHolder(holder, position);

            final LanguageItem info = getItemByPosition(position);

            showDragIndicatorInRow((LanguageRowViewHolder) holder, isForcedLanguage(info));
            ModelList menuItems = buildMenuItems(info, position);

            ListMenu.Delegate delegate = (model, view) -> onMenuItemSelected(model, info, position);
            ((LanguageRowViewHolder) holder)
                    .setMenuButtonDelegate(
                            () -> {
                                LanguagesManager.recordImpression(
                                        LanguagesManager.LanguageSettingsPageType
                                                .LANGUAGE_OVERFLOW_MENU_OPENED);
                                return BrowserUiListMenuUtils.getBasicListMenu(
                                        mContext, menuItems, delegate);
                            });
        }

        @VisibleForTesting
        void onMenuItemSelected(PropertyModel model, LanguageItem info, int position) {
            int textId = model.get(ListMenuItemProperties.TITLE_ID);
            if (textId == R.string.languages_item_option_offer_to_translate) {
                // Toggle current blocked state of this language.
                boolean state = model.get(ListMenuItemProperties.END_ICON_ID) == 0;
                TranslateBridge.setLanguageBlockedState(getProfile(), info.getCode(), !state);
                LanguagesManager.recordAction(
                        state
                                ? LanguagesManager.LanguageSettingsActionType
                                        .ENABLE_TRANSLATE_FOR_SINGLE_LANGUAGE
                                : LanguagesManager.LanguageSettingsActionType
                                        .DISABLE_TRANSLATE_FOR_SINGLE_LANGUAGE);
            } else if (textId == R.string.remove) {
                if (isForcedLanguage(info)) {
                    showManagedLanguageDialog();
                    return;
                }
                mLanguagesManager.removeFromAcceptLanguages(info.getCode());
                LanguagesManager.recordAction(
                        LanguagesManager.LanguageSettingsActionType.LANGUAGE_REMOVED);
                return;
            } else if (textId == R.string.menu_item_move_up) {
                mLanguagesManager.moveLanguagePosition(info.getCode(), -1, true);
            } else if (textId == R.string.menu_item_move_down) {
                mLanguagesManager.moveLanguagePosition(info.getCode(), 1, true);
            } else if (textId == R.string.menu_item_move_to_top) {
                mLanguagesManager.moveLanguagePosition(info.getCode(), -position, true);
            }
            // Re-generate list items.
            notifyDataSetChanged();
        }

        private void showManagedLanguageDialog() {
            if (mManagedDialogModel != null) return;
            ModalDialogManager modalDialogManager =
                    assertNonNull(mModalDialogManagerSupplier.get());

            SimpleModalDialogController controller =
                    new SimpleModalDialogController(
                            modalDialogManager, (dismissalCause) -> mManagedDialogModel = null);
            String body = mContext.getString(R.string.settings_languages_managed_dialog_body);
            PropertyModel model =
                    new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                            .with(ModalDialogProperties.CONTROLLER, controller)
                            .with(
                                    ModalDialogProperties.TITLE,
                                    mContext.getResources(),
                                    R.string.settings_languages_managed_dialog_title)
                            .with(ModalDialogProperties.TITLE_ICON, mContext, R.drawable.ic_domain)
                            .with(
                                    ModalDialogProperties.MESSAGE_PARAGRAPHS,
                                    new ArrayList<>(Collections.singletonList(body)))
                            .with(
                                    ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                    mContext.getResources(),
                                    R.string.ok)
                            .with(
                                    ModalDialogProperties.BUTTON_STYLES,
                                    ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NO_NEGATIVE)
                            .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                            .build();
            mManagedDialogModel = model;
            modalDialogManager.showDialog(model, mDialogType);
        }

        void destroy() {
            if (mManagedDialogModel == null) return;
            PropertyModel dialogModel = mManagedDialogModel;
            mManagedDialogModel = null;
            ModalDialogManager modalDialogManager = mModalDialogManagerSupplier.get();
            if (modalDialogManager != null) {
                modalDialogManager.dismissDialog(
                        dialogModel, DialogDismissalCause.ACTIVITY_DESTROYED);
            }
        }

        @Override
        public void onDataUpdated() {
            // Read items before forced codes so any synchronous ACCEPT_LANGUAGES update during
            // native initialization cannot leave cached state stale.
            List<LanguageItem> languages = mLanguagesManager.getUserAcceptLanguageItems();
            Set<String> forcedLanguages = mLanguagesManager.getForcedLanguageCodes();
            int forcedCount = 0;
            for (LanguageItem item : languages) {
                if (forcedLanguages.contains(item.getCode())) {
                    forcedCount++;
                }
            }
            mForcedLanguages = forcedLanguages;
            mForcedItemCount = forcedCount;

            if (mRecyclerView != null) {
                if (mDragStateDelegate.getDragActive()) {
                    enableDrag();
                } else {
                    disableDrag();
                }
            }
            setDisplayedLanguages(languages);
        }
    }

    private @Nullable TextView mAddLanguageButton;
    private @Nullable RecyclerView mRecyclerView;
    private LanguageListAdapter mAdapter;
    private SelectLanguageFragment.Launcher mLauncher;
    private LanguagesManager mLanguagesManager;

    public ContentLanguagesPreference(Context context, AttributeSet attrs) {
        super(context, attrs);
        setSelectable(false);
    }

    /**
     * Initialize the dependencies for the ContentLanguagesPreference.
     *
     * <p>Preference's host fragment should call this in its onCreate().
     *
     * @param launcher a launcher for SelectLanguageFragment.
     * @param profile The current {@link Profile} for this session.
     * @param prefService Allows accessing the contextually appropriate prefs.
     * @param modalDialogManagerSupplier Supplier for the {@link ModalDialogManager}.
     * @param dialogType The {@link ModalDialogType} for dialogs opened from this preference.
     */
    @Initializer
    void initialize(
            SelectLanguageFragment.Launcher launcher,
            Profile profile,
            PrefService prefService,
            Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
            @ModalDialogType int dialogType) {
        mLauncher = launcher;
        mLanguagesManager = LanguagesManager.getForProfile(profile);
        mAdapter =
                new LanguageListAdapter(
                        getContext(),
                        profile,
                        prefService,
                        mLanguagesManager,
                        modalDialogManagerSupplier,
                        dialogType);
    }

    @Override
    public void onBindViewHolder(PreferenceViewHolder holder) {
        super.onBindViewHolder(holder);

        assert mLauncher != null;
        assert mAdapter != null;

        mAddLanguageButton = (TextView) holder.findViewById(R.id.add_language);
        final TintedDrawable tintedDrawable =
                TintedDrawable.constructTintedDrawable(getContext(), R.drawable.plus);
        tintedDrawable.setTint(SemanticColorUtils.getDefaultControlColorActive(getContext()));
        mAddLanguageButton.setCompoundDrawablesRelativeWithIntrinsicBounds(
                tintedDrawable, null, null, null);
        mAddLanguageButton.setOnClickListener(
                view -> {
                    mLauncher.launchAddLanguage();
                });

        mRecyclerView = (RecyclerView) holder.findViewById(R.id.language_list);
        LinearLayoutManager layoutMangager = new LinearLayoutManager(getContext());
        mRecyclerView.setLayoutManager(layoutMangager);

        // If the RecyclerView is re-bound, adding item decoration a second time adds extra padding
        // and dividers. Only add the item decoration once.
        if (mRecyclerView.getItemDecorationCount() == 0) {
            mRecyclerView.addItemDecoration(
                    new DividerItemDecoration(getContext(), layoutMangager.getOrientation()));
        }

        // We do not want the RecyclerView to be announced by screen readers every time
        // the view is bound.
        if (mRecyclerView.getAdapter() != mAdapter) {
            mRecyclerView.setAdapter(mAdapter);
            mLanguagesManager.setAcceptLanguageObserver(mAdapter);
            // Initialize accept language list.
            mAdapter.onDataUpdated();
        }
    }

    /** Notify LanguageListAdapter of pref changes to update list items. */
    void notifyPrefChanged() {
        mAdapter.onDataUpdated();
    }

    /** Dismisses any open managed-language dialog when the host fragment detaches. */
    void destroy() {
        if (mAdapter != null) {
            mAdapter.destroy();
        }
    }
}
