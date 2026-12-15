// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static androidx.test.espresso.matcher.RootMatchers.withDecorView;

import static org.hamcrest.CoreMatchers.is;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.SimpleConditions.instrumentationThreadCondition;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.view.View;
import android.view.WindowManager;

import androidx.test.espresso.Espresso;
import androidx.test.espresso.Root;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.ViewAssertion;
import androidx.test.espresso.ViewInteraction;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matcher;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.test.util.ForgivingClickAction;
import org.chromium.base.test.util.KeyUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.function.Supplier;

/**
 * Represents a {@link ViewSpec} added to a {@link ConditionalState}.
 *
 * <p>{@link ViewSpec}s should be declared as constants, while {@link ViewElement}s are created by
 * calling {@link ConditionalState#declareView(Matcher)}.
 *
 * <p>Generates ENTER and EXIT Conditions for the ConditionalState to ensure the ViewElement is in
 * the right state.
 *
 * @param <ViewT> the type of the View.
 */
@NullMarked
public class ViewElement<ViewT extends View> extends Element<ViewT> implements ViewInterface {
    private static final String TAG = "Transit";

    /**
     * Minimum percentage of the View that needs to be displayed for a ViewElement's enter
     * Conditions to be considered fulfilled.
     */
    public static final int MIN_DISPLAYED_PERCENT = 51;

    private final ViewSpec<ViewT> mViewSpec;
    private final Options mOptions;

    ViewElement(ViewSpec<ViewT> viewSpec, Options options) {
        super("VE/" + viewSpec.getMatcherDescription());
        mViewSpec = viewSpec;
        mOptions = options;
    }

    /**
     * @return an Options builder to customize the ViewElement further.
     */
    public static ViewElement.Options.Builder newOptions() {
        return new Options().new Builder();
    }

    @Override
    public @Nullable ConditionWithResult<ViewT> createEnterCondition() {
        // Delay calculating the root spec because the owner state isn't set yet.
        Supplier<RootSpec> rootSpecSupplier = () -> calculateRootSpec(mOptions, mOwner);
        DisplayedCondition.Options conditionOptions =
                calculateDisplayedConditionOptions(mOptions).build();
        return new DisplayedCondition<>(
                mViewSpec.getViewMatcher(),
                mViewSpec.getViewClass(),
                rootSpecSupplier,
                conditionOptions);
    }

    static RootSpec calculateRootSpec(Options options, ConditionalState owner) {
        if (options.mRootSpec != null) {
            // If a RootSpec is specified, use it.
            return options.mRootSpec;
        } else {
            // By default, expect the owner to supply an ActivityElement.
            ActivityElement<?> activityElement = owner.determineActivityElement();
            if (activityElement == null) {
                // Search everywhere if no RootSpec is specified and the owner does not have an
                // ActivityElement.
                return RootSpec.anyRoot();
            } else {
                return RootSpec.activityOrDialogRoot(activityElement);
            }
        }
    }

    static DisplayedCondition.Options.Builder calculateDisplayedConditionOptions(Options options) {
        return DisplayedCondition.newOptions()
                .withExpectEnabled(options.mExpectEnabled)
                .withExpectDisabled(options.mExpectDisabled)
                .withEffectiveVisibility(options.mExpectedEffectiveVisibility)
                .withDisplayingAtLeast(options.mDisplayedPercentageRequired)
                .withSettleTimeMs(options.mInitialSettleTimeMs)
                .withExpectNotDirty(options.mExpectNotDirty);
    }

    @Override
    public @Nullable Condition createExitCondition() {
        if (mOptions.mScoped) {
            return new NotDisplayedAnymoreCondition(
                    () -> {
                        Root rootMatched = getDisplayedCondition().getRootMatched();
                        assert rootMatched != null;
                        return RootSpec.specificRoot(rootMatched.getDecorView());
                    },
                    mViewSpec.getViewMatcher());
        } else {
            return null;
        }
    }

    /** Returns the {@link ViewSpec} for this ViewElement. */
    public ViewSpec<ViewT> getViewSpec() {
        return mViewSpec;
    }

    /** Returns a {@link ViewSpec} to declare a descendant of this ViewElement. */
    @SafeVarargs
    public final ViewSpec<View> descendant(Matcher<View>... viewMatcher) {
        return mViewSpec.descendant(viewMatcher);
    }

    /** Returns a {@link ViewSpec} to declare a descendant of this ViewElement. */
    @SafeVarargs
    public final <DescendantViewT extends View> ViewSpec<DescendantViewT> descendant(
            Class<DescendantViewT> viewClass, Matcher<View>... viewMatcher) {
        return mViewSpec.descendant(viewClass, viewMatcher);
    }

    /** Returns a {@link ViewSpec} to declare an ancestor of this ViewElement. */
    @SafeVarargs
    public final ViewSpec<View> ancestor(Matcher<View>... viewMatcher) {
        return mViewSpec.ancestor(viewMatcher);
    }

    /** Returns a {@link ViewSpec} to declare an ancestor of this ViewElement. */
    @SafeVarargs
    public final <DescendantViewT extends View> ViewSpec<DescendantViewT> ancestor(
            Class<DescendantViewT> viewClass, Matcher<View>... viewMatcher) {
        return mViewSpec.ancestor(viewClass, viewMatcher);
    }

    @Override
    public TripBuilder clickTo() {
        return performViewActionTo(ForgivingClickAction.forgivingClick());
    }

    @Override
    public TripBuilder longPressTo() {
        return performViewActionTo(ForgivingClickAction.forgivingLongClick());
    }

    @Override
    public TripBuilder typeTextTo(String text) {
        return new TripBuilder()
                .withContext(this)
                .withRunOnUiThread()
                .withTrigger(
                        () ->
                                KeyUtils.typeTextIntoView(
                                        InstrumentationRegistry.getInstrumentation(),
                                        value(),
                                        text));
    }

    @Override
    public TripBuilder performViewActionTo(ViewAction action) {
        return new TripBuilder()
                .withContext(this)
                .withTrigger(
                        () -> {
                            Root rootMatched = getDisplayedCondition().getRootMatched();
                            assert rootMatched != null;

                            // If the window isn't focused, Espresso will wait for it to be focused
                            // as part of onView().perform().
                            //
                            // Call moveTaskToFront to focus on that window, which will
                            // asynchronously move it to the front.
                            //
                            // This is crucial in multiwindow. Even when two tasks are displayed
                            // side-by-side, only the window of the task last interacted with is
                            // focused.
                            if (isWindowFocusable(rootMatched)
                                    && !rootMatched.getDecorView().hasWindowFocus()) {
                                Log.i(TAG, "Root does not have window focus, moving to front.");
                                focusWindow(rootMatched);
                            }

                            Espresso.onView(mViewSpec.getViewMatcher())
                                    .inRoot(withDecorView(is(rootMatched.getDecorView())))
                                    .perform(action);
                        });
    }

    private static boolean isWindowFocusable(Root rootMatched) {
        WindowManager.LayoutParams windowLayoutParams = rootMatched.getWindowLayoutParams2();
        assumeNonNull(windowLayoutParams);
        return (windowLayoutParams.flags & WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE) == 0;
    }

    private void focusWindow(Root rootMatched) {
        Activity activity;

        ActivityElement<?> activityElement = mOwner.determineActivityElement();
        if (activityElement == null) {
            Context context = rootMatched.getDecorView().getContext();
            activity = ContextUtils.activityFromContext(context);

            if (activity == null) {
                Log.w(TAG, "Root is not tied to an Activity, cannot move it to front.");
                return;
            }
        } else {
            activity = activityElement.get();
            assert activity != null;
        }

        WindowOnTopCondition.runWithCondition(
                rootMatched::getDecorView,
                windowOnTop ->
                        Triggers.runTo(
                                        () -> {
                                            ApiCompatibilityUtils.moveTaskToFront(
                                                    activity, activity.getTaskId(), 0);
                                        })
                                .withContext(this)
                                .waitForAnd(
                                        instrumentationThreadCondition(
                                                "Root has window focus",
                                                () ->
                                                        whether(
                                                                rootMatched
                                                                        .getDecorView()
                                                                        .hasWindowFocus())),
                                        windowOnTop)
                                .enterState(new ViewSettled(activity, this)));
    }

    @Override
    public void check(ViewAssertion assertion) {
        Root rootMatched = getDisplayedCondition().getRootMatched();
        assert rootMatched != null;
        assert rootMatched.getDecorView().hasWindowFocus() : "Window is not focused";

        Espresso.onView(mViewSpec.getViewMatcher())
                .inRoot(withDecorView(is(rootMatched.getDecorView())))
                .check(assertion);
    }

    /** Creates a Condition fulfilled if the View matches the |matcher|. */
    public Condition matches(Matcher<View> matcher) {
        return new ViewElementMatchesCondition(this, matcher);
    }

    /** Returns the {@link Options} for this ViewElement. */
    public Options getOptions() {
        return mOptions;
    }

    /** Returns an {@link Options.Builder} copying the {@link Options} for this ViewElement. */
    public Options.Builder copyOptions() {
        return ViewElement.newOptions().initFrom(mOptions);
    }

    DisplayedCondition<ViewT> getDisplayedCondition() {
        assert mEnterCondition != null;
        return (DisplayedCondition<ViewT>) mEnterCondition;
    }

    @Deprecated
    @Override
    public ViewInteraction onView() {
        Root rootMatched = getDisplayedCondition().getRootMatched();
        assert rootMatched != null;

        return Espresso.onView(mViewSpec.getViewMatcher())
                .inRoot(withDecorView(is(rootMatched.getDecorView())));
    }

    /**
     * Extra options for declaring ViewElements.
     *
     * <p>By default:
     *
     * <ul>
     *   <li>Views are expected to be {@link View#VISIBLE}.
     *   <li>Views are expected to be displayed >= 51% ({@link #MIN_DISPLAYED_PERCENT}).
     *   <li>Views are expected to be enabled.
     * </ul>
     *
     * These can be overridden by the {@link Builder} methods.
     */
    public static class Options {
        static final Options DEFAULT = new Options();
        protected boolean mScoped = true;
        protected boolean mExpectEnabled = true;
        protected boolean mExpectDisabled;
        protected int mExpectedEffectiveVisibility = View.VISIBLE;
        protected int mDisplayedPercentageRequired = ViewElement.MIN_DISPLAYED_PERCENT;
        protected int mInitialSettleTimeMs;
        protected boolean mExpectNotDirty;
        protected @Nullable RootSpec mRootSpec;

        protected Options() {}

        public class Builder {
            public Options build() {
                return Options.this;
            }

            /** Don't expect the View to necessarily disappear when exiting the ConditionalState. */
            public Builder unscoped() {
                mScoped = false;
                return this;
            }

            /**
             * Expect the View to be disabled instead of enabled.
             *
             * <p>This is different than passing an isEnabled() Matcher. If the matcher was, for
             * example |allOf(withId(ID), isEnabled())|, the exit condition would be considered
             * fulfilled if the View became disabled. Meanwhile, using this option makes the exit
             * condition only be considered fulfilled if no Views |withId(ID)|, enabled or not, were
             * displayed.
             */
            public Builder expectDisabled() {
                mExpectEnabled = false;
                mExpectDisabled = true;
                return this;
            }

            /** Do not expect the View to be necessarily disabled or enabled. */
            public Builder allowDisabled() {
                mExpectEnabled = false;
                mExpectDisabled = false;
                return this;
            }

            /** Expect the View to be INVISIBLE rather than VISIBLE. */
            public Builder expectInvisible() {
                mExpectedEffectiveVisibility = View.INVISIBLE;
                return this;
            }

            /** Expect the View to be GONE rather than VISIBLE. */
            public Builder expectGone() {
                mExpectedEffectiveVisibility = View.GONE;
                return this;
            }

            /**
             * Changes the minimum percentage of the View that needs be displayed to fulfill the
             * enter Condition. Default is >= 51% visible ({@link #MIN_DISPLAYED_PERCENT}).
             */
            public Builder displayingAtLeast(int percentage) {
                mDisplayedPercentageRequired = percentage;
                return this;
            }

            /** Waits for the View's rect to stop moving. */
            public Builder initialSettleTime(int settleTimeMs) {
                mInitialSettleTimeMs = settleTimeMs;
                return this;
            }

            /**
             * Waits for the View's root DecorView to have no pending draw ({@code !isDirty()}) when
             * VISIBLE.
             */
            public Builder expectNotDirty() {
                mExpectNotDirty = true;
                return this;
            }

            /** Restricts search to root filtered by the supplied RootSpec. */
            public Builder rootSpec(RootSpec rootSpec) {
                mRootSpec = rootSpec;
                return this;
            }

            /** Copy |optionsToClose|'s options into this instance. */
            public Builder initFrom(Options optionsToClone) {
                mScoped = optionsToClone.mScoped;
                mExpectDisabled = optionsToClone.mExpectDisabled;
                mExpectEnabled = optionsToClone.mExpectEnabled;
                mExpectedEffectiveVisibility = optionsToClone.mExpectedEffectiveVisibility;
                mDisplayedPercentageRequired = optionsToClone.mDisplayedPercentageRequired;
                mInitialSettleTimeMs = optionsToClone.mInitialSettleTimeMs;
                mExpectNotDirty = optionsToClone.mExpectNotDirty;
                mRootSpec = optionsToClone.mRootSpec;
                return this;
            }
        }
    }

    /** Convenience default {@link Options}. */
    public static ViewElement.Options defaultOptions() {
        return Options.DEFAULT;
    }

    /** Convenience {@link Options} setting unscoped(). */
    public static Options unscopedOption() {
        return newOptions().unscoped().build();
    }

    /** Convenience {@link Options} setting expectDisabled(). */
    public static Options expectDisabledOption() {
        return newOptions().expectDisabled().build();
    }

    /** Convenience {@link Options} setting allowDisabled(). */
    public static Options allowDisabledOption() {
        return newOptions().allowDisabled().build();
    }

    /** Convenience {@link Options} setting expectInvisible(). */
    public static Options expectInvisibleOption() {
        return newOptions().expectInvisible().build();
    }

    /** Convenience {@link Options} setting expectGone(). */
    public static Options expectGoneOption() {
        return newOptions().expectGone().build();
    }

    /** Convenience {@link Options} setting displayingAtLeast(). */
    public static Options displayingAtLeastOption(int percentage) {
        return newOptions().displayingAtLeast(percentage).build();
    }

    /**
     * @param settleTimeMs the time to wait for the View to settle in ms.
     */
    public static Options initialSettleTimeOption(int settleTimeMs) {
        return newOptions().initialSettleTime(settleTimeMs).build();
    }

    /** Convenience {@link Options} setting expectNotDirty(). */
    public static Options expectNotDirtyOption() {
        return newOptions().expectNotDirty().build();
    }

    /** Convenience {@link Options} setting rootSpec(). */
    public static Options rootSpecOption(RootSpec rootSpec) {
        return newOptions().rootSpec(rootSpec).build();
    }
}
