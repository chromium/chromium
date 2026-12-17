// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import static org.hamcrest.Matchers.containsString;
import static org.junit.Assert.assertNotNull;

import android.app.Activity;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TriStateUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatusWithResult;
import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.base.test.transit.ConditionalState;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.State;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.transit.ChromeActivityTabModelBoundStation;
import org.chromium.chrome.test.transit.tabmodel.TabAddedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabSelectedCondition;
import org.chromium.chrome.test.transit.tabmodel.TabStateInitializedCondition;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Function;
import java.util.function.Supplier;

/**
 * Base class for the screen that shows a web or native page in ChromeActivity. {@link
 * CtaPageStation} subclasses this for ChromeTabbedActivity and {@link CctPageStation} for
 * CustomTabActivity.
 *
 * <p>Contains extra configurable Conditions such as waiting for a tab to be created, selected, have
 * the expected title, etc.
 *
 * @param <HostActivity> The type of activity this station is associate to.
 */
public class BasePageStation<HostActivity extends ChromeActivity>
        extends ChromeActivityTabModelBoundStation<HostActivity> {

    /** Configuration for all BasePageStation subclasses. */
    public static class Config {
        protected boolean mIsEntryPoint;
        protected Boolean mIncognito;
        protected Integer mNumTabsBeingOpened;
        protected Integer mNumTabsBeingSelected;
        protected Tab mTabAlreadySelected;
        protected String mExpectedUrlSubstring;
        protected String mExpectedTitle;
        protected boolean mAllowActivitySubclasses;

        public Config withIncognito(boolean incognito) {
            mIncognito = incognito;
            return this;
        }

        public Config withIsOpeningTabs(int numTabsBeingOpened) {
            assert numTabsBeingOpened >= 0;
            mNumTabsBeingOpened = numTabsBeingOpened;
            return this;
        }

        public Config withTabAlreadySelected(Tab currentTab) {
            mTabAlreadySelected = currentTab;
            mNumTabsBeingSelected = 0;
            return this;
        }

        public Config withIsSelectingTabs(int numTabsBeingSelected) {
            assert numTabsBeingSelected > 0
                    : "Use withIsSelectingTab() if the PageStation is still in the current tab";
            mNumTabsBeingSelected = numTabsBeingSelected;
            // Commonly already set via initFrom().
            mTabAlreadySelected = null;
            return this;
        }

        public Config withEntryPoint() {
            mNumTabsBeingOpened = 0;
            mNumTabsBeingSelected = 0;
            mIsEntryPoint = true;
            return this;
        }

        public Config withExpectedUrlSubstring(String value) {
            mExpectedUrlSubstring = value;
            return this;
        }

        public Config withExpectedTitle(String title) {
            mExpectedTitle = title;
            return this;
        }

        public Config initFrom(BasePageStation<?> previousStation) {
            if (mIncognito == null) {
                mIncognito = previousStation.mIsIncognito;
            }
            if (mNumTabsBeingOpened == null) {
                mNumTabsBeingOpened = 0;
            }
            if (mNumTabsBeingSelected == null) {
                mNumTabsBeingSelected = 0;
            }
            if (mTabAlreadySelected == null && mNumTabsBeingSelected == 0) {
                mTabAlreadySelected = previousStation.loadedTabElement.getFromPast();
            }
            // Cannot copy over facilities because we have no way to clone them. It's also not
            // obvious that we should...
            return this;
        }
    }

    /**
     * Basic builder for all BasePageStation subclasses.
     *
     * @param <PageT> the subclass of BasePageStation to build.
     */
    public static class Builder<PageT extends BasePageStation<? extends ChromeActivity>> {
        protected final Function<Config, PageT> mFactoryMethod;
        protected final Config mConfig;
        private final List<ConditionalState> mDefaultChildren = new ArrayList<>();

        public Builder(Function<Config, PageT> factoryMethod) {
            mFactoryMethod = factoryMethod;
            mConfig = new Config();
        }

        /**
         * Expect to show the first tab in the Activity.
         *
         * @deprecated Use {@link #asEntryPoint()} or {@link #inNewWindow()}.
         */
        @Deprecated
        public Builder<PageT> withEntryPoint() {
            mConfig.withEntryPoint();
            return this;
        }

        /**
         * Expect to show the same tab as |previousStation|, without it becoming selected or
         * navigating.
         *
         * @deprecated Use {@link #inSameTab(BasePageStation)}.
         */
        @Deprecated
        public Builder<PageT> initFrom(BasePageStation<?> previousStation) {
            mConfig.initFrom(previousStation);
            return this;
        }

        /**
         * Expect to show |url| as the entry point in the first tab of the Activity.
         *
         * @deprecated Use {@link #withExpectedUrlSubstring(String)} and {@link #asEntryPoint()}.
         */
        @Deprecated
        public Builder<PageT> initForEntryPointUrl(String url) {
            mConfig.withEntryPoint();
            if (mConfig.mExpectedUrlSubstring == null) {
                mConfig.withExpectedUrlSubstring(url);
            }
            return this;
        }

        /**
         * Expect to show the same tab as |previousStation|, without it becoming selected, but
         * loading |url|.
         *
         * @deprecated Use {@link #withExpectedUrlSubstring(String)} (or {@link
         *     WebPageStation#at(String)}) and {@link #inSameTab(BasePageStation)}.
         */
        @Deprecated
        public Builder<PageT> initForLoadingUrlOnSameTab(
                String url, BasePageStation<?> previousStation) {
            mConfig.initFrom(previousStation);
            if (mConfig.mExpectedUrlSubstring == null) {
                mConfig.withExpectedUrlSubstring(url);
            }
            return this;
        }

        /**
         * Expect to show a tab opened in the transition.
         *
         * @deprecated Use {@link #inNewTab()}.
         */
        @Deprecated
        public Builder<PageT> initOpeningNewTab() {
            mConfig.withIsOpeningTabs(1);
            mConfig.withIsSelectingTabs(1);
            return this;
        }

        /**
         * Expect to show an existing tab selected in the transition.
         *
         * @deprecated Use {@link #inSelectedTab()}.
         */
        @Deprecated
        public Builder<PageT> initSelectingExistingTab() {
            mConfig.withIsOpeningTabs(0);
            mConfig.withIsSelectingTabs(1);
            return this;
        }

        public Builder<PageT> withIncognito(boolean incognito) {
            mConfig.withIncognito(incognito);
            return this;
        }

        /**
         * @deprecated Use {@link #inNewTab()} or {@link #inNewTabs(int, int)}.
         */
        @Deprecated
        public Builder<PageT> withIsOpeningTabs(int numTabsBeingOpened) {
            mConfig.withIsOpeningTabs(numTabsBeingOpened);
            return this;
        }

        /**
         * Do not wait for a tab to be selected; use the current tab.
         *
         * @deprecated Use {@link #inTab(Tab)}, {@link #shownIn(Tab)} or {@link #loadedIn(Tab)}.
         */
        @Deprecated
        public Builder<PageT> withTabAlreadySelected(Tab currentTab) {
            mConfig.withIsOpeningTabs(0);
            mConfig.withTabAlreadySelected(currentTab);
            return this;
        }

        /**
         * @deprecated Use {@link #inSelectedTab()} or {@link #inNewTabs(int, int)}.
         */
        @Deprecated
        public Builder<PageT> withIsSelectingTabs(int numTabsBeingSelected) {
            mConfig.withIsSelectingTabs(numTabsBeingSelected);
            return this;
        }

        public Builder<PageT> withExpectedUrlSubstring(String value) {
            mConfig.withExpectedUrlSubstring(value);
            return this;
        }

        /**
         * Expect |url| unless {@link #withExpectedUrlSubstring} is called, e.g. by the caller of a
         * helper that loads |url| but expects a different URL to show.
         */
        public Builder<PageT> withDefaultExpectedUrlSubstring(String url) {
            if (mConfig.mExpectedUrlSubstring == null) {
                mConfig.withExpectedUrlSubstring(url);
            }
            return this;
        }

        /** Also match subclasses of the Activity class, e.g. for a test Activity. */
        public Builder<PageT> withActivitySubclassesAllowed() {
            mConfig.mAllowActivitySubclasses = true;
            return this;
        }

        public Builder<PageT> withExpectedTitle(String title) {
            mConfig.withExpectedTitle(title);
            return this;
        }

        /** Enter |facility| together with the Station, in the same Trip. */
        public Builder<PageT> withFacility(Facility<? super PageT> facility) {
            mDefaultChildren.add(facility);
            return this;
        }

        /**
         * Enter |state| together with the Station in the same Trip, with the Station as its parent
         * if it has none.
         */
        public Builder<PageT> withState(State state) {
            mDefaultChildren.add(state);
            return this;
        }

        /**
         * @deprecated Use a terminal Outcome method such as {@link #inSameTab}, {@link #inNewTab},
         *     {@link #inSelectedTab}, {@link #inTab}, {@link #asEntryPoint}, {@link #inNewWindow},
         *     {@link #inRecreatedActivity}, {@link #shownIn} or {@link #loadedIn}.
         */
        @Deprecated
        public PageT build() {
            PageT page = mFactoryMethod.apply(mConfig);
            for (ConditionalState child : mDefaultChildren) {
                page.declareDefaultChild(child);
            }
            return page;
        }

        /**
         * Outcome: the page shows in the same tab as |origin|, e.g. after a link click, a form
         * submission or going back from a screen shown over it. Not for loads that may keep the
         * URL, like reloads.
         */
        public Outcome<PageT> inSameTab(BasePageStation<?> origin) {
            return Outcome.enter(initFrom(origin).build());
        }

        /** Outcome: the page shows in a new tab, opened and selected by the Trigger. */
        public Outcome<PageT> inNewTab() {
            return inNewTabs(/* numOpened= */ 1, /* numSelected= */ 1);
        }

        /**
         * Outcome: the Trigger opens |numOpened| tabs and selects tabs |numSelected| times; the
         * page shows in the last tab selected. E.g. tabs opened in the background and the last one
         * in the foreground (1 selection), or a page opening two popups in the foreground (2).
         */
        public Outcome<PageT> inNewTabs(int numOpened, int numSelected) {
            mConfig.withIsOpeningTabs(numOpened);
            mConfig.withIsSelectingTabs(numSelected);
            return Outcome.enter(build());
        }

        /**
         * Outcome: the page shows in an existing tab selected by the Trigger, e.g. from the tab
         * switcher.
         */
        public Outcome<PageT> inSelectedTab() {
            mConfig.withIsOpeningTabs(0);
            mConfig.withIsSelectingTabs(1);
            return Outcome.enter(build());
        }

        /**
         * Outcome: the page shows in |tab|, which needs no selection, e.g. it is already selected
         * in a tab model the Trigger switches to. Incognito unless set otherwise is |tab|'s.
         */
        public Outcome<PageT> inTab(Tab tab) {
            if (mConfig.mIncognito == null) {
                mConfig.withIncognito(tab.isIncognito());
            }
            mConfig.withIsOpeningTabs(0);
            mConfig.withTabAlreadySelected(tab);
            return Outcome.enter(build());
        }

        /**
         * Outcome: the page is the first one shown by an Activity the Trigger starts, e.g. from a
         * launcher or an Intent. Use {@link #inNewWindow()} if other windows stay open.
         */
        public Outcome<PageT> asEntryPoint() {
            mConfig.withEntryPoint();
            return Outcome.enter(build());
        }

        /**
         * Outcome: hop on at the page |tab| shows, for code outside Public Transit. Reached right
         * away if it already shows; use {@link #loadedIn} to wait for a new load. |tab| must be its
         * Activity's current tab.
         *
         * <p>Typically awaited, e.g. {@code WebPageStation.at(url).shownIn(tab).await()}.
         */
        public Outcome<PageT> shownIn(Tab tab) {
            return inTab(tab).hoppingOnAt(getActivityOfTab(tab));
        }

        /**
         * Like {@link #shownIn(Tab)}, but also waits for a load in |tab| to stop, so it works for
         * loads started by the Trigger that keep the URL, such as reloads, same-URL navigations and
         * back navigations restored from the back/forward cache.
         */
        public Outcome<PageT> loadedIn(Tab tab) {
            return shownIn(tab)
                    .andWaitFor(new PageLoadStoppedCondition(tab, /* expectedUrl= */ null));
        }

        /**
         * Outcome: the page shows as the entry point of a new window (a new task). The Stations of
         * the windows already open stay active.
         */
        public Outcome<PageT> inNewWindow() {
            return asEntryPoint().inNewTask();
        }

        /**
         * Like {@link #inNewWindow()}, also waiting for the new window's original {@link Profile}
         * to match {@code expectedProfile}.
         */
        public Outcome<PageT> inNewWindow(Profile expectedProfile) {
            assert expectedProfile != null : "expectedProfile must not be null";
            return inNewWindow(() -> expectedProfile);
        }

        /**
         * Like {@link #inNewWindow()}, also waiting for the new window's original {@link Profile}
         * to match the profile supplied by {@code expectedProfileSupplier} once non-null.
         */
        public Outcome<PageT> inNewWindow(Supplier<@Nullable Profile> expectedProfileSupplier) {
            PageT dest = withEntryPoint().build();
            return Outcome.enter(dest)
                    .inNewTask()
                    .andWaitFor(
                            SimpleConditions.uiThreadCondition(
                                    "Window uses expected profile",
                                    dest.originalProfileElement,
                                    actual -> {
                                        Profile expected = expectedProfileSupplier.get();
                                        return expected == null
                                                ? Condition.awaiting("Waiting for expected profile")
                                                : Condition.whether(
                                                        expected.equals(actual),
                                                        "Expected: %s; Actual: %s",
                                                        expected.getBaseName(),
                                                        actual.getBaseName());
                                    }));
        }

        /**
         * Outcome: the page shows in a recreated Activity in the same task (e.g. after {@link
         * Activity#recreate()}, a theme change, or moving to a display of different density).
         *
         * <p>Treated as an entry point so it waits for {@link TabStateInitializedCondition} and
         * accepts either a restored or reparented tab. Other windows' Stations stay active. If the
         * selected tab is incognito (in an incognito window, or in a regular window with an
         * incognito tab selected), call {@link #withIncognito(boolean)} with true first.
         */
        public Outcome<PageT> inRecreatedActivity() {
            return asEntryPoint().inRecreatedActivity();
        }
    }

    public final Element<Tab> activityTabElement;
    public final Element<Tab> loadedTabElement;

    protected BasePageStation(Class<HostActivity> activityClass, Config config) {
        // incognito is optional and defaults to false
        super(activityClass, config.mIncognito == null ? false : config.mIncognito);
        if (config.mAllowActivitySubclasses) {
            mActivityElement.allowSubclasses();
        }

        // mNumTabsBeingOpened is required
        assert config.mNumTabsBeingOpened != null
                : "PageStation.Builder needs either 1. init_() (such as initOpeningNewTab());"
                        + " 2. withEntryPoint(); or 3. withIsOpeningTabs().";

        // mNumTabsBeingSelected is required
        assert config.mNumTabsBeingSelected != null
                : "PageStation.Builder needs either 1. init_() (such as initOpeningNewTab()); 2."
                        + " withEntryPoint(); 3. withIsSelectingTabs(); or 4."
                        + " withTabAlreadySelected().";

        // Pages must have an already selected tab, or be selecting a tab.
        assert config.mIsEntryPoint
                        || (config.mTabAlreadySelected != null)
                                != (config.mNumTabsBeingSelected != 0)
                : String.format(
                        "mTabAlreadySelected=%s mNumTabsBeingSelected=%s",
                        config.mTabAlreadySelected, config.mNumTabsBeingSelected);

        if (config.mNumTabsBeingOpened > 0) {
            declareEnterCondition(
                    new TabAddedCondition(config.mNumTabsBeingOpened, tabModelElement));
        }

        // isEntryPoint is optional and defaults to false
        if (config.mIsEntryPoint) {
            // In entry points we just match the first ActivityTab we see, instead of waiting for
            // callbacks.
            activityTabElement =
                    declareEnterConditionAsElement(new AnyActivityTabCondition<>(mActivityElement));
            // The window may still be restoring tabs from disk.
            declareEnterCondition(new TabStateInitializedCondition(tabModelSelectorElement));
        } else {
            Supplier<Tab> selectedTabSupplier;
            if (config.mNumTabsBeingSelected > 0) {
                // The last tab of N opened is the Tab that selectedTabSupplier will supply.
                TabSelectedCondition tabSelectedCondition =
                        new TabSelectedCondition(config.mNumTabsBeingSelected, tabModelElement);
                declareEnterCondition(tabSelectedCondition);
                selectedTabSupplier = tabSelectedCondition;
            } else {
                // The Tab already created and provided to the constructor is the one that is
                // expected to be the activityTab.
                selectedTabSupplier = () -> config.mTabAlreadySelected;
            }
            // Only returns the tab when it is the activityTab.
            activityTabElement =
                    declareEnterConditionAsElement(
                            new CorrectActivityTabCondition<>(
                                    mActivityElement, selectedTabSupplier));
        }
        loadedTabElement =
                declareEnterConditionAsElement(
                        new PageLoadedCondition(
                                activityTabElement, TriStateUtils.from(mIsIncognito)));

        declareEnterCondition(new PageInteractableOrHiddenCondition(loadedTabElement));
        declareEnterCondition(new PageHitTestDataCondition(loadedTabElement));

        // URL substring is optional.
        if (config.mExpectedUrlSubstring != null) {
            declareEnterCondition(
                    new PageUrlCondition(
                            containsString(config.mExpectedUrlSubstring), loadedTabElement));
        }

        // title is optional
        if (config.mExpectedTitle != null) {
            declareEnterCondition(new PageTitleCondition(config.mExpectedTitle, loadedTabElement));
        }
    }

    /** Convenience method for |loadedTabElement.get()|. */
    public Tab getTab() {
        return loadedTabElement.value();
    }

    /** Loads a |url| in the same tab and waits to transition to the Station built by |builder|. */
    public <DestinationT extends BasePageStation<HostActivity>>
            DestinationT loadPageProgrammatically(String url, Builder<DestinationT> builder) {
        return loadUrlTo(url).reach(builder.withDefaultExpectedUrlSubstring(url).inSameTab(this));
    }

    /** Loads a |url| in the same tab to start a Trip. */
    @CheckReturnValue
    public TripBuilder loadUrlTo(String url) {
        return loadUrlTo(loadedTabElement.value(), url).withContext(this);
    }

    /** Loads a |url| in |tab| to start a Trip, for tests that don't hold a Station. */
    @CheckReturnValue
    public static TripBuilder loadUrlTo(Tab tab, String url) {
        return Triggers.runOnUiThreadTo(
                        () -> {
                            @PageTransition
                            int transitionType =
                                    PageTransition.TYPED | PageTransition.FROM_ADDRESS_BAR;
                            tab.loadUrl(new LoadUrlParams(url, transitionType));
                        })
                .withTimeout(10000)
                .withPossiblyAlreadyFulfilled()
                .waitForAnd(new PageLoadCallbackCondition(tab));
    }

    private static Activity getActivityOfTab(Tab tab) {
        Activity activity =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            // Not TabUtils.getActivity(), which needs the WebContents that frozen
                            // tabs don't have.
                            WindowAndroid window = tab.getWindowAndroid();
                            return window == null ? null : window.getActivity().get();
                        });
        assertNotNull("Tab is not attached to an Activity: " + tab, activity);
        return activity;
    }

    private static class CorrectActivityTabCondition<ActivityT extends ChromeActivity>
            extends ConditionWithResult<Tab> {

        private final Supplier<ActivityT> mActivitySupplier;
        private final Supplier<Tab> mExpectedTab;

        private CorrectActivityTabCondition(
                Supplier<ActivityT> activitySupplier, Supplier<Tab> expectedTabSupplier) {
            super(/* isRunOnUiThread= */ true);
            mActivitySupplier = dependOnSupplier(activitySupplier, "ChromeActivity");
            mExpectedTab = dependOnSupplier(expectedTabSupplier, "ExpectedTab");
        }

        @Override
        protected ConditionStatusWithResult<Tab> resolveWithSuppliers() {
            Tab currentActivityTab = mActivitySupplier.get().getActivityTab();
            if (currentActivityTab == null) {
                return notFulfilled("null activityTab").withoutResult();
            }

            Tab expectedTab = mExpectedTab.get();
            if (currentActivityTab == expectedTab) {
                return fulfilled("matched expected activityTab: " + currentActivityTab)
                        .withResult(currentActivityTab);
            } else {
                return notFulfilled(
                                "activityTab is "
                                        + currentActivityTab
                                        + ", expected "
                                        + expectedTab)
                        .withoutResult();
            }
        }

        @Override
        public String buildDescription() {
            return "Activity tab is the expected one";
        }
    }

    private static class AnyActivityTabCondition<ActivityT extends ChromeActivity>
            extends ConditionWithResult<Tab> {

        private final Supplier<ActivityT> mActivitySupplier;

        private AnyActivityTabCondition(Supplier<ActivityT> activitySupplier) {
            super(/* isRunOnUiThread= */ true);
            mActivitySupplier = dependOnSupplier(activitySupplier, "ChromeActivity");
        }

        @Override
        protected ConditionStatusWithResult<Tab> resolveWithSuppliers() {
            Tab currentActivityTab = mActivitySupplier.get().getActivityTab();
            if (currentActivityTab == null) {
                return notFulfilled("null activityTab").withoutResult();
            } else {
                return fulfilled("found activityTab " + currentActivityTab)
                        .withResult(currentActivityTab);
            }
        }

        @Override
        public String buildDescription() {
            return "Activity has an activityTab";
        }
    }
}
