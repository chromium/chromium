// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import static androidx.annotation.VisibleForTesting.PRIVATE;

import static org.chromium.base.CallbackUtils.emptyRunnable;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.os.Handler;
import android.text.Editable;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.transition.ChangeBounds;
import android.transition.Fade;
import android.transition.Transition;
import android.transition.TransitionInflater;
import android.transition.TransitionListenerAdapter;
import android.transition.TransitionManager;
import android.transition.TransitionSet;
import android.view.Gravity;
import android.view.LayoutInflater;
import android.view.Menu;
import android.view.MenuItem;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;
import android.view.ViewTreeObserver.OnGlobalLayoutListener;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.DimenRes;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.widget.ActionMenuView;
import androidx.appcompat.widget.Toolbar;
import androidx.appcompat.widget.TooltipCompat;
import androidx.core.content.ContextCompat;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.preference.PreferenceFragmentCompat;
import androidx.preference.PreferenceGroup.PreferencePositionCallback;
import androidx.recyclerview.widget.RecyclerView;
import androidx.slidingpanelayout.widget.SlidingPaneLayout;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.accessibility.settings.ChromeAccessibilitySettingsDelegate;
import org.chromium.chrome.browser.crash.ChromePureJavaExceptionReporter;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherImpl;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.MultiColumnSettings;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsContainmentHelper;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsMenuHelper;
import org.chromium.chrome.browser.site_settings.ChromeSiteSettingsDelegate;
import org.chromium.components.browser_ui.accessibility.AccessibilitySettings;
import org.chromium.components.browser_ui.settings.search.SearchIndexProvider;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData.SearchResults;
import org.chromium.components.browser_ui.site_settings.SiteSettings;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.util.ToolbarUtils;
import org.chromium.components.browser_ui.widget.displaystyle.UiConfig;
import org.chromium.ui.UiUtils;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.lang.reflect.Constructor;
import java.lang.reflect.InvocationTargetException;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.BooleanSupplier;

/** The coordinator of search in Settings. TODO(jinsukkim): Build a proper MVC structure. */
@NullMarked
public class SettingsSearchCoordinator
        implements MultiColumnSettings.Observer, AccessibilityState.Listener {
    private static final String TAG = "SettingsSearch";

    public static final String RESULT_BACKSTACK = MainSettings.RESULT_BACKSTACK;
    public static final String RESULT_FRAGMENT = "search_result_fragment";
    public static final String EMPTY_FRAGMENT = "empty_fragment";

    private static final String KEY_FRAGMENT_STATE = "FragmentState";
    private static final String KEY_PANE_OPENED_BY_SEARCH = "PaneOpenedBySearch";
    private static final String KEY_QUERY = "Query";
    private static final String KEY_SELECTION_START = "SelectionStart";
    private static final String KEY_SELECTION_END = "SelectionEnd";
    private static final String KEY_FIRST_UI_ENTERED = "FirstUiEntered";
    private static final String KEY_RESULT_RETURNED = "ResultReturned";
    private static final String KEY_EXIT_REASON_LOGGED = "ExitReasonLogged";

    private final FragmentActivity mActivity;
    private final Toolbar mActionBar;
    private final BooleanSupplier mUseMultiColumnSupplier;
    private final MultiColumnSettings mMultiColumnSettings;
    private final SettingsContainmentHelper mContainmentHelper;
    private final Handler mHandler = new Handler();
    private final Profile mProfile;
    private final Callback<Integer> mUpdateFirstVisibleTitle;
    private final MonotonicObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final boolean mShownInTab;
    private final RecyclerView.OnScrollListener mListScrollListener =
            new RecyclerView.OnScrollListener() {
                @Override
                public void onScrolled(RecyclerView recyclerView, int dx, int dy) {
                    updateCollapsedStateFromList();
                }

                @Override
                public void onScrollStateChanged(RecyclerView recyclerView, int newState) {
                    if (newState == RecyclerView.SCROLL_STATE_IDLE) {
                        maybeSnapSearchHeader(recyclerView);
                    }
                }
            };

    private @Nullable Runnable mSearchRunnable;

    // States for search operation. These states are managed to go back and forth between viewing
    // the search results and browsing result fragments. We perform some UI tasks such as
    // initializing search widget UI, creating/restoring fragments as the state changes.
    //
    // FS_SETTINGS: Basic state browsing through setting fragments/preferences
    // FS_SEARCH: In search UI, entering queries and performing search
    // FS_RESULTS: After tapping one of the search results, navigating through them
    @VisibleForTesting(otherwise = PRIVATE)
    public static final int FS_SETTINGS = 0;

    @VisibleForTesting(otherwise = PRIVATE)
    public static final int FS_SEARCH = 1;

    @VisibleForTesting(otherwise = PRIVATE)
    public static final int FS_RESULTS = 2;

    private int mFragmentState;

    // Whether the detailed pane was slided open (therefore came into view over header pane) when
    // entering search mode. The pane needs opening in single-column mode viewing main settings
    // in header pane, so that the results fragment can always be shown in the detail one.
    private boolean mPaneOpenedBySearch;

    // True if multiple-column Fragment is enabled, and dual-column mode is on. Both the window
    // width and the feature flag condition should be met.
    private boolean mUseMultiColumn;

    private @Nullable OnBackPressedCallback mBackActionCallback;

    // Set to {@code true} after queries are entered. Used to conditionally clear up the screen.
    private boolean mQueryEntered;

    // True while local search (language, site settings) UI is enabled, so that settings search
    // should remain hidden across configuration changes.
    private boolean mSuppressUi;

    // Whether destroy() has been called on this object.
    private boolean mIsDestroyed;

    // True once the search box margins in single-column layout are initialized.
    private boolean mSingleColumnWidthInitialized;

    // True while the single-column search box Fade/ChangeBounds transition is running and its click
    // listener is temporarily disabled.
    private boolean mIsSearchBoxTransitioning;

    // Latest sliding pane state reported by MultiColumnSettings.
    private @MultiColumnSettings.SlideState int mSlideState = MultiColumnSettings.SlideState.CLOSED;

    // Toolbar search lens button shown in single-column MainSettings when the search bar is
    // scrolled completely out of view behind the toolbar, its intended visibility state, and
    // its fade transition.
    private @Nullable View mSearchLensButton;
    private boolean mSearchLensButtonVisible;
    private @Nullable Transition mSearchLensButtonFadeTransition;

    // True when the single-column search box is fully collapsed behind the toolbar and the
    // toolbar search lens button is shown in its place.
    private boolean mSearchBoxCollapsed;

    private @Nullable MainSettings mObservedMainSettings;
    private @Nullable RecyclerView mObservedList;

    // Used for histogram that logs the user behavior for search.
    // LINT.IfChange(ExitReason)
    @IntDef({
        ExitReason.CLICKED_RESULT,
        ExitReason.ABANDONED_RESULTS,
        ExitReason.ABANDONED_NORESULTS,
        ExitReason.COUNT
    })
    public @interface ExitReason {
        int CLICKED_RESULT = 0;
        int ABANDONED_RESULTS = 1;
        int ABANDONED_NORESULTS = 2;
        int COUNT = 3;
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/settings/enums.xml:SettingsSearchExitReason)

    // Flags for metrics:
    // Whether the search UI is entered for the first time for the current settings activity
    // session. Used to record the event a user ever entered search since the settings is opened.
    private boolean mFirstUiEntered = true;

    // Whether the last search returns non-zero results.
    private boolean mResultReturned;

    // Whether the ExitReason histogram was already logged for a given query session, to avoid
    // double logging when exiting search.
    private boolean mExitReasonLogged;

    // Interface to communite with search backend and receive results asynchronously.
    public interface SearchCallback {
        /**
         * Invoked when the search results is available.
         *
         * @param results {@link SearchResults} containing the results.
         */
        void onSearchResults(SearchResults results);
    }

    /**
     * @param activity {@link SettingsActivity} object
     * @param actionBar The settings toolbar that hosts the search box and Lens button.
     * @param useMultiColumnSupplier Supplier telling us whether the multi-column mode is on
     * @param multiColumnSettings {@link MultiColumnSettings} Fragment.
     * @param containmentHelper Helper for containment styling and preference highlighting.
     * @param profile User profile object.
     * @param updateFirstVisibleTitle Callback used to set the first visible one of the titles. See
     *     {@link MultiColumnSettings#mFirstVisibleTitleIndex}.
     * @param modalDialogManagerSupplier Supplier of the {@link ModalDialogManager} used when
     *     opening search results.
     * @param shownInTab Whether settings is shown in a browser tab rather than standalone {@link
     *     SettingsActivity}.
     */
    public SettingsSearchCoordinator(
            FragmentActivity activity,
            Toolbar actionBar,
            BooleanSupplier useMultiColumnSupplier,
            MultiColumnSettings multiColumnSettings,
            SettingsContainmentHelper containmentHelper,
            Profile profile,
            Callback<Integer> updateFirstVisibleTitle,
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            boolean shownInTab) {
        AccessibilityState.addListener(this);

        mActivity = activity;
        mActionBar = actionBar;
        mUseMultiColumnSupplier = useMultiColumnSupplier;
        mMultiColumnSettings = multiColumnSettings;
        setFragmentState(FS_SETTINGS);
        mContainmentHelper = containmentHelper;
        mProfile = profile;
        mUpdateFirstVisibleTitle = updateFirstVisibleTitle;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mShownInTab = shownInTab;
    }

    /** Finds a view and assumes that it exists. */
    @SuppressWarnings("unchecked")
    private <T extends View> T requireViewById(int id) {
        return assumeNonNull(findViewById(id));
    }

    /**
     * Finds a view within the settings view hierarchy. Necessary for settings in a tab because
     * multiple settings tab may be open under the same ChromeTabbedActivity. Also needed for lazy
     * closing of settings tabs, where the user might open a settings tab before the old one is
     * completely torn down.
     *
     * <p>Falls back to searching the current activity if the view isn't found in the settings view
     * hierarchy.
     */
    @SuppressWarnings("unchecked")
    @VisibleForTesting(otherwise = PRIVATE)
    @Nullable <T extends View> T findViewById(int id) {
        // Preference header and detail panes (e.g. R.id.preferences_header) are hosted
        // inside MultiColumnSettings, which is not in mActionBar's direct ancestor tree.
        if (mMultiColumnSettings.getView() != null) {
            T view = (T) mMultiColumnSettings.getView().findViewById(id);
            if (view != null) return view;
        }
        if (mActionBar.getRootView() != null) {
            View parent = mActionBar;
            while (parent.getParent() != null && parent.getParent() instanceof View p) {
                if (p.getId() == R.id.settings_activity) {
                    T view = (T) p.findViewById(id);
                    if (view != null) return view;
                    break;
                }
                parent = p;
            }
            T view = (T) mActionBar.getRootView().findViewById(id);
            if (view != null) return view;
        }
        return (T) mActivity.findViewById(id);
    }

    /** Initializes search UI, sets up listeners, backpress action handler, etc. */
    @Initializer
    public void initializeSearchUi(@Nullable Bundle savedState) {
        mUseMultiColumn = mUseMultiColumnSupplier.getAsBoolean();
        // AppBarLayout(app_bar_layout)
        //         +-- FrameLayout
        //         |       +----- MaterialToolbar(action_bar)
        //         |                  +------ homeButton (back)
        //         |                  +------ searchBox (dual-column)
        //         |                  +------ searchQuery
        //         |                  +------ help/menuButton
        //         +--- searchBox (single-column, hidden when SettingsSearchCollapsibleSearchBox is
        //              enabled; the search bar is then MainSettings' PREF_SEARCH_HEADER list row)
        ViewGroup appBar = requireViewById(R.id.app_bar_layout);
        // Update the search bar width whenever the app bar layout width changes (e.g. when the
        // side panel is opened/closed).
        appBar.addOnLayoutChangeListener(
                (view, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                    int currentWidth = right - left;
                    if (currentWidth <= 0) return;
                    boolean useMultiColumn = mUseMultiColumnSupplier.getAsBoolean();
                    // If the column mode changed (e.g. switching between single and multi-column
                    // layouts), notify configuration change to perform layout transfers.
                    if (useMultiColumn != mUseMultiColumn) {
                        onConfigurationChangedInternal();
                    } else if (mUseMultiColumn) {
                        if (currentWidth != oldRight - oldLeft) {
                            updateSearchUiWidth();
                        }
                    } else {
                        // In single-column mode, ensure search box margins match the new
                        // container width.
                        updateSingleColumnSearchUiWidth(currentWidth);
                    }
                });
        ViewGroup searchBoxParent = mUseMultiColumn ? mActionBar : appBar;
        LayoutInflater.from(mActivity).inflate(R.layout.settings_search_box, searchBoxParent, true);
        LayoutInflater.from(mActivity).inflate(R.layout.settings_search_query, mActionBar, true);
        if (isCollapsibleSearchBoxEnabled()) {
            LayoutInflater.from(mActivity)
                    .inflate(R.layout.settings_search_lens_button, mActionBar, true);
            mSearchLensButton = mActionBar.requireViewById(R.id.search_lens_button);
            mSearchLensButton.setOnClickListener(
                    v -> {
                        if (mSearchLensButtonVisible) onClickSearchBox(v);
                    });
        }
        View searchBox = requireViewById(R.id.search_box);
        setSearchBoxVerticalMargin(searchBox, mUseMultiColumn);
        searchBox.setOnClickListener(this::onClickSearchBox);
        View searchIcon = searchBox.requireViewById(R.id.search_icon);
        searchIcon.setOnClickListener(this::onClickSearchBox);
        searchIcon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        TooltipCompat.setTooltipText(
                searchIcon, mActivity.getString(R.string.search_in_settings_hint));
        if (shouldAutoFocusSearchBox()) {
            searchBox.setFocusable(true);
            searchBox.setFocusableInTouchMode(true);
            int touchSlop = ViewConfiguration.get(mActivity).getScaledTouchSlop();
            // In touch mode, Android's View.onTouchEvent consumes the first tap on an unfocused
            // focusableInTouchMode view to take focus, skipping performClick(). Trigger click
            // on ACTION_UP within touch slop when unfocused so a single tap opens search.
            searchBox.setOnTouchListener(
                    new View.OnTouchListener() {
                        private float mDownX;
                        private float mDownY;

                        @Override
                        public boolean onTouch(View v, MotionEvent event) {
                            switch (event.getAction()) {
                                case MotionEvent.ACTION_DOWN -> {
                                    mDownX = event.getX();
                                    mDownY = event.getY();
                                }
                                case MotionEvent.ACTION_UP -> {
                                    if (!v.isFocused()) {
                                        float deltaX = Math.abs(event.getX() - mDownX);
                                        float deltaY = Math.abs(event.getY() - mDownY);
                                        if (deltaX <= touchSlop && deltaY <= touchSlop) {
                                            v.performClick();
                                            return true;
                                        }
                                    }
                                }
                            }
                            return false;
                        }
                    });
            searchBox.addOnAttachStateChangeListener(
                    new View.OnAttachStateChangeListener() {
                        @Override
                        public void onViewAttachedToWindow(View v) {
                            requestAccessibilityFocus(getSingleColumnFocusTarget(v));
                        }

                        @Override
                        public void onViewDetachedFromWindow(View v) {}
                    });
        }

        View query = requireViewById(R.id.search_query_container);
        Drawable bg = ContextCompat.getDrawable(mActivity, R.drawable.pill_background);
        int tint = SemanticColorUtils.getSettingsContainerBackgroundColor(mActivity);
        bg.setTint(tint);
        searchBox.setBackground(bg);
        query.setBackground(bg);
        mHandler.post(this::initializeMultiColumnSearchUi);

        EditText queryEdit = requireViewById(R.id.search_query);
        setUpQueryEdit(queryEdit);
        View backToSettings = requireViewById(R.id.back_arrow_icon);
        backToSettings.setOnClickListener(v -> handleBackAction());
        TooltipCompat.setTooltipText(backToSettings, mActivity.getString(R.string.back));
        mBackActionCallback =
                new OnBackPressedCallback(false) {
                    @Override
                    public void handleOnBackPressed() {
                        handleBackAction();
                    }
                };
        mActivity.getOnBackPressedDispatcher().addCallback(mActivity, mBackActionCallback);
        View clearText = query.requireViewById(R.id.clear_text);
        clearText.setOnClickListener(v -> clearQueryText());
        TooltipCompat.setTooltipText(
                clearText, mActivity.getString(R.string.search_in_settings_clear_query));
        if (savedState != null) {
            int state = savedState.getInt(KEY_FRAGMENT_STATE);
            if (state == FS_SEARCH || state == FS_RESULTS) {
                enterSearchState(/* isRestored= */ true);
                if (state == FS_RESULTS) enterResultState();
                String queryText = savedState.getString(KEY_QUERY);
                if (!TextUtils.isEmpty(queryText)) {
                    queryEdit.setText(queryText);
                    int selectionStart = savedState.getInt(KEY_SELECTION_START);
                    int selectionEnd = savedState.getInt(KEY_SELECTION_END);
                    queryEdit.setSelection(selectionStart, selectionEnd);
                }
                restoreFragmentState();
            }
            mPaneOpenedBySearch = savedState.getBoolean(KEY_PANE_OPENED_BY_SEARCH);
            mFirstUiEntered = savedState.getBoolean(KEY_FIRST_UI_ENTERED);
            mResultReturned = savedState.getBoolean(KEY_RESULT_RETURNED);
            mExitReasonLogged = savedState.getBoolean(KEY_EXIT_REASON_LOGGED);
            mHandler.post(() -> showTitleTextView(true));
        }
        mHandler.post(this::restoreRecentSearches);
    }

    private void showTitleTextView(boolean show) {
        Toolbar actionBar = requireViewById(R.id.action_bar);
        assumeNonNull(ToolbarUtils.getTitleTextView(actionBar))
                .setVisibility(show ? View.VISIBLE : View.GONE);
    }

    private void onClickSearchBox(@Nullable View view) {
        // Entering search is asynchronous (clearFragmentWithCallback() commits the empty/recent
        // fragment later and the detail pane animates open), so ignore repeated taps.
        if (mFragmentState != FS_SETTINGS) return;

        RecordHistogram.recordBooleanHistogram("Settings.Search.UiOpened", true);
        if (mFirstUiEntered) {
            RecordHistogram.recordBooleanHistogram("Settings.Search.UiOpenedPerSession", true);
            mFirstUiEntered = false;
        }

        enterSearchState(/* isRestored= */ false);
    }

    private void restoreFragmentState() {
        var fm = assumeNonNull(getSettingsFragmentManager());
        var emptyFragment = (EmptyFragment) fm.findFragmentByTag(EMPTY_FRAGMENT);
        if (emptyFragment != null) emptyFragment.setOpenHelpCenter(this::openHelpCenter);

        var fragment = (SearchResultsPreferenceFragment) fm.findFragmentByTag(RESULT_FRAGMENT);
        if (fragment != null) {
            fragment.setSelectedCallback(this::onResultSelected);
            if (fragment instanceof RecentSearchesFragment rsf) {
                rsf.setDeleteCallback(this::deleteRecentSearches);
            }
        }
        // The restored query text triggers the text listener to perform search, replaces
        // the restored fragment immediately with the same results, causing a flash. Removing
        // the search runnable prevents it.
        if (mSearchRunnable != null) {
            mHandler.removeCallbacks(mSearchRunnable);
            mSearchRunnable = null;
        }
    }

    @Override
    public void onTitleUpdated() {
        boolean reset = (assumeNonNull(getSettingsFragmentManager()).getBackStackEntryCount() == 0);
        if (reset && (mFragmentState == FS_SEARCH || mFragmentState == FS_RESULTS)) {
            exitSearchState();
        }
    }

    @Override
    public void onHeaderLayoutUpdated() {
        if (findViewById(R.id.search_box) == null) return;

        // When SlidingPaneLayout finishes its initial layout or switches between single and
        // two-column mode, re-evaluate whether search should be in single or multi-column layout.
        onConfigurationChangedInternal();
        updateSingleColumnSearchBoxVisibility();
    }

    @Override
    public void onSlideStateUpdated(@MultiColumnSettings.SlideState int state) {
        mSlideState = state;
        updateSingleColumnSearchBoxVisibility();
    }

    private void updateSingleColumnSearchBoxVisibility() {
        if (mUseMultiColumn || mFragmentState != FS_SETTINGS) return;

        View searchBox = findViewById(R.id.search_box);
        if (searchBox == null) return;

        if (!isShowingMainSettings()) {
            resetSearchBoxScrollState();
        }
        searchBox.setVisibility(singleColumnSearchBoxVisibility(isShowingMainSettings()));
    }

    @Override
    public void onDetailLayoutUpdated() {
        updateSearchUiWidth();
    }

    @Override
    public void onAccessibilityStateChanged(
            AccessibilityState.State oldAccessibilityState,
            AccessibilityState.State newAccessibilityState) {
        if (mActivity.isFinishing() || mActivity.isDestroyed() || mIsDestroyed) return;

        // If #onSaveInstance has already been called, we cannot commit Fragment transactions. The
        // UI update is safe to skip since the user cannot see the search view in this state.
        FragmentManager fm = getSettingsFragmentManager();
        if (fm == null || fm.isStateSaved()) return;

        if (!oldAccessibilityState.equals(newAccessibilityState)) {
            SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
            if (!indexData.needsIndexing()) {
                indexData.setNeedsIndexing();
                initIndex();

                EditText queryEdit = findViewById(R.id.search_query);
                if (queryEdit == null) return;

                if (mFragmentState == FS_SEARCH) {
                    queryEdit.requestFocus();
                    onQueryUpdated(queryEdit.getText().toString());
                }
            }
        }
    }

    private void clearQueryText() {
        EditText queryEdit = requireViewById(R.id.search_query);
        if (queryEdit.getText().toString().isEmpty()) return;

        if (mUseMultiColumn && mFragmentState == FS_RESULTS) {
            // If clicked while displaying search results, get out of FS_RESULTS state.
            setFragmentState(FS_SEARCH);
            requireViewById(R.id.search_query_container).setVisibility(View.VISIBLE);
            showBackArrowInSingleColumnMode(false);
            assumeNonNull(getSettingsFragmentManager())
                    .popBackStackImmediate(
                            RESULT_BACKSTACK, FragmentManager.POP_BACK_STACK_INCLUSIVE);
        }
        queryEdit.setText("");
        updateClearTextButton(queryEdit.getText());
        if (getRecentSearchesInIndex().isEmpty()) {
            clearFragment(
                    R.drawable.settings_zero_state, /* addToBackStack= */ false, emptyRunnable());
        } else {
            // If the transition to RecentSearchFagment is added to back stack, back press will
            // will go to the previous state (EmptyFragment). We skip adding the fragment
            // transition to back stack.
            displayRecentSearches(/* addToBackStack= */ false);
        }
        queryEdit.requestFocus();
        KeyboardUtils.showKeyboard(queryEdit);
    }

    private void updateClearTextButton(CharSequence query) {
        int visibility = TextUtils.isEmpty(query.toString()) ? View.INVISIBLE : View.VISIBLE;
        requireViewById(R.id.clear_text).setVisibility(visibility);
    }

    private void initializeMultiColumnSearchUi() {
        // This task runs asynchronously, so ensure the coordinator is still alive and the
        // fragment's view is attached before accessing it.
        if (mIsDestroyed || mMultiColumnSettings.getView() == null) {
            return;
        }

        View detailPane = findViewById(R.id.preferences_detail);
        if (detailPane != null) {
            detailPane.addOnLayoutChangeListener(
                    (v, l, t, r, b, ol, ot, or, ob) -> {
                        if (r - l != or - ol) updateSearchUiWidth();
                    });
        }

        updateSearchUiWidth();
        refreshListSearchHeader();

        // Determine the search bar visibility.
        View searchBox = requireViewById(R.id.search_box);
        mHandler.post(
                () -> {
                    if (mIsDestroyed || mFragmentState != FS_SETTINGS) return;
                    boolean showingMain = isShowingMainSettings();
                    searchBox.setVisibility(singleColumnSearchBoxVisibility(showingMain));
                    if (showingMain && shouldAutoFocusSearchBox()) {
                        requestAccessibilityFocus(getSingleColumnFocusTarget(searchBox));
                    }
                });

        // MultiColumnSettings' view may be destroyed (e.g. when closing tabs on a tablet)
        // before this posted task executes, in which case getSlidingPaneLayoutOrNull() returns
        // null. See https://crbug.com/555576133.
        SlidingPaneLayout slidingPaneLayout = mMultiColumnSettings.getSlidingPaneLayoutOrNull();
        if (slidingPaneLayout == null) return;

        // Controls search UI visibility in single-column mode.
        slidingPaneLayout.addPanelSlideListener(
                new SlidingPaneLayout.SimplePanelSlideListener() {
                    @Override
                    public void onPanelOpened(View panel) {
                        if (mUseMultiColumn) return;

                        var mainSettings = mMultiColumnSettings.getMainSettings();
                        if (mainSettings != null) mainSettings.saveListState();
                        showUiInSingleColumn(searchBox, /* show= */ false);
                        disableBackgroundTalkbackNavigation();
                    }

                    @Override
                    public void onPanelClosed(View panel) {
                        if (mUseMultiColumn) return;

                        var mainSettings = mMultiColumnSettings.getMainSettings();
                        if (mainSettings != null) mainSettings.restoreListState();

                        // The detail panel can be force-closed immediately after we enter
                        // the search state + open the detail pane. Because
                        // SlidingPaneLayout uses smooth animations, a rapid-fire tap on
                        // the header can re-trigger the selection logic before the first
                        // transition finishes, effectively "stuttering" the pane back to
                        // a closed state. We cancel the operation, and revert the state
                        // back to FS_SETTINGS. See https://crbug.com/482946558.
                        if (mFragmentState == FS_SEARCH) {
                            exitSearchState();
                        }
                        showUiInSingleColumn(searchBox, /* show= */ true);
                        disableBackgroundTalkbackNavigation();
                    }
                });
        var fm = assumeNonNull(getSettingsFragmentManager());

        // Help menu/icon layout may change from Fragment to Fragment. Monitor the Fragment resume
        // event to update the search bar width in response.
        fm.registerFragmentLifecycleCallbacks(
                new FragmentManager.FragmentLifecycleCallbacks() {
                    @Override
                    public void onFragmentResumed(FragmentManager fm, Fragment f) {
                        updateSearchUiWidth();
                        maybeInitSearchResultsFragmentCallback(f);
                        maybeReturnToSearchState(f);
                    }

                    @Override
                    public void onFragmentViewCreated(
                            FragmentManager fm,
                            Fragment f,
                            View v,
                            @Nullable Bundle savedInstanceState) {
                        if (f instanceof MainSettings) refreshListSearchHeader();
                    }

                    @Override
                    @SuppressWarnings("ReferenceEquality")
                    public void onFragmentViewDestroyed(FragmentManager fm, Fragment f) {
                        if (f == mObservedMainSettings) observeMainSettingsListScroll(null, null);
                    }
                },
                false);

        fm.addOnBackStackChangedListener(this::disableBackgroundTalkbackNavigation);
        adjustTalkbackTraversalOrder(searchBox);
    }

    private void maybeInitSearchResultsFragmentCallback(Fragment f) {
        if (f instanceof SearchResultsPreferenceFragment srpf) {
            srpf.setSelectedCallback(this::onResultSelected);
        }
    }

    /**
     * Restores the search state UI if {@link SearchResultsPreferenceFragment} resumes while in
     * {@link #FS_RESULTS} (for example, when a result fragment such as {@code ManageSyncSettings}
     * finishes itself and pops the back stack directly without going through {@link
     * #stepBackInResultState()}).
     */
    private void maybeReturnToSearchState(Fragment f) {
        if (f instanceof SearchResultsPreferenceFragment && mFragmentState == FS_RESULTS) {
            returnToSearchStateFromResults();
        }
    }

    // Prevent TalkBack from navigating background fragments.
    @VisibleForTesting
    void disableBackgroundTalkbackNavigation() {
        // When a new Fragment is added to (as opposed to replaces) the existing Fragment, it makes
        // the existing one still technically "active" and "visible" in the view hierarchy, which is
        // why TalkBack navigates through it. Same applies when the detail pane slides in and sits
        // on top of the header pane - MainSettings in the header pane remains active, therefore
        // talkback would navigate through it. Navigation on all the invisible (e.g. background)
        // fragments should be disabled.
        // Note that MainSettings in multi-column mode, or single-column mode with the detail pane
        // out of the screen, should be enabled since it is visible.
        FragmentManager fm = getSettingsFragmentManager();
        if (fm == null) return;
        List<Fragment> fragments = fm.getFragments();
        boolean isHeaderPaneVisible = isShowingMainSettings();
        for (int i = 0; i <= fragments.size() - 2; i++) {
            Fragment f = fragments.get(i);
            if (f == null || f.getView() == null) continue;
            boolean enable = (f.getClass() == MainSettings.class) && isHeaderPaneVisible;
            enableTalkbackNavigation(f.getView(), enable);
        }
    }

    private static void enableTalkbackNavigation(View view, boolean enable) {
        if (enable) {
            view.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        } else {
            view.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        }
    }

    private void adjustTalkbackTraversalOrder(View searchUi) {
        Toolbar toolbar = requireViewById(R.id.action_bar);
        View toolbarTitle = ToolbarUtils.getTitleTextView(toolbar);
        if (toolbarTitle == null) return;

        if (toolbarTitle.getId() == View.NO_ID) toolbarTitle.setId(View.generateViewId());
        View headerPane = findViewById(R.id.preferences_header);
        if (headerPane == null) return;

        // Multi-column mode adjusts the traversal order:
        // Before: Toolbar(icon > title > search UI > menu) > header pane > detail pane.
        // After:  Toolbar(icon > title) > header pane > Toolbar(search UI > menu) > detail pane.
        if (mUseMultiColumn) {
            headerPane.setAccessibilityTraversalAfter(toolbarTitle.getId());
            searchUi.setAccessibilityTraversalAfter(headerPane.getId());
        } else {
            headerPane.setAccessibilityTraversalAfter(View.NO_ID);
            View searchBox = requireViewById(R.id.search_box);
            View queryContainer = requireViewById(R.id.search_query_container);
            searchBox.setAccessibilityTraversalAfter(View.NO_ID);
            queryContainer.setAccessibilityTraversalAfter(View.NO_ID);
        }
    }

    private static boolean isCollapsibleSearchBoxEnabled() {
        return ChromeFeatureList.sSettingsSearchCollapsibleSearchBox.isEnabled();
    }

    /**
     * Updates the visibility of the toolbar search lens button with a fade transition. During a
     * fade-out, {@link android.transition.Visibility} keeps the view laid out in {@code mActionBar}
     * with transition-visibility {@link View#VISIBLE} until the fade finishes while suppressing
     * {@code Toolbar} layout ({@code mSuppressLayout}), so callers are gated on the intended state
     * {@link #mSearchLensButtonVisible} rather than {@link View#getVisibility()}.
     *
     * @param visible The target visibility state.
     */
    @VisibleForTesting
    void setSearchLensButtonVisible(boolean visible) {
        if (mSearchLensButton == null || mSearchLensButtonVisible == visible) return;
        mSearchLensButtonVisible = visible;
        if (!AccessibilityState.prefersReducedMotion()) {
            if (mSearchLensButtonFadeTransition == null) {
                mSearchLensButtonFadeTransition =
                        TransitionInflater.from(mActivity)
                                .inflateTransition(R.transition.settings_search_lens_fade);
            }
            TransitionManager.beginDelayedTransition(mActionBar, mSearchLensButtonFadeTransition);
        } else {
            // Force any running fade to finish so the setVisibility below sticks immediately.
            TransitionManager.endTransitions(mActionBar);
        }
        mSearchLensButton.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    boolean isSearchLensButtonVisibleForTesting() {
        return mSearchLensButtonVisible;
    }

    @Nullable Transition getSearchLensButtonFadeTransitionForTesting() {
        return mSearchLensButtonFadeTransition;
    }

    private boolean usesListSearchHeader() {
        return isCollapsibleSearchBoxEnabled() && !mUseMultiColumnSupplier.getAsBoolean();
    }

    private int singleColumnSearchBoxVisibility(boolean show) {
        return show && !usesListSearchHeader() ? View.VISIBLE : View.GONE;
    }

    private @Nullable MainSettings findAttachedMainSettings() {
        // Search UI is only created with MultiColumnSettings; it is null only for standalone
        // Settings activities, which have no search UI.
        FragmentManager fm = getSettingsFragmentManager();
        if (mMultiColumnSettings == null || fm == null) return null;

        // Look the fragment up rather than using MultiColumnSettings#getMainSettings(): after
        // activity recreation the FragmentManager restores its own MainSettings, and
        // getMainSettings() can hand back a new, never-attached instance.
        Fragment f = fm.findFragmentById(R.id.preferences_header);
        return (f instanceof MainSettings ms && ms.getView() != null) ? ms : null;
    }

    private void refreshListSearchHeader() {
        if (!isCollapsibleSearchBoxEnabled() || mIsDestroyed) return;

        MainSettings ms = findAttachedMainSettings();
        boolean show = !mUseMultiColumnSupplier.getAsBoolean();
        if (ms != null) {
            ms.setSearchHeaderClickListener(
                    show
                            ? p -> {
                                onClickSearchBox(null);
                                return true;
                            }
                            : null);
        }
        MainSettings observed = show ? ms : null;
        observeMainSettingsListScroll(observed, observed != null ? observed.getListView() : null);
        if (show) {
            postSyncCollapsedState();
        } else {
            setSearchBoxCollapsed(false);
        }
    }

    /**
     * Moves the scroll listener that collapses the search box onto {@code list}, the list of {@code
     * mainSettings}. Passing null stops observing.
     */
    private void observeMainSettingsListScroll(
            @Nullable MainSettings mainSettings, @Nullable RecyclerView list) {
        mObservedMainSettings = list != null ? mainSettings : null;
        if (mObservedList == list) return;

        if (mObservedList != null) {
            mObservedList.removeOnScrollListener(mListScrollListener);
        }
        mObservedList = list;
        if (mObservedList != null) {
            mObservedList.addOnScrollListener(mListScrollListener);
        }
    }

    private void postSyncCollapsedState() {
        mHandler.post(this::updateCollapsedStateFromList);
    }

    private void updateCollapsedStateFromList() {
        if (!canCollapseSearchBox() || mObservedList == null) return;

        setSearchBoxCollapsed(isHeaderScrolledAway(mObservedList));
    }

    @VisibleForTesting
    static boolean isHeaderScrolledAway(RecyclerView list) {
        if (!(list.getAdapter() instanceof PreferencePositionCallback cb)) return false;

        int pos = cb.getPreferenceAdapterPosition(MainSettings.PREF_SEARCH_HEADER);
        if (pos < 0 || list.getChildCount() == 0 || list.getLayoutManager() == null) return false;

        View item = list.getLayoutManager().findViewByPosition(pos);
        if (item == null) return list.getChildAdapterPosition(list.getChildAt(0)) > pos;

        View pill = item.findViewById(R.id.search_header_box);
        // The header may be queried before it has been measured/laid out.
        View target = pill != null ? pill : item;
        if (target.getHeight() <= 0) return false;

        int pillBottom = item.getTop() + (pill != null ? pill.getBottom() : item.getHeight());
        int visibleTop = list.getClipToPadding() ? list.getPaddingTop() : 0;
        return pillBottom <= visibleTop;
    }

    /**
     * When a scroll stops with the search header pill partially hidden, scrolls it to fully shown
     * or fully hidden, so it is clear whether the header or the toolbar lens button is the search
     * entry point.
     */
    private void maybeSnapSearchHeader(RecyclerView list) {
        if (!canCollapseSearchBox()) return;

        int dy = getSearchHeaderSnapDelta(list);
        if (dy == 0) return;

        if (AccessibilityState.prefersReducedMotion()) {
            list.scrollBy(0, dy);
        } else {
            list.smoothScrollBy(0, dy);
        }
    }

    /**
     * Returns how far to scroll {@code list} vertically so that a partially hidden search header
     * pill ends up fully shown (negative, when at most half of it is hidden) or fully hidden
     * (positive). Returns 0 if the pill is fully shown, fully hidden, missing, or not laid out.
     */
    @VisibleForTesting
    static int getSearchHeaderSnapDelta(RecyclerView list) {
        if (!(list.getAdapter() instanceof PreferencePositionCallback cb)
                || list.getLayoutManager() == null) {
            return 0;
        }

        int pos = cb.getPreferenceAdapterPosition(MainSettings.PREF_SEARCH_HEADER);
        if (pos < 0) return 0;

        View item = list.getLayoutManager().findViewByPosition(pos);
        if (item == null) return 0;

        View pill = item.findViewById(R.id.search_header_box);
        View target = pill != null ? pill : item;
        if (target.getHeight() <= 0) return 0;

        int top = item.getTop() + (pill != null ? pill.getTop() : 0);
        int bottom = top + target.getHeight();
        int visibleTop = list.getClipToPadding() ? list.getPaddingTop() : 0;
        if (top >= visibleTop || bottom <= visibleTop) return 0;

        int hidden = visibleTop - top;
        return hidden * 2 <= target.getHeight() ? top - visibleTop : bottom - visibleTop;
    }

    private boolean canCollapseSearchBox() {
        if (!isCollapsibleSearchBoxEnabled()
                || mUseMultiColumnSupplier.getAsBoolean()
                || mFragmentState != FS_SETTINGS) {
            return false;
        }
        if (mMultiColumnSettings != null) {
            return isShowingMainSettings();
        }
        return findAttachedMainSettings() != null;
    }

    /**
     * Updates the collapsed state of the single-column search box and the toolbar search lens
     * button (including when reset via {@link #resetSearchBoxScrollState()}).
     */
    @VisibleForTesting
    void setSearchBoxCollapsed(boolean collapsed) {
        if (!isCollapsibleSearchBoxEnabled()
                || (collapsed && !canCollapseSearchBox())
                || mSearchBoxCollapsed == collapsed) {
            return;
        }

        mSearchBoxCollapsed = collapsed;
        setSearchLensButtonVisible(collapsed);
    }

    private void resetSearchBoxScrollState() {
        setSearchBoxCollapsed(/* collapsed= */ false);
    }

    private @Nullable View findListSearchHeaderRow() {
        MainSettings ms = findAttachedMainSettings();
        RecyclerView list = ms != null ? ms.getListView() : null;
        if (list == null
                || !(list.getAdapter() instanceof PreferencePositionCallback cb)
                || list.getLayoutManager() == null) {
            return null;
        }
        int pos = cb.getPreferenceAdapterPosition(MainSettings.PREF_SEARCH_HEADER);
        if (pos < 0) return null;

        // The row can be missing before PreferenceGroupAdapter syncs and the RecyclerView lays
        // out, or when the header is scrolled out of view.
        // TODO(crbug.com/462148859): Defer accessibility focus until the header row is laid out
        // (e.g. via
        // OnChildAttachStateChangeListener) if this turns out to matter in practice.
        RecyclerView.ViewHolder vh = list.findViewHolderForAdapterPosition(pos);
        return vh != null ? vh.itemView : null;
    }

    private @Nullable View getSingleColumnFocusTarget(View searchBox) {
        if (mSearchBoxCollapsed && mSearchLensButton != null) {
            return mSearchLensButton;
        }
        if (usesListSearchHeader()) {
            return findListSearchHeaderRow();
        }
        return searchBox;
    }

    private void showUiInSingleColumn(View searchBox, boolean show) {
        if (!show) {
            resetSearchBoxScrollState();
        }
        if (usesListSearchHeader()) {
            searchBox.setVisibility(View.GONE);
            if (show) {
                // Resolve the collapsed state now (it was reset when leaving MainSettings) so the
                // focus target below is the lens button when the header is scrolled away.
                updateCollapsedStateFromList();
                postSyncCollapsedState();
            }
            if (show && shouldAutoFocusSearchBox()) {
                requestAccessibilityFocus(getSingleColumnFocusTarget(searchBox));
            }
            return;
        }
        // Delay showing the UI until its width gets set. This mitigates the UI being seen
        // with a wrong width initially.
        if (show && !mSingleColumnWidthInitialized) {
            mHandler.post(() -> showUiInSingleColumn(searchBox, show));
            return;
        }
        var parentView = (ViewGroup) findViewById(R.id.settings_activity);
        if (parentView != null && parentView.isLaidOut() && !mIsSearchBoxTransitioning) {
            searchBox.setOnClickListener(
                    ViewUtils.emptyClickListener()); // Temporarily disable search during animation
            mIsSearchBoxTransitioning = true;
            Transition transition =
                    new TransitionSet()
                            .addTransition(new Fade(show ? Fade.IN : Fade.OUT))
                            .addTransition(new ChangeBounds())
                            .setOrdering(TransitionSet.ORDERING_TOGETHER)
                            .addListener(
                                    new TransitionListenerAdapter() {
                                        @Override
                                        public void onTransitionEnd(Transition transition) {
                                            mIsSearchBoxTransitioning = false;
                                            searchBox.setOnClickListener(
                                                    SettingsSearchCoordinator.this
                                                            ::onClickSearchBox);
                                            updateSearchUiWidth();
                                        }

                                        @Override
                                        public void onTransitionCancel(Transition transition) {
                                            mIsSearchBoxTransitioning = false;
                                            searchBox.setOnClickListener(
                                                    SettingsSearchCoordinator.this
                                                            ::onClickSearchBox);
                                        }
                                    });
            TransitionManager.beginDelayedTransition(parentView, transition);
        } else {
            if (parentView != null) {
                TransitionManager.endTransitions(parentView);
            }
            mIsSearchBoxTransitioning = false;
            searchBox.setOnClickListener(this::onClickSearchBox);
            updateSearchUiWidth();
        }
        searchBox.setVisibility(show ? View.VISIBLE : View.GONE);
        if (show && shouldAutoFocusSearchBox()) {
            requestAccessibilityFocus(searchBox);
        }
    }

    /**
     * Requests view focus and notifies the accessibility framework to move screen reader (TalkBack)
     * accessibility focus to the search box. Accessibility QA specifically requested this behavior,
     * see https://crbug.com/547995740.
     */
    @SuppressLint("AccessibilityFocus")
    private void requestAccessibilityFocus(@Nullable View searchBox) {
        if (searchBox == null) return;

        searchBox.requestFocus();
        searchBox.performAccessibilityAction(
                AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS, null);
        searchBox.sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_FOCUSED);
    }

    /**
     * Whether the search box should automatically receive accessibility focus on page load or tab
     * switch. Anchors TalkBack focus to the search box when Settings is opened in a tab.
     *
     * <p>On foldable devices, {@link SettingsInTab#isEnabled()} returns true even when folded so
     * that an already-open settings tab survives folding. However, opening settings from the app
     * menu while folded launches {@link SettingsActivity}. If the user later unfolds the device,
     * the screen size changes, but settings behaviors need to stay consistent with how settings is
     * hosted (indicated by {@code mShownInTab}).
     */
    private boolean shouldAutoFocusSearchBox() {
        return mShownInTab;
    }

    private boolean isShowingMainSettings() {
        // The fragment's view may be destroyed (e.g. during tab closure or teardown) before posted
        // UI updates run. In that state main settings is not visible.
        if (mMultiColumnSettings.getView() == null) {
            return false;
        }

        // Read the column mode from the supplier rather than the |mUseMultiColumn| cache. The cache
        // is refreshed by a one-shot layout listener, so it can read a single-column value
        // mid-rotation, whereas isLayoutOpen() below always reports the live layout and returns
        // true whenever the layout is two-column. Mixing the two makes this method claim main
        // settings is hidden when it is fully visible, which hides the search box with no way back:
        // the pane is not slideable in two-column mode, so closePane() is a no-op and
        // onPanelClosed() never fires. https://crbug.com/562493964
        if (mUseMultiColumnSupplier.getAsBoolean()) return true;

        return !mMultiColumnSettings.isLayoutOpen();
    }

    private @Nullable View getOptionsMenuView() {
        Toolbar toolbar = requireViewById(R.id.action_bar);
        for (int i = 0; i < toolbar.getChildCount(); i++) {
            View child = toolbar.getChildAt(i);
            if (child instanceof ActionMenuView) return child;
        }
        return null;
    }

    /**
     * Handle back press action when search UI is enabled.
     *
     * @return Whether the search coordinator consumed the action.
     */
    public boolean handleBackAction() {
        if (mFragmentState == FS_SETTINGS) {
            // Do nothing. Let the default back action handler take care of it.
            return false;
        } else if (mFragmentState == FS_SEARCH) {
            exitSearchState();
        } else if (mFragmentState == FS_RESULTS) {
            stepBackInResultState();
        } else {
            assert false : "Unreachable state.";
        }
        return true;
    }

    /** Returns the size in px for a given dimension resource ID. */
    private int getPixelSize(@DimenRes int resId) {
        return mActivity.getResources().getDimensionPixelSize(resId);
    }

    /**
     * Ensures the Settings search index is built and ready to use. Safe to call multiple times; it
     * will only build if necessary.
     */
    public static SettingsIndexData ensureIndexBuilt(Context context, Profile profile) {
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(profile);

        if (indexData.needsIndexing()) {
            buildIndexInternal(context, profile, indexData);
            indexData.resetNeedsIndexing();
        }

        return indexData;
    }

    /**
     * Initializes the in-memory search index for all settings. It uses the providers found in
     * {@link SearchIndexProviderRegistry.ALL_PROVIDERS}.
     */
    private void initIndex() {
        ensureIndexBuilt(mActivity, mProfile);
    }

    /**
     * Builds the settings search index in-place for all registered providers.
     *
     * @return The list of orphaned {@link SettingsIndexData.Entry} objects pruned and removed from
     *     the index during resolution.
     */
    @VisibleForTesting
    static List<SettingsIndexData.Entry> buildIndexInternal(
            Context context, Profile profile, SettingsIndexData indexData) {
        // This is done to avoid duplicate entries when parsing XML.
        indexData.clear();

        List<SearchIndexProvider> providers = SearchIndexProviderRegistry.ALL_PROVIDERS;
        Map<String, SearchIndexProvider> providerMap = createProviderMap(providers);
        Set<String> processedFragments = new HashSet<>();

        String mainSettingsClassName = MainSettings.class.getName();
        SearchIndexProvider rootProvider = providerMap.get(mainSettingsClassName);

        // The root provider needs to be registered.
        assert rootProvider != null;

        rootProvider.registerFragmentHeaders(context, indexData, providerMap, processedFragments);

        for (SearchIndexProvider provider : providers) {
            if (provider instanceof ChromeBaseSearchIndexProvider chromeProvider) {
                chromeProvider.initPreferenceXml(context, profile, indexData, providerMap);
            } else {
                provider.initPreferenceXml(context, indexData, providerMap);
            }
        }

        // Allow providers to make runtime modifications (e.g., hide preferences). Sometimes we also
        // need to update the title of a pref.
        for (SearchIndexProvider provider : providers) {
            if (provider instanceof ChromeSearchIndexProvider chromeProvider) {
                chromeProvider.updateDynamicPreferences(context, indexData, profile);
            } else {
                provider.updateDynamicPreferences(context, indexData);
            }
        }

        // Some exceptions whose dynamic preferences cannot be updated via SearchIndexProvider
        // #updateDynamicPreferences.
        SiteSettings.updateDynamicPreferences(
                context, new ChromeSiteSettingsDelegate(context, profile), indexData);
        AccessibilitySettings.updateDynamicPreferences(
                context, new ChromeAccessibilitySettingsDelegate(profile), indexData);

        // Resolve headers and remove any orphaned entries.
        return indexData.resolveIndex(mainSettingsClassName);
    }

    /**
     * Creates a map from a fragment's class name to its corresponding SearchIndexProvider for
     * efficient lookups.
     *
     * @param providers A list of {@link SearchIndexProvider}s.
     * @return A map where keys are fragment class names and values are the providers.
     */
    private static Map<String, SearchIndexProvider> createProviderMap(
            List<SearchIndexProvider> providers) {
        Map<String, SearchIndexProvider> providerMap = new HashMap<>();
        for (SearchIndexProvider provider : providers) {
            providerMap.put(provider.getPrefFragmentName(), provider);
        }
        return providerMap;
    }

    @VisibleForTesting
    public void enterSearchState(boolean isRestored) {
        initIndex();

        resetSearchBoxScrollState();
        View searchBox = requireViewById(R.id.search_box);
        View queryContainer = requireViewById(R.id.search_query_container);
        searchBox.setVisibility(View.GONE);
        queryContainer.setVisibility(View.VISIBLE);
        showBackArrowInSingleColumnMode(false);
        EditText queryEdit = requireViewById(R.id.search_query);
        queryEdit.setText("");
        mQueryEntered = false;
        mResultReturned = false;
        mExitReasonLogged = false;
        if (!isRestored) {
            // Focus is required only when we display a zero-state illustration, not when we simply
            // mean to clear fragment at activity restoration.
            queryEdit.requestFocus();
            boolean slideInDetailPane = !mUseMultiColumn && isShowingMainSettings();
            clearFragmentWithCallback(
                    R.drawable.settings_zero_state,
                    /* addToBackStack= */ true,
                    emptyRunnable(),
                    () -> {
                        if (slideInDetailPane) {
                            mMultiColumnSettings.slideInDetailPane();
                            mPaneOpenedBySearch = true;
                        }
                    });
        }
        KeyboardUtils.showKeyboard(queryEdit);
        setFragmentState(FS_SEARCH);
        assumeNonNull(mBackActionCallback);
        mBackActionCallback.setEnabled(true);
        // When being restored, MultiColumnTitleUpdater restores the first-visible title index
        // from the saved bundle. Do not override it.
        if (!isRestored) {
            int stackCount = assumeNonNull(getSettingsFragmentManager()).getBackStackEntryCount();
            mUpdateFirstVisibleTitle.onResult(stackCount + 1);
        }
        if (!mUseMultiColumn) {
            updateSingleColumnSearchUiWidth();
        }

        // Rebuild the standalone SettingsActivity options menu so SettingsMenuHelper removes help
        // items while search is open and keeps detail-page actions (such as delete). SettingsInTab
        // manages its toolbar menu directly and must not invalidate the host activity's menu.
        if (!mShownInTab) mActivity.invalidateOptionsMenu();
        updateOptionsMenuVisibility();
        adjustTalkbackTraversalOrder(queryContainer);
    }

    @VisibleForTesting(otherwise = PRIVATE)
    void setFragmentState(int state) {
        mFragmentState = state;
        if (!mUseMultiColumn) showTitleTextView(state != FS_SEARCH);
    }

    /**
     * Returns whether the search UI is on screen, i.e. the user is entering a query or browsing
     * what a query found, rather than browsing settings normally.
     */
    public boolean isSearchOpen() {
        return mFragmentState != FS_SETTINGS;
    }

    /**
     * Leaves the search UI as if the user had dismissed it, or does nothing if it is not open.
     *
     * <p>For a caller that is about to take the screen away from search, so that search hears about
     * it and stands down in order, rather than discovering it afterwards by finding the fragments
     * it was showing gone.
     */
    public void exitSearchIfOpen() {
        if (!isSearchOpen()) return;

        exitSearchState();
    }

    private void showBackArrowInSingleColumnMode(boolean show) {
        if (mUseMultiColumn) return;

        setDisplayHomeAsUpEnabled(show);
    }

    @VisibleForTesting(otherwise = PRIVATE)
    void exitSearchState() {
        // Back action in search state. Restore the settings fragment and search UI.
        View searchBox = requireViewById(R.id.search_box);
        View queryContainer = requireViewById(R.id.search_query_container);
        queryContainer.setVisibility(View.GONE);

        // |mUseMultiColumn| is a cache of the column mode that is only refreshed from layout
        // change callbacks. Those callbacks can report a transient single-column value (e.g. while
        // the settings fragment is detached) and never fire again once the layout has settled,
        // leaving the cache stale. That matters here because in two-column mode nothing else
        // restores the search box: the SlidingPaneLayout is not slideable, so its panel-closed
        // callback never runs and the search box would stay hidden forever. Re-read the live
        // column mode so search always recovers. https://crbug.com/562493964
        syncColumnModeIfStale();

        // In single-column mode, search box visibility is handled by
        // SlidingPaneLayout#SimplePanelSlideListener set up in initializeMultiColumnSearchUi.
        if (mUseMultiColumn) {
            searchBox.setVisibility(View.VISIBLE);
            if (shouldAutoFocusSearchBox()) {
                requestAccessibilityFocus(searchBox);
            }
        }

        showBackArrowInSingleColumnMode(true);
        EditText queryEdit = requireViewById(R.id.search_query);
        KeyboardUtils.hideAndroidSoftKeyboard(queryEdit);

        // Remove search fragments before popping the back stack. Otherwise, un-backstacked
        // search results or empty fragments would remain visible in the container behind the
        // restored detail fragment. Use commitAllowingStateLoss() instead of
        // commitNowAllowingStateLoss() because exitSearchState() can be invoked from
        // FragmentLifecycleCallbacks#onFragmentResumed() while FragmentManager is already
        // executing transactions (crbug.com/572594190).
        FragmentManager fragmentManager = assumeNonNull(getSettingsFragmentManager());
        Fragment resultFragment = fragmentManager.findFragmentByTag(RESULT_FRAGMENT);
        Fragment emptyFragment = fragmentManager.findFragmentByTag(EMPTY_FRAGMENT);
        if (resultFragment != null || emptyFragment != null) {
            var transaction = fragmentManager.beginTransaction();
            if (resultFragment != null) transaction.remove(resultFragment);
            if (emptyFragment != null) transaction.remove(emptyFragment);
            // This is safe because popBackStack() is also asynchronous and ordered after this.
            transaction.setReorderingAllowed(true).commitAllowingStateLoss();
        }
        fragmentManager.popBackStack();
        if (!mUseMultiColumn && mMultiColumnSettings.isLayoutOpen() && mPaneOpenedBySearch) {
            SlidingPaneLayout slidingPane = mMultiColumnSettings.getSlidingPaneLayoutOrNull();
            if (slidingPane != null) {
                slidingPane.closePane();
            }
            mPaneOpenedBySearch = false;
        }

        setFragmentState(FS_SETTINGS);
        assumeNonNull(mBackActionCallback);
        mBackActionCallback.setEnabled(false);
        mUpdateFirstVisibleTitle.onResult(0);

        // Rebuild the standalone SettingsActivity options menu so SettingsMenuHelper restores help
        // items now that search has closed. SettingsInTab manages its toolbar menu directly and
        // must not invalidate the host activity's menu.
        if (!mShownInTab) mActivity.invalidateOptionsMenu();
        updateOptionsMenuVisibility();
        adjustTalkbackTraversalOrder(searchBox);
        logExitReason();
        RecentSearchQueue.getInstance(mProfile).flushIfDirty();
    }

    private void logExitReason() {
        // Do not log if user exit search UI without ever entering queries.
        if (!mQueryEntered) return;

        if (!mResultReturned) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Settings.Search.ExitReason", ExitReason.ABANDONED_NORESULTS, ExitReason.COUNT);
        } else if (!mExitReasonLogged) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Settings.Search.ExitReason", ExitReason.ABANDONED_RESULTS, ExitReason.COUNT);
        }
    }

    /** Update the visibility of the toolbar options menu. */
    public void updateOptionsMenuVisibility() {
        View menuView = getOptionsMenuView();
        if (menuView == null) {
            if (mShownInTab && (mActionBar == null || !hasVisibleMenuItems(mActionBar.getMenu()))) {
                updateSearchUiWidth();
                return;
            }
            mHandler.post(this::updateOptionsMenuVisibility);
            return;
        }

        mHandler.post(
                () -> {
                    // The task may run after the Activity has been destroyed, for example, during
                    // theme switch. https://crbug.com/545872336
                    if (mActivity.isFinishing() || mActivity.isDestroyed() || mIsDestroyed) return;

                    boolean show = shouldShowOptionsMenu();
                    menuView.setVisibility(show ? View.VISIBLE : View.GONE);
                    updateSearchUiWidth();
                    if (show && menuView.getWidth() == 0) {
                        mHandler.post(this::updateSearchUiWidth);
                    }
                });
    }

    private void stepBackInResultState() {
        FragmentManager fragmentManager = assumeNonNull(getSettingsFragmentManager());
        int stackCount = fragmentManager.getBackStackEntryCount();
        if (stackCount > 0) {
            // Switch back to 'search' state if we go all the way back to the fragment
            // where we display the search results.
            String topStackEntry = fragmentManager.getBackStackEntryAt(stackCount - 1).getName();
            if (TextUtils.equals(RESULT_BACKSTACK, topStackEntry)) {
                returnToSearchStateFromResults();
            }
        }
        fragmentManager.popBackStack();
    }

    private void returnToSearchStateFromResults() {
        setFragmentState(FS_SEARCH);
        requireViewById(R.id.search_query_container).setVisibility(View.VISIBLE);
        EditText queryEdit = requireViewById(R.id.search_query);
        queryEdit.requestFocus();
        // Search again to reflect the changes to the index that might have been made
        // while browsing results.
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
        if (indexData.shouldRefreshResult()) {
            if (indexData.needsIndexing()) initIndex();
            onQueryUpdated(queryEdit.getText().toString());
            indexData.setRefreshResult(false);
        }
        showBackArrowInSingleColumnMode(false);
    }

    /**
     * Returns the FragmentManager to use for displaying settings UI or null if the fragment is not
     * attached.
     */
    private @Nullable FragmentManager getSettingsFragmentManager() {
        return mMultiColumnSettings.getChildFragmentManagerOrNull();
    }

    @SuppressWarnings("ReferenceEquality")
    private void clearFragmentWithCallback(
            int imageId, boolean addToBackStack, Runnable openHelpCenter, Runnable callback) {
        Fragment fragment;
        if (getRecentSearchesInIndex().isEmpty()) {
            fragment = clearFragment(imageId, addToBackStack, openHelpCenter);
        } else {
            fragment = displayRecentSearches(/* addToBackStack= */ true);
        }
        var fragmentManager = assumeNonNull(getSettingsFragmentManager());
        fragmentManager.registerFragmentLifecycleCallbacks(
                new FragmentManager.FragmentLifecycleCallbacks() {
                    @Override
                    public void onFragmentResumed(FragmentManager fm, Fragment f) {
                        if (f == fragment) {
                            fm.unregisterFragmentLifecycleCallbacks(this);
                            callback.run();
                        }
                    }
                },
                false);
    }

    @SuppressWarnings("ReferenceEquality")
    private EmptyFragment clearFragment(
            int imageId, boolean addToBackStack, Runnable openHelpCenter) {
        var fragmentManager = assumeNonNull(getSettingsFragmentManager());
        int viewId = R.id.preferences_detail;
        var transaction = fragmentManager.beginTransaction();
        var emptyFragment = new EmptyFragment();
        emptyFragment.setImageSrc(imageId);
        emptyFragment.setOpenHelpCenter(openHelpCenter);
        transaction.setReorderingAllowed(true);
        transaction.replace(viewId, emptyFragment, EMPTY_FRAGMENT);
        transaction.setTransition(FragmentTransaction.TRANSIT_FRAGMENT_FADE);
        if (addToBackStack) transaction.addToBackStack(null);
        transaction.commit();

        if (imageId != 0) {
            fragmentManager.registerFragmentLifecycleCallbacks(
                    new FragmentManager.FragmentLifecycleCallbacks() {
                        @Override
                        public void onFragmentDetached(FragmentManager fm, Fragment f) {
                            if (f == emptyFragment) {
                                emptyFragment.clear();
                                fm.unregisterFragmentLifecycleCallbacks(this);
                            }
                        }
                    },
                    false);
        }
        return emptyFragment;
    }

    private void openHelpCenter() {
        HelpAndFeedbackLauncherImpl.getForProfile(mProfile)
                .show(mActivity, mActivity.getString(R.string.help_context_settings), null);
    }

    /**
     * Returns the recent searches whose settings still exist in the index. A setting can go away
     * after it was searched for, e.g. "Sign out" after signing out, and offering it would open a
     * page that closes itself. The entry stays in the queue, so it comes back if the setting does.
     */
    @VisibleForTesting(otherwise = PRIVATE)
    ArrayList<SettingsIndexData.Entry> getRecentSearchesInIndex() {
        ArrayList<SettingsIndexData.Entry> entries = new ArrayList<>();
        var recentSearches = RecentSearchQueue.getInstance(mProfile).values();
        if (recentSearches.isEmpty()) return entries;

        SettingsIndexData indexData = ensureIndexBuilt(mActivity, mProfile);
        for (SettingsIndexData.Entry entry : recentSearches) {
            if (indexData.getEntry(entry.id) != null) entries.add(entry);
        }
        return entries;
    }

    private Fragment displayRecentSearches(boolean addToBackStack) {
        var fragment = new RecentSearchesFragment();
        fragment.setPreferenceData(getRecentSearchesInIndex());
        fragment.setDeleteCallback(this::deleteRecentSearches);
        fragment.setSelectedCallback(this::onResultSelected);

        // Get the FragmentManager and replace the current fragment in the container
        var transaction = assumeNonNull(getSettingsFragmentManager()).beginTransaction();
        transaction
                .replace(R.id.preferences_detail, fragment, RESULT_FRAGMENT)
                .setReorderingAllowed(true);
        if (addToBackStack) transaction.addToBackStack(null);
        transaction.commit();
        return fragment;
    }

    public void deleteRecentSearches() {
        RecentSearchQueue.getInstance(mProfile).clearAndPersist();
        clearFragment(R.drawable.settings_zero_state, /* addToBackStack= */ false, emptyRunnable());
    }

    /**
     * Returns whether the navigation icon should be shown on the toolbar. In single-column mode,
     * the navigation icon is hidden while in search state (FS_SEARCH) because the search query UI
     * is placed inside the toolbar with its own back button.
     */
    public boolean shouldShowNavigationIcon() {
        return mUseMultiColumn || mFragmentState != FS_SEARCH;
    }

    // Update search UI width/location when multi-column settings fragment is enabled.
    private void updateSearchUiWidth() {
        if (mUseMultiColumn) {
            View searchBox = findViewById(R.id.search_box);
            View query = findViewById(R.id.search_query_container);
            View detailPane = findViewById(R.id.preferences_detail);
            if (searchBox == null || query == null || detailPane == null) return;

            int detailPaneWidth =
                    detailPane.getMeasuredWidth() > 0
                            ? detailPane.getMeasuredWidth()
                            : detailPane.getWidth();
            if (detailPaneWidth == 0) {
                // If the detail pane is not laid out yet, defer until onDetailLayoutUpdated()
                // is called by MultiColumnSettings. Don't post to mHandler to prevent a busy loop.
                return;
            }
            int maxDetailWidthPx = getPixelSize(R.dimen.settings_min_multi_column_screen_width);
            int minGapPx = getPixelSize(R.dimen.settings_multi_column_pane_gap);
            int excessPx = detailPaneWidth - maxDetailWidthPx - minGapPx * 2;
            int gapPx = (excessPx > 0 ? excessPx / 2 : 0) + minGapPx;
            Toolbar actionBar = requireViewById(R.id.action_bar);
            // SettingsInTab does not have a menu icon by default, but Toolbar has an internal
            // contentInsetEnd and padding that must be accounted for so the search box aligns
            // with the preference items in the detail pane.
            int actionBarEndMargin =
                    mShownInTab && !hasMenuIcon()
                            ? gapPx - actionBar.getContentInsetEnd() - actionBar.getPaddingEnd()
                            : gapPx - getPixelSize(R.dimen.settings_menu_icon_margin);
            updateView(actionBar, 0, actionBarEndMargin, LayoutParams.MATCH_PARENT);
            int searchUiWidth = detailPaneWidth - gapPx * 2 - getMenuWidth();
            updateView(searchBox, 0, 0, searchUiWidth);
            updateView(query, 0, 0, searchUiWidth);
        } else {
            updateSingleColumnSearchUiWidth();
        }
        setDisplayHomeAsUpEnabled(shouldShowNavigationIcon());
    }

    private void setDisplayHomeAsUpEnabled(boolean show) {
        // Case for SettingsActivity (e.g. not in a tab).
        if (mActivity instanceof SettingsActivity settingsActivity) {
            var supportActionBar = settingsActivity.getSupportActionBar();
            assumeNonNull(supportActionBar);
            supportActionBar.setDisplayHomeAsUpEnabled(show);
            return;
        }
        // Case for settings in tab.
        if (mActionBar != null) {
            SettingsMenuHelper.updateNavigationIcon(
                    mActionBar,
                    mActivity,
                    mShownInTab,
                    show,
                    mUseMultiColumn,
                    isShowingMainSettings());
        }
    }

    private int getMenuWidth() {
        View menuView = getOptionsMenuView();
        return menuView != null && menuView.getVisibility() == View.VISIBLE
                ? menuView.getWidth()
                : 0;
    }

    private boolean hasMenuIcon() {
        View menuView = getOptionsMenuView();
        return menuView != null && menuView.getVisibility() == View.VISIBLE;
    }

    private static void updateView(View view, int startMargin, int endMargin, int width) {
        var lp = (ViewGroup.MarginLayoutParams) view.getLayoutParams();
        lp.setMarginStart(startMargin);
        lp.setMarginEnd(endMargin);
        lp.width = width;
        view.setLayoutParams(lp);
    }

    /*
     * Returns the root settings width if available, or falls back to app_bar_layout width.
     * This provides the current tab/window container width even when child layout passes are
     * mid-transition.
     */
    private int getContainerWidth() {
        View settingsActivity = findViewById(R.id.settings_activity);
        if (settingsActivity != null && settingsActivity.getWidth() > 0) {
            return settingsActivity.getWidth();
        }
        View appBar = findViewById(R.id.app_bar_layout);
        return appBar != null ? appBar.getWidth() : 0;
    }

    @VisibleForTesting(otherwise = PRIVATE)
    void updateSingleColumnSearchUiWidth() {
        updateSingleColumnSearchUiWidth(getContainerWidth());
    }

    private void updateSingleColumnSearchUiWidth(int appBarWidth) {
        assert !mUseMultiColumn;

        // If the available width is unknown, defer until the layout pass completes (via the
        // existing onLayoutChangeListener).
        if (appBarWidth == 0) return;

        View searchBox = findViewById(R.id.search_box);
        View query = findViewById(R.id.search_query_container);

        int minWidePadding = getPixelSize(R.dimen.settings_wide_display_min_padding);
        int wideMinWidthPx =
                ViewUtils.dpToPx(
                        mActivity.getResources().getDisplayMetrics(),
                        UiConfig.WIDE_DISPLAY_STYLE_MIN_WIDTH_DP);
        int margin = Math.max(minWidePadding, (appBarWidth - wideMinWidthPx) / 2);
        boolean isOnWideScreen = margin > minWidePadding;
        int menuWidth = getMenuWidth();
        int startMargin = margin;
        int endMargin = margin;
        // On wide screens and in SettingsInTab (e.g. tablet in split-screen mode), preference items
        // always include itemMargin. Include itemMargin here so the search UI aligns.
        if (isOnWideScreen || mShownInTab) {
            int itemMargin = getPixelSize(R.dimen.settings_item_margin);
            margin += itemMargin;
            if (menuWidth > 0) {
                // The menu icon pushes the UI to the other side. Adjust the margin.
                int menuOffset = menuWidth - itemMargin;
                if (LocalizationUtils.isLayoutRtl()) {
                    startMargin = margin - menuOffset;
                    endMargin = margin + menuOffset;
                } else {
                    startMargin = margin + menuOffset;
                    endMargin = margin - menuOffset;
                }
            } else {
                // SettingsInTab does not have a menu icon, so don't adjust the margin.
                startMargin = margin;
                endMargin = margin;
            }
        } else {
            // On narrow screens (e.g. phone portrait mode), the search query container is
            // placed inside the toolbar (mActionBar) and requires extra end margin to avoid
            // overlapping the menu icon on the right.
            endMargin = margin + menuWidth;
        }

        // Multi-column mode sets an end margin on the action bar to align with the column gap.
        // When transitioning to single-column mode, reset the margins to fill the width.
        var actionBarlp = (ViewGroup.MarginLayoutParams) mActionBar.getLayoutParams();
        if (actionBarlp.getMarginStart() != 0 || actionBarlp.getMarginEnd() != 0) {
            updateView(mActionBar, 0, 0, LayoutParams.MATCH_PARENT);
        }

        // Use LayoutParams.MATCH_PARENT so the search views scale continuously with the parent
        // container (AppBarLayout or Toolbar) during window resizes and side panel transitions,
        // without setting fixed pixel widths that could cause layout overflow.
        // In single-column mode on tablets, searchBox is hosted in AppBarLayout (while in
        // multi-column mode it is hosted in Toolbar). During orientation or layout transitions,
        // updateSingleColumnSearchUiWidth() may run before switchSearchUiLayout() reparents
        // searchBox back to AppBarLayout; avoid modifying its LayoutParams while it is still
        // temporarily hosted in Toolbar.
        View appBar = findViewById(R.id.app_bar_layout);
        if (searchBox != null && (appBar == null || searchBox.getParent() == appBar)) {
            var lp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
            if (lp.getMarginStart() != margin
                    || lp.getMarginEnd() != margin
                    || lp.width != LayoutParams.MATCH_PARENT) {
                updateView(searchBox, margin, margin, LayoutParams.MATCH_PARENT);
            }
        }
        if (query != null) {
            // The query container is hosted inside the action bar toolbar, which has internal
            // horizontal padding and content insets. Because the query container has
            // layout_gravity="end", Toolbar aligns it from the end using contentInsetEnd, but
            // does not apply contentInsetStart to its start edge. Subtract the toolbar's start
            // padding and effective end padding from the margins so that the query container aligns
            // horizontally with the search box.
            startMargin = Math.max(0, startMargin - mActionBar.getPaddingStart());
            int endPadding = Math.max(mActionBar.getPaddingEnd(), mActionBar.getContentInsetEnd());
            endMargin = Math.max(0, endMargin - endPadding);

            var lp = (ViewGroup.MarginLayoutParams) query.getLayoutParams();
            if (lp.getMarginStart() != startMargin
                    || lp.getMarginEnd() != endMargin
                    || lp.width != LayoutParams.MATCH_PARENT) {
                updateView(query, startMargin, endMargin, LayoutParams.MATCH_PARENT);
            }
        }
        mSingleColumnWidthInitialized = true;
    }

    /** Show/hide search bar UI. */
    public void showSearchBar(boolean show) {
        mSuppressUi = !show;

        // This is called to restore search box UI when it was hidden for local search.
        // Should not do this when we're displaying search results fragment (or query edit
        // is visible), since search box should remain hidden.
        if (!mUseMultiColumn
                || mFragmentState == FS_RESULTS
                || requireViewById(R.id.search_query_container).getVisibility() == View.VISIBLE) {
            return;
        }

        View searchBox = requireViewById(R.id.search_box);
        if (show) {
            // Deals with the situation where configuration change occurs while suppressed.
            var lp = (Toolbar.LayoutParams) searchBox.getLayoutParams();
            lp.gravity = Gravity.END;
            searchBox.setLayoutParams(lp);
            mHandler.post(this::updateSearchUiWidth);
        }
        searchBox.setVisibility(show ? View.VISIBLE : View.GONE);
    }

    /**
     * Updates the UI layout for the changes in column mode/window width.
     *
     * @see {@link Activity#onConfigurationChanged(Configuration)}.
     */
    public void onConfigurationChanged(Configuration newConfig) {
        // mUseMultiColumnSupplier doesn't return the right, updated value immediately.
        // Observe the content view enclosing the PreferenceFragment for view tree update.
        var contentView = findViewById(R.id.settings_content);
        if (contentView == null) return;
        final var targetView = contentView;
        var listener =
                new OnGlobalLayoutListener() {
                    @Override
                    public void onGlobalLayout() {
                        targetView.getViewTreeObserver().removeOnGlobalLayoutListener(this);
                        onConfigurationChangedInternal();
                    }
                };
        targetView.getViewTreeObserver().addOnGlobalLayoutListener(listener);
    }

    /**
     * Refreshes the cached column mode ({@code mUseMultiColumn}) if it no longer matches the live
     * layout, moving the search UI to the container for the current layout as a side effect.
     */
    private void syncColumnModeIfStale() {
        if (mUseMultiColumnSupplier.getAsBoolean() == mUseMultiColumn) return;

        onConfigurationChangedInternal();
    }

    @VisibleForTesting(otherwise = PRIVATE)
    void onConfigurationChangedInternal() {
        // This may run after the Activity has been destroyed, for example from a pending layout
        // pass on the old view hierarchy during a theme switch. The fragments are already detached
        // at that point, so there is nothing to update. https://crbug.com/561275965
        if (mActivity.isFinishing() || mActivity.isDestroyed() || mIsDestroyed) return;

        boolean useMultiColumn = mUseMultiColumnSupplier.getAsBoolean();

        // Changing the layout restarts the activity; refresh options menu visibility for the
        // current search state.
        updateOptionsMenuVisibility();

        if (useMultiColumn == mUseMultiColumn) {
            // Resizing/rotation could only change the window width. Adjust search bar UI in
            // response to the header/detail pane width.
            updateSearchUiWidth();
            return;
        }

        // Single vs. multi-column mode got switched.
        mUseMultiColumn = useMultiColumn;

        // Needs posting for the layout pass to be complete so that
        // |mMultiColumnSettings.isLayoutOpen()| returns the right result.
        mHandler.post(
                () -> {
                    // The task may run after the Activity has been destroyed, for example,
                    // during language switch. https://crbug.com/545872336
                    if (mActivity.isFinishing() || mActivity.isDestroyed() || mIsDestroyed) {
                        return;
                    }
                    switchSearchUiLayout();
                    updateSearchUiWidth();
                });
    }

    /**
     * Adjust the UI when the layout (single vs. dual) switches.
     * <li>Moves the search bar around to fit the layout
     * <li>Hide/show search bar - in single column mode, show it only in main settings
     * <li>Open the detail pane if needed.
     */
    private void switchSearchUiLayout() {
        disableBackgroundTalkbackNavigation();
        View searchBox = requireViewById(R.id.search_box);
        UiUtils.removeViewFromParent(searchBox);
        View query = requireViewById(R.id.search_query_container);
        resetSearchBoxScrollState();
        refreshListSearchHeader();
        if (mUseMultiColumn) {
            ViewGroup actionBar = requireViewById(R.id.action_bar);
            setSearchBoxVerticalMargin(searchBox, true);
            assumeNonNull(actionBar).addView(searchBox);
            if (mFragmentState == FS_SETTINGS) {
                if (mSuppressUi) {
                    searchBox.setVisibility(View.GONE);
                } else {
                    searchBox.setVisibility(View.VISIBLE);
                    var lp = (Toolbar.LayoutParams) searchBox.getLayoutParams();
                    lp.gravity = Gravity.END;
                    searchBox.setLayoutParams(lp);
                }
            }
            if (mFragmentState == FS_RESULTS || mFragmentState == FS_SEARCH) {
                // Make the query edit UI visible which was hidden in single-column mode.
                // But not when local search is visible.
                if (mSuppressUi) {
                    query.setVisibility(View.GONE);
                } else {
                    query.setVisibility(View.VISIBLE);
                    var lp = (Toolbar.LayoutParams) query.getLayoutParams();
                    lp.gravity = Gravity.END;
                    query.setLayoutParams(lp);
                }
                var lp = (Toolbar.LayoutParams) searchBox.getLayoutParams();
                lp.gravity = Gravity.END;
                searchBox.setLayoutParams(lp);
                showTitleTextView(true);
            }
            adjustTalkbackTraversalOrder(isVisible(query) ? query : searchBox);
        } else {
            // Search bar goes beneath the toolbar (app_bar_layout) in single-column layout.
            ViewGroup appBarLayout = requireViewById(R.id.app_bar_layout);
            setSearchBoxVerticalMargin(searchBox, false);
            appBarLayout.addView(searchBox);
            var lp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
            lp.width = LayoutParams.MATCH_PARENT;
            searchBox.setLayoutParams(lp);
            boolean showingMain = isShowingMainSettings();
            if (showingMain) {
                // No need to check against |mSuppressUi| here since in single-column mode
                // search UI is always hidden except at main settings in which the UI is
                // never suppressed.
                if (mFragmentState == FS_SETTINGS) {
                    searchBox.setVisibility(singleColumnSearchBoxVisibility(true));
                }
            } else {
                searchBox.setVisibility(View.GONE);
                query.setVisibility(View.GONE);
            }
            // Query edit UI should be hidden while we're browsing results.
            if (mFragmentState == FS_RESULTS) query.setVisibility(View.GONE);

            // The param is immaterial as we reset the order.
            adjustTalkbackTraversalOrder(searchBox);

            // When switching from 2-column to single-column mode, we may be at non-main
            // settings where search cannot be initiated and search UI should be hidden.
            // For UI consistency, we revert to default state (FS_SETTINGS) after clearing
            // the fragment to prevent fragments overlapping crbug.com/511065590.
            if (mFragmentState == FS_SEARCH && !showingMain) {
                exitSearchState();
                mUpdateFirstVisibleTitle.onResult(0);
                return;
            }

            if (mFragmentState == FS_SEARCH || mFragmentState == FS_RESULTS) {
                if (showingMain) {
                    // Results in the detail pane should be slided in to be visible if the pane
                    // is showing main settings.
                    SlidingPaneLayout slidingPane =
                            mMultiColumnSettings.getSlidingPaneLayoutOrNull();
                    if (slidingPane != null) {
                        slidingPane.openPane();
                        mPaneOpenedBySearch = true;
                    }
                }
            }
        }
    }

    private static boolean isVisible(View view) {
        return view.getVisibility() == View.VISIBLE;
    }

    /**
     * Single source of truth for whether the toolbar options menu should be visible. The menu is
     * hidden during Search ({@link #FS_SEARCH}). During Results ({@link #FS_RESULTS}) and for
     * SettingsInTab in {@link #FS_SETTINGS}, it is visible only when the options menu has visible
     * items (for example, the delete icon on payment card editors or a local search action).
     */
    private boolean shouldShowOptionsMenu() {
        return switch (mFragmentState) {
            case FS_SEARCH -> false;
            case FS_RESULTS -> hasVisibleMenuItems(mActionBar.getMenu());
            case FS_SETTINGS -> !mShownInTab || hasVisibleMenuItems(mActionBar.getMenu());
            default -> false;
        };
    }

    private static boolean hasVisibleMenuItems(@Nullable Menu menu) {
        if (menu == null || menu.size() == 0) return false;

        for (int i = 0; i < menu.size(); i++) {
            MenuItem item = menu.getItem(i);
            if (item.isVisible()) return true;
        }
        return false;
    }

    private void setSearchBoxVerticalMargin(View searchBox, boolean multiColumn) {
        var lp = (ViewGroup.MarginLayoutParams) searchBox.getLayoutParams();
        lp.topMargin = multiColumn ? 0 : getPixelSize(R.dimen.settings_search_ui_top_margin);
        lp.bottomMargin = multiColumn ? 0 : getPixelSize(R.dimen.settings_search_ui_bottom_margin);
        searchBox.setLayoutParams(lp);
    }

    private void setUpQueryEdit(EditText queryEdit) {
        // Prevents the fullscreen "Extract Mode" in landscape.
        queryEdit.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        queryEdit.addTextChangedListener(
                new TextWatcher() {
                    @Override
                    public void beforeTextChanged(
                            CharSequence s, int start, int count, int after) {}

                    @Override
                    public void onTextChanged(CharSequence s, int start, int before, int count) {}

                    @Override
                    public void afterTextChanged(Editable s) {
                        updateClearTextButton(s);
                        onQueryUpdated(s.toString().trim());
                    }
                });
        queryEdit.setOnFocusChangeListener(
                new View.OnFocusChangeListener() {
                    @Override
                    public void onFocusChange(View v, boolean hasFocus) {
                        if (hasFocus && mFragmentState == FS_RESULTS) {
                            // When tapping on search UI while browsing search results, pop the
                            // backstacks all the way back to showing the search result fragment.
                            FragmentManager fragmentManager =
                                    assumeNonNull(getSettingsFragmentManager());
                            fragmentManager.popBackStack(
                                    RESULT_BACKSTACK, FragmentManager.POP_BACK_STACK_INCLUSIVE);
                            setFragmentState(FS_SEARCH);
                        }
                    }
                });
        // When settings is shown in a tab, switching away from the tab detaches the page's views
        // and switching back re-attaches them. CompositorViewHolder then calls requestFocus() on
        // the page, which gives focus to its first focusable descendant. While browsing search
        // results in two-column mode that is this query field, and the focus listener above would
        // treat it as a tap and pop the result the user was viewing. Keep the query field from
        // taking focus until the re-attach has finished. See crbug.com/573289137.
        queryEdit.addOnAttachStateChangeListener(
                new View.OnAttachStateChangeListener() {
                    @Override
                    public void onViewAttachedToWindow(View v) {
                        if (mFragmentState != FS_RESULTS) return;

                        // setFocusable(false) also clears focusableInTouchMode, and
                        // setFocusableInTouchMode(true) restores both.
                        v.setFocusable(false);
                        mHandler.post(() -> v.setFocusableInTouchMode(true));
                    }

                    @Override
                    public void onViewDetachedFromWindow(View v) {}
                });
        queryEdit.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        String orgText = info.getText() == null ? "" : info.getText().toString();
                        info.setText(
                                mActivity.getString(R.string.search_in_settings_hint, orgText));
                    }
                });
    }

    private void onQueryUpdated(String query) {
        if (mFragmentState == FS_SEARCH) {
            performSearch(query, SettingsSearchCoordinator.this::displayResultsFragment);
        }
    }

    public void onTitleTapped(@Nullable String entryName) {
        // Tap on the title 'Search results' should set the state to 'SEARCH'.
        if (RESULT_BACKSTACK.equals(entryName)) setFragmentState(FS_SEARCH);
    }

    /**
     * Performs search by sending the query to search backend.
     *
     * @param query The search query the user entered.
     * @param callback The callback function to be executed when results are available.
     */
    void performSearch(String query, SearchCallback callback) {
        if (mSearchRunnable != null) {
            // Debouncing to avoid initiating search for each keystroke entered fast.
            // We sets some delay before initiating search (see postDelayed() below) so that
            // we can perform search only when user is likely to have typed the entire query.
            mHandler.removeCallbacks(mSearchRunnable);
            mSearchRunnable = null;
        }
        if (!query.isEmpty()) {
            mQueryEntered = true;
            mSearchRunnable =
                    () ->
                            callback.onSearchResults(
                                    ensureIndexBuilt(mActivity, mProfile).search(query));
            mHandler.postDelayed(mSearchRunnable, 200);
        } else if (mQueryEntered) {
            // Do this only after a query has been entered at least once.
            clearFragment(
                    R.drawable.settings_zero_state, /* addToBackStack= */ false, emptyRunnable());
        }
    }

    /**
     * Displays the search results in {@link SearchResultsPreferenceFragment} for users to browse
     * and open them.
     *
     * @param results search results to display.
     */
    @VisibleForTesting(otherwise = PRIVATE)
    void displayResultsFragment(SearchResults results) {
        mSearchRunnable = null;
        mExitReasonLogged = false;
        mResultReturned = !results.getItems().isEmpty();

        if (!mResultReturned) {
            clearFragment(
                    R.drawable.settings_no_match,
                    /* addToBackStack= */ false,
                    this::openHelpCenter);
            return;
        }

        // Create a new instance of the fragment and pass the results
        SearchResultsPreferenceFragment resultsFragment = new SearchResultsPreferenceFragment();
        resultsFragment.setPreferenceData(results.groupByHeader());
        resultsFragment.setSelectedCallback(this::onResultSelected);

        // Get the FragmentManager and replace the current fragment in the container
        FragmentManager fragmentManager = assumeNonNull(getSettingsFragmentManager());
        fragmentManager
                .beginTransaction()
                .replace(R.id.preferences_detail, resultsFragment, RESULT_FRAGMENT)
                .setReorderingAllowed(true)
                .commit();
    }

    /**
     * Called when a preference is chosen from search results. Open the associated fragment or
     * activity, and if possible, scrolls to the chosen item and highlights it.
     *
     * @param preferenceFragment Package name of the Fragment containing the chosen setting.
     * @param highlight Whether or not to highlight the item.
     * @param entry Entry data from the index.
     */
    private void onResultSelected(
            @Nullable String preferenceFragment, boolean highlight, SettingsIndexData.Entry entry) {
        RecordHistogram.recordEnumeratedHistogram(
                "Settings.Search.ExitReason", ExitReason.CLICKED_RESULT, ExitReason.COUNT);
        mExitReasonLogged = true; // Avoid double-logging when search is exited
        RecentSearchQueue.getInstance(mProfile).add(entry);
        EditText queryEdit = requireViewById(R.id.search_query);
        KeyboardUtils.hideAndroidSoftKeyboard(queryEdit);
        if (preferenceFragment == null) {
            if (MainSettings.openSearchResult(
                    mActivity,
                    mProfile,
                    entry.key,
                    entry.extras,
                    mModalDialogManagerSupplier.asNonNull().get(),
                    mShownInTab)) {
                enterResultState();
            }
            return;
        }

        try {
            Class<?> fragment = Class.forName(preferenceFragment);
            Constructor<?> constructor = fragment.getConstructor();
            var f = (Fragment) constructor.newInstance();
            f.setArguments(entry.extras);
            FragmentManager fragmentManager = assumeNonNull(getSettingsFragmentManager());
            fragmentManager
                    .beginTransaction()
                    .replace(R.id.preferences_detail, f)
                    .addToBackStack(RESULT_BACKSTACK)
                    .setReorderingAllowed(true)
                    .commit();

            // Scroll to the chosen preference after the new fragment is ready.
            if (highlight && (f instanceof PreferenceFragmentCompat pf)) {
                fragmentManager.registerFragmentLifecycleCallbacks(
                        new FragmentManager.FragmentLifecycleCallbacks() {
                            @Override
                            public void onFragmentAttached(
                                    FragmentManager fm, Fragment f, Context context) {
                                mHandler.post(
                                        () ->
                                                mContainmentHelper.scrollAndHighlightItem(
                                                        pf,
                                                        entry.key,
                                                        entry.highlightKey,
                                                        entry.subViewPos));
                                fm.unregisterFragmentLifecycleCallbacks(this);
                            }
                        },
                        false);
            }
        } catch (ClassNotFoundException
                | InstantiationException
                | NoSuchMethodException
                | IllegalAccessException
                | InvocationTargetException e) {
            Log.e(TAG, "Search result fragment cannot be opened: " + preferenceFragment);
            return;
        }

        enterResultState();
    }

    private void enterResultState() {
        setFragmentState(FS_RESULTS);
        if (mUseMultiColumn) {
            requireViewById(R.id.search_query).clearFocus();
        } else {
            // In single-column mode, search UI is hidden and title is shown instead in the toolbar.
            requireViewById(R.id.search_query_container).setVisibility(View.GONE);
        }
        showBackArrowInSingleColumnMode(true);
        mContainmentHelper.turnOffHighlight();
    }

    public void onStop() {
        RecentSearchQueue.getInstance(mProfile).flushIfDirty();
    }

    public void onSaveInstanceState(Bundle outState) {
        outState.putInt(KEY_FRAGMENT_STATE, mFragmentState);
        outState.putBoolean(KEY_PANE_OPENED_BY_SEARCH, mPaneOpenedBySearch);
        outState.putBoolean(KEY_FIRST_UI_ENTERED, mFirstUiEntered);
        outState.putBoolean(KEY_RESULT_RETURNED, mResultReturned);
        outState.putBoolean(KEY_EXIT_REASON_LOGGED, mExitReasonLogged);
        EditText queryEdit = findViewById(R.id.search_query);
        String queryText = queryEdit != null ? queryEdit.getText().toString() : null;
        if (!TextUtils.isEmpty(queryText)) {
            outState.putString(KEY_QUERY, queryText);
            outState.putInt(
                    KEY_SELECTION_START, queryEdit != null ? queryEdit.getSelectionStart() : 0);
            outState.putInt(KEY_SELECTION_END, queryEdit != null ? queryEdit.getSelectionEnd() : 0);
        }
    }

    public void destroy() {
        resetSearchBoxScrollState();
        observeMainSettingsListScroll(null, null);
        if (mBackActionCallback != null) {
            mBackActionCallback.remove();
            mBackActionCallback = null;
        }
        // Title supplier should be nulled out as we step out of Settings for cleanup.
        SearchResultsPreferenceFragment.reset();
        SettingsIndexDataHolder.resetForProfile(mProfile);
        mHandler.removeCallbacksAndMessages(null);
        mContainmentHelper.destroy();

        RecentSearchQueue.getInstance(mProfile).persistToDiskAndReset();
        if (mFragmentState != FS_SETTINGS) {
            logExitReason();
        }
        mIsDestroyed = true;
    }

    private void restoreRecentSearches() {
        try {
            RecentSearchQueue.getInstance(mProfile).restoreFromDisk();
        } catch (IllegalArgumentException e) {
            ChromePureJavaExceptionReporter.reportJavaException(e);
        }
    }

    public int getFragmentStateForTesting() {
        return mFragmentState;
    }

    public boolean isSearchPendingForTesting() {
        return mSearchRunnable != null;
    }

    public boolean isSearchBoxReadyForTesting() {
        View searchBox = findViewById(R.id.search_box);
        return searchBox != null
                && searchBox.isShown()
                && (mUseMultiColumn
                        || (!mIsSearchBoxTransitioning
                                && mSingleColumnWidthInitialized
                                && mSlideState == MultiColumnSettings.SlideState.CLOSED));
    }

    public boolean isDetailPaneOpenForTesting() {
        return mMultiColumnSettings.isLayoutOpen();
    }

    public @Nullable Fragment getDetailFragmentForTesting() {
        FragmentManager fm = getSettingsFragmentManager();
        return fm != null ? fm.findFragmentById(R.id.preferences_detail) : null;
    }

    boolean hasRecentSearchEntriesForTesting() {
        return !RecentSearchQueue.getInstance(mProfile).isEmpty();
    }

    void setUseMultiColumnForTesting(boolean useMultiColumn) {
        mUseMultiColumn = useMultiColumn;
    }
}
