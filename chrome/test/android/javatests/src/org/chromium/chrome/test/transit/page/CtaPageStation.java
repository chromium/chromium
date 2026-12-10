// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.hamcrest.Matchers.is;

import static org.chromium.base.test.transit.ViewSpec.viewSpec;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNtpUrl;

import android.app.Activity;
import android.os.SystemClock;
import android.view.KeyEvent;
import android.view.View;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.base.DeviceInfo;
import org.chromium.base.TriStateUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.transit.ViewSpec;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.SoftKeyboardFacility;
import org.chromium.chrome.test.transit.hub.IncognitoTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherStation;
import org.chromium.chrome.test.transit.hub.TabThumbnailsLoadedCondition;
import org.chromium.chrome.test.transit.layouts.LayoutTypeVisibleCondition;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.omnibox.FakeOmniboxSuggestions;
import org.chromium.chrome.test.transit.omnibox.OmniboxFacility;
import org.chromium.chrome.test.transit.signin.SignedOutAccountMenuFacility;
import org.chromium.chrome.test.transit.tab_search.TabSearchOverlayFacility;
import org.chromium.chrome.test.transit.tab_strip.TabStripFacility;
import org.chromium.chrome.test.transit.tabmodel.TabAddedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabClosingCondition;
import org.chromium.chrome.test.transit.tabmodel.TabThumbnailsCapturedCarryOn;
import org.chromium.chrome.test.transit.toolbar.ToolbarFacility;
import org.chromium.chrome.test.transit.vertical_tabs.VerticalTabsFacility;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.content_public.browser.test.util.TouchCommon;

import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Supplier;

/**
 * The screen that shows a web or native page with the toolbar within a tab.
 *
 * <p>Contains extra configurable Conditions such as waiting for a tab to be created, selected, have
 * the expected title, etc.
 */
public class CtaPageStation extends BasePageStation<ChromeTabbedActivity> {
    private static final String SEARCH_PATH = "/search";
    private static final String SEARCH_QUERY_PARAM = "q";
    public static final ViewSpec<UrlBar> URL_BAR = viewSpec(UrlBar.class, withId(R.id.url_bar));
    public static final ViewSpec<View> TOOLBAR_MIC_BUTTON =
            viewSpec(
                    withId(R.id.optional_toolbar_button),
                    withContentDescription(R.string.accessibility_toolbar_btn_mic));

    private final ToolbarFacility mToolbar;

    /** Prefer the CtaPageStation's subclass |newBuilder()|. */
    public static Builder<CtaPageStation> newGenericBuilder() {
        return new Builder<>(CtaPageStation::new);
    }

    /** Use the CtaPageStation's subclass |newBuilder()|. */
    protected CtaPageStation(Config config) {
        this(config, new ToolbarFacility());
    }

    /**
     * Use the CtaPageStation's subclass |newBuilder()|.
     *
     * @param defaultToolbar the ToolbarFacility entered by default with this Station.
     */
    protected CtaPageStation(Config config, ToolbarFacility defaultToolbar) {
        super(ChromeTabbedActivity.class, config);

        declareEnterCondition(
                new LayoutTypeVisibleCondition(mActivityElement, LayoutType.BROWSING));

        mToolbar = declareDefaultChild(defaultToolbar);
    }

    /** Returns the ACTIVE toolbar of this Station. */
    public ToolbarFacility getToolbar() {
        ToolbarFacility activeToolbar = getActiveFacility(ToolbarFacility.class);
        assert activeToolbar != null : getName() + " has no active ToolbarFacility";
        return activeToolbar;
    }

    /**
     * Returns the ToolbarFacility entered by default with this Station, e.g. to skip it with {@link
     * Outcome#withoutDefaultChild} before the Station is entered.
     */
    public ToolbarFacility getDefaultToolbar() {
        return mToolbar;
    }

    /**
     * Clicks the mic button in the toolbar, expecting to navigate to a search results page.
     *
     * @param query the query to expect in the search URL
     * @return the {@link WebPageStation} representing the search results page
     */
    public WebPageStation clickToolbarMicToSearchPage(String query) {
        return getToolbar()
                .optionalToolbarMicButtonElement
                .clickTo()
                .reach(searchResultsPage(query));
    }

    /** Outcome: this tab shows the search results page for |query|. */
    public Outcome<WebPageStation> searchResultsPage(String query) {
        // TODO(b/543914644): Create a method for verifying url args directly.
        return WebPageStation.at(SEARCH_PATH + "?" + SEARCH_QUERY_PARAM + "=" + query)
                .inSameTab(this);
    }

    /** Long presses the tab switcher button to open the action menu. */
    public TabSwitcherActionMenuFacility openTabSwitcherActionMenu() {
        return getToolbar()
                .tabSwitcherButtonElement
                .longPressTo()
                .enterFacility(new TabSwitcherActionMenuFacility());
    }

    /** Opens the app menu by pressing the toolbar "..." button */
    public PageAppMenuFacility<CtaPageStation> openGenericAppMenu() {
        return getToolbar().menuButtonElement.clickTo().enterFacility(new PageAppMenuFacility<>());
    }

    /**
     * Opens the account menu popup by clicking the toolbar sign-in button on desktop while signed
     * out.
     */
    public SignedOutAccountMenuFacility openSignedOutAccountMenu() {
        assert DeviceInfo.isDesktop() : "The account menu is only available on desktop";
        assert SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU)
                : "The account menu requires SIGNIN_BUTTON_PROFILE_MENU";
        return getToolbar()
                .signinButtonElement
                .clickTo()
                .enterFacility(new SignedOutAccountMenuFacility());
    }

    /**
     * Expects the horizontal tab strip. Only tablets and desktop have one.
     *
     * <p>Each call enters a new {@link TabStripFacility}, so keep the returned one instead of
     * calling this again on the same Station.
     */
    public TabStripFacility<CtaPageStation> expectTabStrip() {
        assert getActivity().isTablet() : "The tab strip is only shown on tablets and desktop";
        return noopTo().enterFacility(new TabStripFacility<>());
    }

    /**
     * Expects the vertical tabs rail, shown instead of the horizontal tab strip when vertical tabs
     * are enabled.
     */
    public VerticalTabsFacility<CtaPageStation> expectVerticalTabs() {
        return noopTo().enterFacility(new VerticalTabsFacility<>());
    }

    /**
     * Opens the Tab Search overlay by clicking the tab search button in the horizontal tab strip.
     *
     * <p>With vertical tabs, use {@link VerticalTabsFacility#openTabSearchOverlay()}.
     */
    public TabSearchOverlayFacility<CtaPageStation> openTabSearchOverlay() {
        assert ChromeFeatureList.sTabSearchForDesktop.isEnabled();
        return expectTabStrip().openTabSearchOverlay();
    }

    /** Opens the Tab Search overlay via keyboard shortcut (Ctrl+Shift+A). */
    public TabSearchOverlayFacility<CtaPageStation> openTabSearchOverlayViaShortcut() {
        assert ChromeFeatureList.sTabSearchForDesktop.isEnabled();
        return runOnUiThreadTo(
                        () -> {
                            ChromeTabbedActivity activity = getActivity();
                            long now = SystemClock.uptimeMillis();
                            int metaState = KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON;
                            activity.dispatchKeyEvent(
                                    new KeyEvent(
                                            now,
                                            now,
                                            KeyEvent.ACTION_DOWN,
                                            KeyEvent.KEYCODE_A,
                                            0,
                                            metaState));
                            activity.dispatchKeyEvent(
                                    new KeyEvent(
                                            now,
                                            now,
                                            KeyEvent.ACTION_UP,
                                            KeyEvent.KEYCODE_A,
                                            0,
                                            metaState));
                        })
                .withTimeout(TabSearchOverlayFacility.OPEN_TIMEOUT_MS)
                .enterFacility(new TabSearchOverlayFacility<>());
    }

    /** Shortcut to open a new tab programmatically as if selecting "New Tab" from the app menu. */
    public RegularNewTabPageStation openNewTabFast() {
        return openNewTabFastTo().reach(RegularNewTabPageStation.openedInNewTabFrom(this));
    }

    /** Trigger to open a new tab programmatically as if selecting "New Tab" from the app menu. */
    @CheckReturnValue
    public TripBuilder openNewTabFastTo() {
        assert !mIsIncognito || !IncognitoUtils.shouldOpenIncognitoAsWindow()
                : "Regular tabs can only be opened in regular (non-incognito) windows.";
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_tab_menu_id, this);
    }

    /**
     * Shortcut to open the native NTP in a new tab programmatically, even with the WebUI NTP
     * override.
     */
    public RegularNewTabPageStation openNativeNtpInNewTabFast() {
        assert !mIsIncognito : "Opens the regular native NTP, so start from a regular tab.";
        return openFakeLink(
                getOriginalNativeNtpUrl(), RegularNewTabPageStation.newNativeNtpBuilder());
    }

    /**
     * Shortcut to open a new incognito tab programmatically as if selecting "New Incognito Tab"
     * from the app menu.
     */
    public IncognitoNewTabPageStation openNewIncognitoTabFast() {
        assert mIsIncognito || !IncognitoUtils.shouldOpenIncognitoAsWindow()
                : "Incognito tabs can only be opened in incognito windows.";
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_incognito_tab_menu_id, this)
                .reach(IncognitoNewTabPageStation.newBuilder().inNewTab());
    }

    /**
     * Shortcut to open a new window programmatically as if selecting "New Window" from the app
     * menu.
     */
    public RegularNewTabPageStation openNewWindowFast() {
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_window_menu_id, this)
                .reach(RegularNewTabPageStation.newBuilder().inNewWindow());
    }

    /**
     * Shortcut to open a new incognito window programmatically as if selecting "New Incognito
     * Window" from the app menu.
     */
    public IncognitoNewTabPageStation openNewIncognitoWindowFast() {
        return ChromeTriggers.invokeCustomMenuActionTo(R.id.new_incognito_window_menu_id, this)
                .reach(IncognitoNewTabPageStation.newBuilder().inNewWindow());
    }

    /**
     * Creates a new secondary profile and opens a new window bound to it, arriving at its NTP.
     * Callers must enable {@code AndroidMultiprofile} and either use {@link
     * org.chromium.chrome.test.transit.MultiProfileCleanupRule} (batched with
     * {@code @Batch(Batch.PER_CLASS)}) or be {@code @DoNotBatch}.
     */
    public RegularNewTabPageStation openNewWindowInNewProfileFast(String profileName) {
        assert profileName != null && !profileName.isEmpty() : "Expected a non-empty profile name";
        assert ChromeFeatureList.sAndroidMultiprofile.isEnabled()
                : "Requires ChromeFeatureList.ANDROID_MULTIPROFILE";
        assert MultiWindowUtils.isMultiInstanceApi31Enabled() : "Requires multi-instance API 31+";
        AtomicReference<@Nullable Profile> created = new AtomicReference<>();
        AtomicReference<@Nullable String> error = new AtomicReference<>();
        return runOnUiThreadTo(
                        () -> {
                            ChromeTabbedActivity activity = getActivity();
                            ProfileManager.createMultiProfileAsync(
                                    profileName,
                                    profile -> {
                                        if (profile == null) {
                                            error.set("createMultiProfileAsync returned null");
                                            return;
                                        }
                                        boolean launched =
                                                MultiInstanceOrchestratorFactory.getInstance()
                                                        .createNewWindow(
                                                                activity,
                                                                profile,
                                                                /* additionalIntentExtras= */ null,
                                                                /* startActivityOptions= */ null,
                                                                NewWindowAppSource.ACCOUNT_MENU);
                                        if (!launched) {
                                            error.set("createNewWindow returned false");
                                            return;
                                        }
                                        created.set(profile);
                                    });
                        })
                .reach(
                        RegularNewTabPageStation.newBuilder()
                                .inNewWindow(created::get)
                                .andWaitFor(
                                        SimpleConditions.instrumentationThreadCondition(
                                                "Secondary profile window launched",
                                                () -> {
                                                    String err = error.get();
                                                    if (err != null) return Condition.error(err);
                                                    return created.get() == null
                                                            ? Condition.awaiting("Creating profile")
                                                            : Condition.fulfilled();
                                                })));
    }

    /**
     * Opens a new tab programmatically as if selecting "New Tab" from the app menu, or opens a new
     * window if we are currently in an incognito window that cannot open regular tabs.
     */
    public RegularNewTabPageStation openNewTabOrWindowFast() {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow() && mIsIncognito) {
            return openNewWindowFast();
        } else {
            return openNewTabFast();
        }
    }

    /**
     * Opens a new incognito tab programmatically as if selecting "New Incognito Tab" from the app
     * menu, or opens a new incognito window if we are currently in a regular window that cannot
     * open incognito tabs.
     */
    public IncognitoNewTabPageStation openNewIncognitoTabOrWindowFast() {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow() && !mIsIncognito) {
            return openNewIncognitoWindowFast();
        } else {
            return openNewIncognitoTabFast();
        }
    }

    /** Shortcut to select a different tab programmatically. */
    public <T extends CtaPageStation> T selectTabFast(
            Tab tabToSelect, Supplier<Builder<T>> pageStationFactory) {
        return pageStationFactory
                .get()
                .withIncognito(tabToSelect.isIncognitoBranded())
                .inSelectedTab()
                .after(
                        runOnUiThreadTo(
                                () ->
                                        TabModelUtils.selectTabById(
                                                getTabModelSelector(),
                                                tabToSelect.getId(),
                                                TabSelectionType.FROM_USER)));
    }

    /** The current tab starts closing and the next tab in the same TabModel is selected. */
    public <T extends CtaPageStation> Outcome<T> nextTabSelected(Builder<T> nextPageBuilder) {
        return nextPageBuilder
                .withIncognito(isIncognito())
                .inSelectedTab()
                .andWaitFor(new TabClosingCondition(tabModelElement));
    }

    /** Outcome: a new background tab is added to this TabModel and loads |expectedUrl|. */
    public Outcome<Tab> backgroundTabLoaded(String expectedUrl) {
        return backgroundTabLoaded(getTabModel(), expectedUrl);
    }

    /**
     * Outcome: a new tab is added to |tabModel| and loads |expectedUrl|.
     *
     * <p>Doesn't need an active Station, e.g. for a window behind another one (not RESUMED).
     */
    public static Outcome<Tab> backgroundTabLoaded(TabModel tabModel, String expectedUrl) {
        TabAddedCondition tabAdded = new TabAddedCondition(1, () -> tabModel);
        return Outcome.waitFor(
                        tabAdded,
                        new PageLoadedCondition(
                                tabAdded, TriStateUtils.from(tabModel.isOffTheRecord())),
                        new PageUrlCondition(is(expectedUrl), tabAdded))
                .returning(tabAdded);
    }

    /**
     * Another existing tab is selected and restores its Omnibox input, so the Omnibox is focused.
     * |pageBuilder| should expect the Omnibox focused, e.g. with an {@link OmniboxFacility}.
     */
    public <T extends CtaPageStation> Outcome<T> tabSelectedWithOmniboxFocused(
            Builder<T> pageBuilder) {
        return withOmniboxFocused(
                pageBuilder.withIncognito(mIsIncognito).inSelectedTab(), getActivity());
    }

    /**
     * |page| is reached with the Omnibox focused. Phones hide the toolbar buttons while focused, so
     * {@link #getDefaultToolbar()} is skipped there.
     */
    protected static <T extends CtaPageStation> Outcome<T> withOmniboxFocused(
            Outcome<T> page, ChromeTabbedActivity activity) {
        return activity.isTablet() ? page : page.withoutDefaultChild(p -> p.getDefaultToolbar());
    }

    /**
     * Closes the current tab programmatically, without undo, and arrives at the tab selected next
     * in the same TabModel.
     *
     * <p>Programmatic version of {@link
     * TabSwitcherActionMenuFacility#selectCloseTabAndDisplayAnotherTab(Builder)}.
     */
    public <T extends CtaPageStation> T closeCurrentTabFast(Builder<T> nextPageBuilder) {
        return ChromeTriggers.closeCurrentTabTo(this).reach(nextTabSelected(nextPageBuilder));
    }

    /**
     * Closes the last tab programmatically, without undo, and arrives at the empty tab switcher.
     *
     * <p>Programmatic version of {@link
     * TabSwitcherActionMenuFacility#selectCloseTabAndDisplayTabSwitcher()}; also uses {@link
     * TabClosingSource#GRID_TAB_SWITCHER}, so the window stays open.
     */
    public RegularTabSwitcherStation closeLastTabToTabSwitcherFast() {
        return ChromeTriggers.closeCurrentTabTo(this, TabClosingSource.GRID_TAB_SWITCHER)
                .reach(RegularTabSwitcherStation.afterClosingLastTab(this));
    }

    /** Opens the tab switcher by pressing the toolbar tab switcher button. */
    public RegularTabSwitcherStation openRegularTabSwitcher() {
        assert !mIsIncognito;
        return clickTabSwitcherButtonTo()
                .arriveAt(RegularTabSwitcherStation.from(getTabModelSelector()));
    }

    /** Opens the incognito tab switcher by pressing the toolbar tab switcher button. */
    public IncognitoTabSwitcherStation openIncognitoTabSwitcher() {
        assert mIsIncognito;
        return clickTabSwitcherButtonTo()
                .arriveAt(IncognitoTabSwitcherStation.from(getTabModelSelector()));
    }

    /** Start a Trip pressing the toolbar tab switcher button. */
    public TripBuilder clickTabSwitcherButtonTo() {
        return getToolbar().tabSwitcherButtonElement.clickTo();
    }

    /**
     * Opens the regular tab switcher and waits for all tab thumbnails to be captured and loaded.
     */
    public RegularTabSwitcherStation openRegularTabSwitcherWithThumbnails() {
        return openTabSwitcherWithThumbnails(
                RegularTabSwitcherStation.from(getTabModelSelector()), /* isIncognito= */ false);
    }

    /**
     * Opens the incognito tab switcher and waits for all tab thumbnails to be captured and loaded.
     */
    public IncognitoTabSwitcherStation openIncognitoTabSwitcherWithThumbnails() {
        return openTabSwitcherWithThumbnails(
                IncognitoTabSwitcherStation.from(getTabModelSelector()), /* isIncognito= */ true);
    }

    private <T extends TabSwitcherStation> T openTabSwitcherWithThumbnails(
            T destination, boolean isIncognito) {
        assert mIsIncognito == isIncognito;
        assert destination.recyclerViewElement != null;
        return clickTabSwitcherButtonTo()
                .enterStateAnd(new TabThumbnailsCapturedCarryOn(getTabModelSelector(), isIncognito))
                .waitForAnd(new TabThumbnailsLoadedCondition(destination.recyclerViewElement))
                .arriveAt(destination);
    }

    /** Loads a |url| leading to a web page in the same tab and waits to transition. */
    public WebPageStation loadWebPageProgrammatically(String url) {
        return loadPageProgrammatically(url, WebPageStation.newBuilder());
    }

    /** Loads the regular NTP in the same tab and waits to transition. */
    public RegularNewTabPageStation loadNtp() {
        String ntpUrl =
                UrlOverrideUtils.isWebUiNtpOverrideEnabled()
                        ? getOriginalNtpUrl()
                        : getOriginalNativeNtpUrl();
        return loadPageProgrammatically(ntpUrl, RegularNewTabPageStation.newBuilder());
    }

    /**
     * Loads the native NTP in the same tab and waits to transition, even with the WebUI NTP
     * override.
     */
    public RegularNewTabPageStation loadNativeNtp() {
        return loadPageProgrammatically(
                getOriginalNativeNtpUrl(), RegularNewTabPageStation.newNativeNtpBuilder());
    }

    public WebPageStation loadAboutBlank() {
        return loadWebPageProgrammatically("about:blank");
    }

    /** Loads a |url| in another tab as if a link was clicked and waits to transition. */
    public <T extends CtaPageStation> T openFakeLink(String url, Builder<T> builder) {
        return runOnUiThreadTo(
                        () ->
                                getActivity()
                                        .getTabCreator(mIsIncognito)
                                        .launchUrl(url, TabLaunchType.FROM_LINK))
                .reach(
                        builder.withIncognito(mIsIncognito)
                                .withExpectedUrlSubstring(url)
                                .inNewTab());
    }

    /**
     * Loads a |url| in another tab leading to a webpage as if a link was clicked and waits to
     * transition.
     */
    public WebPageStation openFakeLinkToWebPage(String url) {
        return openFakeLink(url, WebPageStation.newBuilder());
    }

    /**
     * Loads a |url| in a new tab as if opened from Chrome UI and waits to transition.
     *
     * <p>Unlike {@link #openFakeLink(String, Builder)}, which inserts the new tab next to the
     * current one, this appends the new tab at the end of the tab model, like opening a new tab
     * from the app menu does.
     */
    public <T extends CtaPageStation> T openUrlInNewTab(String url, Builder<T> builder) {
        return runOnUiThreadTo(
                        () ->
                                getActivity()
                                        .getTabCreator(mIsIncognito)
                                        .launchUrl(url, TabLaunchType.FROM_CHROME_UI))
                .reach(
                        builder.withIncognito(mIsIncognito)
                                .withExpectedUrlSubstring(url)
                                .inNewTab());
    }

    /**
     * Loads a |url| in a new tab leading to a webpage as if opened from Chrome UI and waits to
     * transition. The new tab is appended at the end of the tab model.
     */
    public WebPageStation openWebPageInNewTab(String url) {
        return openUrlInNewTab(url, WebPageStation.newBuilder());
    }

    /** Click the URL bar or Search Box to enter the Omnibox. */
    public OmniboxFacility openOmnibox() {
        return openOmnibox(/* fakeSuggestions= */ null);
    }

    /**
     * Click the URL bar or Search Box to enter the Omnibox.
     *
     * @param fakeSuggestions If non-null, fake suggestions expected to be shown in the Omnibox.
     */
    public OmniboxFacility openOmnibox(@Nullable FakeOmniboxSuggestions fakeSuggestions) {
        OmniboxFacility omniboxFacility = new OmniboxFacility(fakeSuggestions);
        SoftKeyboardFacility softKeyboard = new SoftKeyboardFacility();

        // The Omnibox opens and so does the soft keyboard.
        clickUrlBarOrSearchBarTo()
                .withPossiblyAlreadyFulfilled()
                .enterFacilities(omniboxFacility, softKeyboard);

        // Close the soft keyboard before returning since autocomplete doesn't work well with the
        // GBoard displayed in the 12L AVD image (android_32_google_apis_x64_foldable_*.textpb).
        softKeyboard.close();

        return omniboxFacility;
    }

    /** Trigger to click the URL bar or Search Box to enter the Omnibox. */
    protected TripBuilder clickUrlBarOrSearchBarTo() {
        throw new UnsupportedOperationException(
                "Url bar / search box ViewElement not yet added to " + this.getClass());
    }

    /** Move to next tab by swiping the toolbar left. */
    public TripBuilder swipeToolbarToNextTabTo() {
        return swipeToolbarTo(/* directionRight= */ false);
    }

    /** Move to previous tab by swiping the toolbar right. */
    public TripBuilder swipeToolbarToPreviousTabTo() {
        return swipeToolbarTo(/* directionRight= */ true);
    }

    /** Move to previous tab by swiping the toolbar right. */
    public WebPageStation swipeToolbarToPreviousTab(WebPageStation pageStation) {
        return pageStation
                .swipeToolbarToPreviousTabTo()
                .reach(
                        WebPageStation.newBuilder()
                                .withIncognito(pageStation.isIncognito())
                                .inSelectedTab());
    }

    /** Move to next tab by swiping the toolbar left. */
    public WebPageStation swipeToolbarToNextTab(WebPageStation pageStation) {
        return pageStation
                .swipeToolbarToNextTabTo()
                .reach(
                        WebPageStation.newBuilder()
                                .withIncognito(pageStation.isIncognito())
                                .inSelectedTab());
    }

    public TripBuilder swipeToolbarTo(boolean directionRight) {
        // Read the toolbar before the Trip: the trigger runs once it is TRANSITIONING_FROM.
        View toolbarView = getToolbar().toolbarElement.value();
        ToolbarSwipeCoordinates coords = new ToolbarSwipeCoordinates(toolbarView, directionRight);

        return runTo(
                        () ->
                                TouchCommon.performDrag(
                                        toolbarView,
                                        coords.mFromX,
                                        coords.mToX,
                                        coords.mY,
                                        coords.mY,
                                        ToolbarSwipeCoordinates.STEP_COUNT,
                                        500))
                .withPossiblyAlreadyFulfilled();
    }

    /** Start moving to previous tab by swiping the toolbar right, but do not finish the swipe. */
    public SwipingToTabFacility swipeToolbarToPreviousTabPartial() {
        return swipeToolbarPartial(/* directionRight= */ true);
    }

    private SwipingToTabFacility swipeToolbarPartial(boolean directionRight) {
        ToolbarSwipeCoordinates coords =
                new ToolbarSwipeCoordinates(getToolbar().toolbarElement.value(), directionRight);
        long downTime = SystemClock.uptimeMillis();
        Activity activity = getActivity();

        Runnable firstPartTrigger =
                () -> {
                    TouchCommon.dragStart(activity, coords.mFromX, coords.mY, downTime);
                    TouchCommon.dragTo(
                            activity,
                            coords.mFromX,
                            coords.mToX,
                            coords.mY,
                            coords.mY,
                            ToolbarSwipeCoordinates.STEP_COUNT,
                            downTime);
                };
        Runnable secondPartTrigger =
                () -> {
                    TouchCommon.dragEnd(activity, coords.mToX, coords.mY, downTime);
                };
        return runTo(firstPartTrigger).enterFacility(new SwipingToTabFacility(secondPartTrigger));
    }

    private static class ToolbarSwipeCoordinates {
        static final int STEP_COUNT = 25;
        final int mFromX;
        final int mToX;
        final int mY;

        private ToolbarSwipeCoordinates(View toolbar, boolean directionRight) {
            int[] toolbarPos = new int[2];
            toolbar.getLocationOnScreen(toolbarPos);
            final int width = toolbar.getWidth();
            final int height = toolbar.getHeight();

            this.mFromX = toolbarPos[0] + width / 2;
            this.mToX = toolbarPos[0] + (directionRight ? width : 0);
            this.mY = toolbarPos[1] + height / 2;
        }
    }
}
